/*
 * client.c - client_run(): the task-board client's connection lifetime and
 * poll() event loop.
 *
 * Overview:
 *   1. Connect to the server (client_net.c) and queue HELLO version 1.
 *   2. Run one poll() loop over the TCP socket and the input descriptor, so
 *      server frames (including unsolicited EVENTs) are handled even while
 *      the user is idle, and the client never blocks on just one of them.
 *   3. Turn each complete input line into a request (client_cmd.c), keeping
 *      at most one request outstanding (protocol.md section 2).
 *   4. Check every server frame against the protocol state: the handshake,
 *      the outstanding request ID, OK operations, and LIST count/LIST_END
 *      rules. Any violation ends the session.
 *   5. Stop after the server acknowledges QUIT. At input EOF the client
 *      finishes buffered commands and any pending request, then sends QUIT
 *      itself, so a session always ends the same orderly way.
 *
 * Input is read with read() on fileno(input) into a module-owned line
 * buffer, never with stdio, so poll() sees every unread byte. The input
 * descriptor is not made non-blocking (the caller owns it, and for a
 * terminal the flag would leak into the shell); one read() per POLLIN
 * cannot block.
 *
 * Errors: client_run() returns -1 with errno set and a "[client]" line on
 * the output stream explaining what failed (see client.h).
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-12-02 from docs/protocol.md,
 * docs/architecture.md and docs/JENNIFER_CLIENT_MODULE.md; to be reviewed,
 * tested and modified by Jennifer.
 */

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "client.h"
#include "client_internal.h"

/* Index of each descriptor in the pollfd array. */
#define POLL_SOCKET 0
#define POLL_INPUT 1

/* Command name for messages about a request, e.g. "pending LIST failed". */
static const char *request_name(protocol_message_type_t type)
{
    switch (type) {
    case PROTOCOL_MSG_ADD:
        return "ADD";
    case PROTOCOL_MSG_LIST:
        return "LIST";
    case PROTOCOL_MSG_CLAIM:
        return "CLAIM";
    case PROTOCOL_MSG_DONE:
        return "DONE";
    case PROTOCOL_MSG_WATCH:
        return "WATCH";
    case PROTOCOL_MSG_QUIT:
        return "QUIT";
    default:
        return "request";
    }
}

/*
 * Report a protocol violation by the server and fail the session.
 * Always returns -1 with errno = EPROTO, so callers can write
 * "return protocol_violation(...)".
 */
static int protocol_violation(client_state_t *state, const char *what)
{
    client_print_notice(state->out, "protocol error: %s; disconnecting",
                        what);
    errno = EPROTO; /* Set after printing: stdio may change errno. */
    return -1;
}

/*
 * Report that the connection failed and fail the session.
 *
 * Parameters:
 *   state  - client state; mentions the outstanding request if any.
 *   reason - what happened, e.g. "server closed the connection".
 *   errnum - errno value to return to the caller of client_run().
 *
 * Always returns -1 with errno = errnum.
 */
static int connection_lost(client_state_t *state, const char *reason,
                           int errnum)
{
    if (state->pending.active) {
        client_print_notice(state->out, "%s; pending %s request failed",
                            reason, request_name(state->pending.type));
    } else {
        client_print_notice(state->out, "%s", reason);
    }
    errno = errnum;
    return -1;
}

/* Mark the outstanding request as finished so the next one may be sent. */
static void finish_request(client_state_t *state)
{
    state->pending.active = false;
}

/*
 * Assign the next request ID to request, queue it for sending, and record
 * it as the outstanding request.
 *
 * Returns 0, or -1 with errno set: EOVERFLOW when all 4294967295 request
 * IDs have been used (IDs must never wrap to 0, protocol.md section 3), or
 * the encoding error from client_queue_message().
 */
static int send_request(client_state_t *state, protocol_message_t *request)
{
    if (state->next_request_id == 0) {
        client_print_notice(state->out,
                            "request IDs exhausted; ending session");
        errno = EOVERFLOW;
        return -1;
    }

    request->request_id = state->next_request_id;
    if (client_queue_message(state, request) == -1) {
        int saved_errno = errno;

        client_print_notice(state->out, "cannot encode %s request: %s",
                            request_name(request->type),
                            strerror(saved_errno));
        errno = saved_errno;
        return -1;
    }

    state->pending.active = true;
    state->pending.type = request->type;
    state->pending.request_id = request->request_id;
    state->pending.task_id = request->task_id;
    state->pending.watch_enabled = request->enabled;

    /* Wraps to 0 after UINT32_MAX, which the check above then catches. */
    state->next_request_id++;

    if (request->type == PROTOCOL_MSG_QUIT) {
        state->phase = CLIENT_PHASE_QUITTING; /* Ignore further input. */
    }
    return 0;
}

/*
 * Handle one input line: ignore it if blank, print a diagnostic if it is
 * invalid, otherwise send it as a request. Invalid lines are never sent and
 * never consume a request ID.
 *
 * Returns 0, or -1 with errno set if the request could not be queued.
 */
static int handle_line(client_state_t *state, const char *line,
                       size_t length)
{
    protocol_message_t request;
    const char *diagnostic;
    int rc = client_parse_command(line, length, &request, &diagnostic);

    if (rc == 1) {
        return 0; /* Blank line. */
    }
    if (rc == -1) {
        client_print_notice(state->out, "%s", diagnostic);
        return 0;
    }
    return send_request(state, &request);
}

/* Remove the first count bytes of the line buffer. */
static void consume_line_bytes(client_state_t *state, size_t count)
{
    state->line_len -= count;
    memmove(state->line_buf, state->line_buf + count, state->line_len);
}

/*
 * Send buffered input lines while the client may start a request: the
 * handshake is done and nothing is outstanding. Stops after one request has
 * been queued, because its reply must arrive before the next line runs.
 *
 * At input EOF a final line without '\n' still counts as a command, and
 * once every line has run the client sends QUIT itself so the session ends
 * with an orderly protocol shutdown.
 *
 * Returns 0, or -1 with errno set if a request could not be queued.
 */
static int process_input_lines(client_state_t *state)
{
    while (state->phase == CLIENT_PHASE_READY && !state->pending.active) {
        char *newline = memchr(state->line_buf, '\n', state->line_len);

        if (newline != NULL) {
            size_t length = (size_t) (newline - state->line_buf);

            /* The parser copies what it needs before the bytes move. */
            if (handle_line(state, state->line_buf, length) == -1) {
                return -1;
            }
            consume_line_bytes(state, length + 1);
        } else if (state->input_eof && state->line_len > 0) {
            /* Last line of a file that does not end with '\n'. */
            if (handle_line(state, state->line_buf, state->line_len) == -1) {
                return -1;
            }
            state->line_len = 0;
        } else if (state->input_eof) {
            protocol_message_t quit;

            client_print_notice(state->out, "end of input; sending QUIT");
            memset(&quit, 0, sizeof quit);
            quit.type = PROTOCOL_MSG_QUIT;
            return send_request(state, &quit);
        } else {
            break; /* Only a partial line so far; wait for more input. */
        }
    }
    return 0;
}

/*
 * Return true if the poll() loop should watch the input descriptor: input
 * has not ended, the session may still send commands, and no complete line
 * is already waiting. Not reading further while a line waits keeps a
 * redirected file from filling the buffer during a slow reply.
 */
static bool want_input(const client_state_t *state)
{
    if (state->input_eof) {
        return false;
    }
    if (state->phase != CLIENT_PHASE_AWAIT_WELCOME
            && state->phase != CLIENT_PHASE_READY) {
        return false;
    }
    return memchr(state->line_buf, '\n', state->line_len) == NULL;
}

/*
 * Perform one read() of terminal/file input into the line buffer.
 *
 * A line that cannot fit in the buffer cannot be a valid command, so it is
 * reported once and its bytes are dropped up to the next '\n'.
 *
 * Returns 0 (including on EOF, which sets input_eof), or -1 with errno set
 * if read() fails.
 */
static int read_input(client_state_t *state)
{
    size_t space = sizeof state->line_buf - state->line_len;
    ssize_t received;

    do {
        received = read(state->in_fd, state->line_buf + state->line_len,
                        space);
    } while (received == -1 && errno == EINTR);

    if (received == -1) {
        int saved_errno = errno;

        if (saved_errno == EAGAIN || saved_errno == EWOULDBLOCK) {
            return 0; /* Caller's descriptor is non-blocking; try later. */
        }
        client_print_notice(state->out, "cannot read input: %s",
                            strerror(saved_errno));
        errno = saved_errno;
        return -1;
    }
    if (received == 0) {
        state->input_eof = true;
        if (state->line_discarding) {
            state->line_len = 0; /* Drop the tail of an overlong line. */
        }
        return 0;
    }
    state->line_len += (size_t) received;

    if (state->line_discarding) {
        char *newline = memchr(state->line_buf, '\n', state->line_len);

        if (newline == NULL) {
            state->line_len = 0; /* Still inside the overlong line. */
            return 0;
        }
        consume_line_bytes(state,
                           (size_t) (newline - state->line_buf) + 1);
        state->line_discarding = false;
    }

    if (state->line_len == sizeof state->line_buf
            && memchr(state->line_buf, '\n', state->line_len) == NULL) {
        client_print_notice(state->out,
                            "input line longer than %zu characters ignored",
                            sizeof state->line_buf - 2);
        state->line_len = 0;
        state->line_discarding = true;
    }
    return 0;
}

/*
 * Check an OK reply against the outstanding request: same operation, and
 * the same task ID (CLAIM/DONE) or ON/OFF value (WATCH) that was sent.
 *
 * Returns 0 if it matches, or -1 (protocol violation) otherwise.
 */
static int check_ok(client_state_t *state, const protocol_message_t *message)
{
    const client_pending_t *pending = &state->pending;

    if (pending->type == PROTOCOL_MSG_LIST
            || message->operation != pending->type) {
        return protocol_violation(state,
                                  "OK operation does not match the request");
    }
    if ((pending->type == PROTOCOL_MSG_CLAIM
            || pending->type == PROTOCOL_MSG_DONE)
            && message->task_id != pending->task_id) {
        return protocol_violation(state,
                                  "OK names a different task than requested");
    }
    if (pending->type == PROTOCOL_MSG_WATCH
            && message->enabled != pending->watch_enabled) {
        return protocol_violation(state,
                                  "OK WATCH value does not match the request");
    }
    return 0;
}

/*
 * Handle a reply frame (OK, ERROR with a nonzero ID, LIST_BEGIN, TASK,
 * LIST_END). The caller has already checked that its request ID matches
 * the outstanding request.
 *
 * Returns 0, or -1 with errno = EPROTO on a protocol violation.
 */
static int handle_reply(client_state_t *state,
                        const protocol_message_t *message)
{
    client_list_state_t *list = &state->list;

    switch (message->type) {
    case PROTOCOL_MSG_OK:
        if (list->in_list) {
            return protocol_violation(state, "OK inside a LIST response");
        }
        if (check_ok(state, message) == -1) {
            return -1;
        }
        client_print_ok(state->out, message);
        finish_request(state);
        if (message->operation == PROTOCOL_MSG_QUIT) {
            state->phase = CLIENT_PHASE_DONE;
        }
        return 0;

    case PROTOCOL_MSG_ERROR:
        if (list->in_list) {
            return protocol_violation(state, "ERROR inside a LIST response");
        }
        client_print_error(state->out, message);
        if (state->pending.type == PROTOCOL_MSG_QUIT) {
            /* QUIT cannot fail by the protocol; do not retry forever. */
            return protocol_violation(state, "server rejected QUIT");
        }
        finish_request(state);
        return 0;

    case PROTOCOL_MSG_LIST_BEGIN:
        if (state->pending.type != PROTOCOL_MSG_LIST || list->in_list) {
            return protocol_violation(state, "unexpected LIST_BEGIN");
        }
        if (message->item_count > PROJECT_MAX_TASKS) {
            return protocol_violation(state, "LIST count above 128");
        }
        list->in_list = true;
        list->expected = message->item_count;
        list->received = 0;
        client_print_list_begin(state->out, message);
        return 0;

    case PROTOCOL_MSG_TASK:
        if (!list->in_list || list->received == list->expected) {
            return protocol_violation(state,
                                      "TASK record outside a LIST or "
                                      "beyond its count");
        }
        list->received++;
        client_print_task(state->out, message);
        return 0;

    case PROTOCOL_MSG_LIST_END:
        if (!list->in_list || list->received != list->expected) {
            return protocol_violation(state,
                                      "LIST_END without exactly the "
                                      "announced TASK records");
        }
        list->in_list = false;
        client_print_list_end(state->out, message);
        finish_request(state);
        return 0;

    default:
        return protocol_violation(state, "unexpected reply type");
    }
}

/*
 * Act on one decoded server frame according to the protocol state.
 *
 * Returns 0, or -1 with errno = EPROTO when the frame is a protocol
 * violation or a terminal ERROR (request ID 0).
 */
static int handle_message(client_state_t *state,
                          const protocol_message_t *message)
{
    /* ERROR with ID 0 is terminal in every phase (protocol.md section 6). */
    if (message->type == PROTOCOL_MSG_ERROR && message->request_id == 0) {
        client_print_error(state->out, message);
        return connection_lost(state, "server ended the session", EPROTO);
    }

    if (state->phase == CLIENT_PHASE_AWAIT_WELCOME) {
        if (message->type != PROTOCOL_MSG_WELCOME) {
            return protocol_violation(state, "expected WELCOME");
        }
        state->session_id = message->session_id;
        state->phase = CLIENT_PHASE_READY;
        client_print_welcome(state->out, message);
        client_print_notice(state->out,
                            "commands: ADD <description>, LIST, "
                            "CLAIM <id>, DONE <id>, WATCH ON, WATCH OFF, "
                            "QUIT");
        return 0;
    }

    switch (message->type) {
    case PROTOCOL_MSG_EVENT:
        /* Unsolicited; allowed at any time, even inside a LIST. */
        client_print_event(state->out, message);
        return 0;

    case PROTOCOL_MSG_OK:
    case PROTOCOL_MSG_ERROR:
    case PROTOCOL_MSG_LIST_BEGIN:
    case PROTOCOL_MSG_TASK:
    case PROTOCOL_MSG_LIST_END:
        if (!state->pending.active
                || message->request_id != state->pending.request_id) {
            return protocol_violation(state,
                                      "reply does not match the "
                                      "outstanding request ID");
        }
        return handle_reply(state, message);

    default:
        /* WELCOME again, or a client-to-server type such as HELLO. */
        return protocol_violation(state, "unexpected message type");
    }
}

/*
 * Read available bytes from the socket and handle every complete frame
 * they contain. Bytes of an incomplete frame stay buffered for next time.
 *
 * Returns 0, or -1 with errno set when the server disconnects, the
 * connection fails, or the server violates the protocol.
 */
static int handle_socket_input(client_state_t *state)
{
    protocol_message_t message;
    ssize_t received = client_read_socket(state);
    int rc;

    if (received == -1) {
        int saved_errno = errno;
        char reason[128];

        if (saved_errno == EAGAIN || saved_errno == EWOULDBLOCK) {
            return 0; /* Spurious wakeup; nothing to read yet. */
        }
        snprintf(reason, sizeof reason, "connection to server lost: %s",
                 strerror(saved_errno));
        return connection_lost(state, reason, saved_errno);
    }
    if (received == 0) {
        /* EOF before OK QUIT is always unexpected. */
        return connection_lost(state,
                               state->recv_len > 0
                                   ? "server closed the connection in the "
                                     "middle of a message"
                                   : "server closed the connection",
                               ECONNRESET);
    }

    while ((rc = client_next_frame(state, &message)) == 1) {
        if (handle_message(state, &message) == -1) {
            return -1;
        }
        if (state->phase == CLIENT_PHASE_DONE) {
            return 0; /* OK QUIT received; ignore anything after it. */
        }
    }
    if (rc == -1) {
        return protocol_violation(state,
                                  "invalid frame length or malformed "
                                  "message from server");
    }
    return 0;
}

/*
 * The client's event loop: wait with poll() on the socket and (when
 * wanted) the input descriptor, then handle whichever is ready. Runs until
 * the server acknowledges QUIT.
 *
 * Returns 0 after OK QUIT, or -1 with errno set on any fatal failure (a
 * "[client]" line has already explained it).
 */
static int run_event_loop(client_state_t *state)
{
    struct pollfd fds[2];

    while (state->phase != CLIENT_PHASE_DONE) {
        nfds_t nfds = 1;
        int ready;

        /* Start the next command if one is buffered and allowed. */
        if (process_input_lines(state) == -1) {
            return -1;
        }

        fds[POLL_SOCKET].fd = state->sockfd;
        fds[POLL_SOCKET].events = POLLIN;
        if (client_send_pending(state)) {
            fds[POLL_SOCKET].events |= POLLOUT;
        }
        fds[POLL_SOCKET].revents = 0;

        if (want_input(state)) {
            fds[POLL_INPUT].fd = state->in_fd;
            fds[POLL_INPUT].events = POLLIN;
            fds[POLL_INPUT].revents = 0;
            nfds = 2;
        }

        ready = poll(fds, nfds, -1);
        if (ready == -1) {
            int saved_errno = errno;

            if (saved_errno == EINTR) {
                continue; /* Interrupted by a signal; wait again. */
            }
            client_print_notice(state->out, "poll failed: %s",
                                strerror(saved_errno));
            errno = saved_errno;
            return -1;
        }

        /*
         * Read before writing: if the server sent a final ERROR and then
         * closed, showing that ERROR is more useful than reporting the
         * failed write.
         */
        if (fds[POLL_SOCKET].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (handle_socket_input(state) == -1) {
                return -1;
            }
            if (state->phase == CLIENT_PHASE_DONE) {
                break;
            }
        }
        if (fds[POLL_SOCKET].revents & POLLNVAL) {
            client_print_notice(state->out, "socket descriptor is invalid");
            errno = EBADF;
            return -1;
        }
        if ((fds[POLL_SOCKET].revents & POLLOUT)
                && client_flush_send(state) == -1) {
            int saved_errno = errno;
            char reason[128];

            snprintf(reason, sizeof reason,
                     "cannot send to server: %s", strerror(saved_errno));
            return connection_lost(state, reason, saved_errno);
        }

        if (nfds == 2) {
            if (fds[POLL_INPUT].revents & POLLNVAL) {
                client_print_notice(state->out,
                                    "input descriptor is invalid");
                errno = EBADF;
                return -1;
            }
            /* POLLHUP: a closed pipe or terminal; read() then sees EOF. */
            if ((fds[POLL_INPUT].revents & (POLLIN | POLLHUP | POLLERR))
                    && read_input(state) == -1) {
                return -1;
            }
        }
    }
    return 0;
}

/*
 * See client.h. Connects, performs the version-1 handshake, and runs the
 * event loop. The socket is closed on every path; the caller's input and
 * output streams are never closed.
 */
int client_run(const client_config_t *config)
{
    client_state_t state;
    protocol_message_t hello;
    FILE *input;
    int gai_error = 0;
    int result;
    int saved_errno;

    if (config == NULL || config->host == NULL || config->port == 0) {
        errno = EINVAL;
        return -1;
    }

    memset(&state, 0, sizeof state);
    state.sockfd = -1;
    state.out = (config->output != NULL) ? config->output : stdout;
    input = (config->input != NULL) ? config->input : stdin;
    state.phase = CLIENT_PHASE_AWAIT_WELCOME;
    state.next_request_id = 1; /* protocol.md section 3: IDs start at 1. */

    state.in_fd = fileno(input);
    if (state.in_fd == -1) {
        saved_errno = errno;
        client_print_notice(state.out,
                            "input stream has no file descriptor");
        errno = saved_errno;
        return -1;
    }

    state.sockfd = client_connect_ipv4(config->host, config->port,
                                       &gai_error);
    if (state.sockfd == -1) {
        saved_errno = errno;
        if (gai_error != 0) {
            client_print_notice(state.out, "cannot resolve host %s: %s",
                                config->host, gai_strerror(gai_error));
        } else {
            client_print_notice(state.out, "cannot connect to %s:%u: %s",
                                config->host, (unsigned int) config->port,
                                strerror(saved_errno));
        }
        errno = saved_errno;
        return -1;
    }

    /* The first frame must be HELLO version 1; it carries no request ID. */
    memset(&hello, 0, sizeof hello);
    hello.type = PROTOCOL_MSG_HELLO;
    hello.version = PROTOCOL_VERSION;
    if (client_queue_message(&state, &hello) == -1) {
        saved_errno = errno;
        client_print_notice(state.out, "cannot encode HELLO: %s",
                            strerror(saved_errno));
        result = -1;
    } else {
        result = run_event_loop(&state);
        saved_errno = errno;
    }

    /* Keep the loop's errno: close() may overwrite it. */
    if (close(state.sockfd) == -1 && result == 0) {
        saved_errno = errno;
        client_print_notice(state.out, "close failed: %s",
                            strerror(saved_errno));
        result = -1;
    }
    errno = saved_errno;
    return result;
}
