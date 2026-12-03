#ifndef CSC209_CLIENT_INTERNAL_H
#define CSC209_CLIENT_INTERNAL_H

/*
 * client_internal.h - Private state, limits and helper prototypes shared by
 * the task-board client sources under src/client/.
 *
 * Only client sources include this header. The public interface is
 * include/client.h (client_config_t and client_run()); everything here may
 * change without touching shared files.
 *
 * Build note: compile with -Iinclude so "protocol.h" resolves.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-11-30 from docs/protocol.md,
 * docs/architecture.md and docs/JENNIFER_CLIENT_MODULE.md; to be reviewed,
 * tested and modified by Jennifer.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h> /* ssize_t */

#include "protocol.h"

/*
 * Longest valid input line is "ADD " + 256 description bytes + optional
 * "\r" = 261 bytes, so 512 leaves room while still bounding memory. Longer
 * lines are discarded up to the next newline (see line_discarding).
 */
#define CLIENT_LINE_BUFFER_BYTES 512u

/* One complete frame (4-byte header + 4096-byte payload) fits in each. */
#define CLIENT_RECV_BUFFER_BYTES PROTOCOL_MAX_FRAME_BYTES
#define CLIENT_SEND_BUFFER_BYTES PROTOCOL_MAX_FRAME_BYTES

/* Protocol phases of one client connection. */
typedef enum {
    CLIENT_PHASE_AWAIT_WELCOME, /* HELLO queued; only WELCOME/ERROR allowed. */
    CLIENT_PHASE_READY,         /* Handshake done; commands may be sent. */
    CLIENT_PHASE_QUITTING,      /* QUIT sent; waiting for OK QUIT. */
    CLIENT_PHASE_DONE           /* OK QUIT received; leave the loop. */
} client_phase_t;

/*
 * The single outstanding request (protocol.md section 2: one request at a
 * time). The fields beyond type/request_id remember what we sent so the
 * matching OK can be checked against it.
 */
typedef struct {
    bool active;                  /* True from send until final reply. */
    protocol_message_type_t type; /* ADD, LIST, CLAIM, DONE, WATCH or QUIT. */
    uint32_t request_id;          /* ID sent in this request; every reply  */
                                  /* frame (OK, ERROR, LIST_BEGIN, TASK,   */
                                  /* LIST_END) must echo it.               */
    uint32_t task_id;             /* CLAIM/DONE target; unused otherwise. */
    bool watch_enabled;           /* WATCH ON (true) or OFF (false). */
} client_pending_t;

/*
 * Progress through a LIST_BEGIN / TASK* / LIST_END response. Tracked
 * separately from EVENT frames, which may interleave with the records.
 */
typedef struct {
    bool in_list;      /* True after LIST_BEGIN until LIST_END. */
    uint32_t expected; /* Count announced by LIST_BEGIN (0..128). */
    uint32_t received; /* TASK records seen so far. */
} client_list_state_t;

/*
 * All state for one client_run() call. It lives on client_run()'s stack, so
 * there is no heap allocation to release; only sockfd needs cleanup.
 */
typedef struct {
    /* Descriptors and streams. The module owns sockfd only. */
    int sockfd; /* Connected TCP socket, or -1 when closed. */
    int in_fd;  /* fileno(input); owned by the caller, never closed here. */
    FILE *out;  /* Output stream; owned by the caller, never closed here. */

    /* Inbound bytes from the socket, possibly a partial or several frames. */
    uint8_t recv_buf[CLIENT_RECV_BUFFER_BYTES];
    size_t recv_len;

    /* At most one encoded outbound frame; send_off bytes already written. */
    uint8_t send_buf[CLIENT_SEND_BUFFER_BYTES];
    size_t send_len;
    size_t send_off;

    /* Raw terminal/file input read with read(), split on '\n'. */
    char line_buf[CLIENT_LINE_BUFFER_BYTES];
    size_t line_len;
    bool line_discarding; /* Dropping an overlong line until its '\n'. */
    bool input_eof;       /* read() on in_fd returned 0. */

    /* Protocol state. */
    client_phase_t phase;
    uint32_t session_id;      /* From WELCOME; 0 before the handshake. */
    uint32_t next_request_id; /* Starts at 1; never reused (protocol.md 3). */
    client_pending_t pending;
    client_list_state_t list;
} client_state_t;

/* ---- client_net.c: connection setup and framed socket I/O ---- */

/*
 * Resolve host as IPv4 (AF_INET) and connect a TCP socket to host:port,
 * trying each resolved address in turn. connect() itself blocks; once it
 * succeeds the socket is switched to O_NONBLOCK for use with poll().
 *
 * Parameters:
 *   host      - host name or dotted-quad IPv4 address.
 *   port      - TCP port, 1 through 65535.
 *   gai_error - set to getaddrinfo()'s EAI_* code when resolution fails
 *               (print it with gai_strerror()), otherwise set to 0.
 *
 * Returns the connected descriptor, which the caller must close(), or -1
 * with errno set: EHOSTUNREACH when resolution fails (see *gai_error), or
 * the errno of the last failed socket()/connect()/fcntl() call, e.g.
 * ECONNREFUSED when no server is listening. Prints nothing.
 */
int client_connect_ipv4(const char *host, uint16_t port, int *gai_error);

/*
 * Encode message into the empty send buffer.
 * Returns 0, or -1 with errno set (EBUSY if a frame is still unsent, or the
 * codec's errno if encoding fails).
 */
int client_queue_message(client_state_t *state,
                         const protocol_message_t *message);

/* Returns true while part of the outbound frame is still unwritten. */
bool client_send_pending(const client_state_t *state);

/*
 * Write as much of the pending frame as the socket accepts, retrying after
 * EINTR. Returns 0 when flushed or when the socket would block, or -1 with
 * errno set on a fatal write error (e.g. EPIPE, ECONNRESET).
 */
int client_flush_send(client_state_t *state);

/*
 * Perform one read() from the socket into the free space of recv_buf,
 * retrying after EINTR. Returns the number of bytes added (> 0), 0 on
 * orderly EOF, or -1 with errno set (EAGAIN means nothing to read yet).
 */
ssize_t client_read_socket(client_state_t *state);

/*
 * Remove the first complete frame from recv_buf and decode it.
 * Returns 1 with *message filled, 0 if more bytes are needed, or -1 with
 * errno = EPROTO for an invalid length or undecodable payload.
 */
int client_next_frame(client_state_t *state, protocol_message_t *message);

/* ---- client_cmd.c: terminal command parsing (no I/O) ---- */

/*
 * Parse one input line into a request message (type plus task_id, enabled
 * or text as the command needs). Performs no I/O.
 *
 * Parameters:
 *   line       - line bytes without the '\n'; need not be NUL-terminated.
 *                One trailing '\r' is ignored. Explicit length lets the
 *                parser reject embedded NUL bytes from raw read() input.
 *   length     - number of bytes in line.
 *   message    - filled on success; request_id is left 0 for the caller to
 *                assign, so invalid commands never consume an ID.
 *   diagnostic - set to a static explanation when -1 is returned.
 *
 * Returns 0 for a valid command, 1 for a blank line to ignore, or -1 for
 * invalid input.
 */
int client_parse_command(const char *line,
                         size_t length,
                         protocol_message_t *message,
                         const char **diagnostic);

/* ---- client_display.c: terminal output ---- */

/* Each helper prints one line for the message kind and flushes out. */
void client_print_welcome(FILE *out, const protocol_message_t *message);
void client_print_ok(FILE *out, const protocol_message_t *message);
void client_print_error(FILE *out, const protocol_message_t *message);
void client_print_list_begin(FILE *out, const protocol_message_t *message);
void client_print_task(FILE *out, const protocol_message_t *message);
void client_print_list_end(FILE *out, const protocol_message_t *message);
void client_print_event(FILE *out, const protocol_message_t *message);

/*
 * Print a client-side note such as a local diagnostic or a connection
 * failure, prefixed with "[client] ", then flush out. format and the
 * following arguments work like printf(); the attribute lets gcc check
 * them against the format string at compile time.
 */
void client_print_notice(FILE *out, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

#endif
