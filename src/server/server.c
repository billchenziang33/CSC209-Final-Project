/*
 * Assisted by Claude and Modified/Reviewed by Cindy
 * 
 * Summary:
 *
 *   server_run()
 *     1. SETUP     open_listener(): socket -> bind -> listen
 *     2. LOOP      until the stop flag is set:
 *                    build the poll() list (listening socket + all clients)
 *                    poll() waits until a socket is ready
 *                    for each ready client:
 *                      readable -> read_from_client() -> extract_frames()
 *                      writable -> write_to_client()
 *                    sweep_dropped_clients()  close dead connections
 *                    listening socket ready -> accept_new_clients()
 *     3. SHUTDOWN  shutdown_server(): close every socket, free memory
 */

#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 
#endif

#include "server.h"
#include "server_internal.h"
#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define SERVER_LISTEN_BACKLOG 16       /* pending connections the kernel holds */
#define SERVER_POLL_TIMEOUT_MS 200     /* how often we check the stop flag     */
#define SERVER_MAX_ACCEPTS_PER_PASS 8  /* limit so new clients can't starve old */

#ifdef MSG_NOSIGNAL
#define SERVER_SEND_FLAGS MSG_NOSIGNAL
#else
#define SERVER_SEND_FLAGS 0
#endif

/* Make fd non-blocking: recv/send/accept return EAGAIN instead of waiting. */
static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

/* See SERVER_SEND_FLAGS above. Does nothing on Linux. */
static void disable_sigpipe(int fd)
{
#ifdef SO_NOSIGPIPE
    int on = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#else
    (void)fd;
#endif
}

/* True once the caller has asked the server to stop. */
static bool stop_was_requested(const server_config_t *config)
{
    return config->stop_requested != NULL && *config->stop_requested != 0;
}

/* ================================================================== */
/* STEP 1 — SETUP: create the listening socket                          */
/* ================================================================== */

/*
 * socket() -> setsockopt(SO_REUSEADDR) -> bind() -> listen() -> non-blocking.
 * Return the listening fd, or -1 with errno set. On failure nothing is
 * left open.
 */
static int open_listener(const server_config_t *config)
{
    /* NULL bind address means "all IPv4 interfaces" (server.h contract). */
    const char *ip = NULL;
    if (config->bind_ipv4 != NULL){
        const char *ip = config->bind_ipv4;
    }
    else {
        const char *ip = "0.0.0.0";
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config->port);          /* host -> network order */
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        errno = EINVAL;                           /* not a numeric IPv4 address */
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    /* Allow restarting the server on the same port right away, without
     * waiting for old connections to leave the TIME_WAIT state. */
    int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) < 0 ||
        bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 ||
        listen(fd, SERVER_LISTEN_BACKLOG) < 0 ||
        set_nonblocking(fd) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    fprintf(stderr, "server: listening on %s:%u\n", ip, (unsigned)config->port);
    return fd;
}


/* Clear a slot so it can be reused for a new connection. */
static void reset_client(server_client_t *client)
{
    memset(client, 0, sizeof *client);
    client->fd = -1;
}

/* Return a free client slot, or NULL if all 32 are in use. */
static server_client_t *find_free_slot(server_state_t *state)
{
    for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
        if (state->clients[i].fd < 0) {
            return &state->clients[i];
        }
    }
    return NULL;
}

/* The request handler reopens the client's claimed tasks, notifies watchers and closes the socket.*/
static void close_client(server_state_t *state, server_client_t *client)
{
    fprintf(stderr, "server: closing session %u (fd %d)\n",
            (unsigned)client->session_id, client->fd);

    client->drop = true;                  
    server_handle_disconnect(state, client);

    if (close(client->fd) < 0) {
        perror("server: close");  
    }
    reset_client(client);
    state->client_count--;
}

/*
 * Close every client marked drop which repeats until no marked clients are left.
 */
static void sweep_dropped_clients(server_state_t *state)
{
    bool closed_any = true;
    while (closed_any) {
        closed_any = false;
        for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
            server_client_t *client = &state->clients[i];
            if (client->fd >= 0 && client->drop) {
                close_client(state, client);
                closed_any = true;
            }
        }
    }
}


/* Accepting new clients*/

/*
 * The server already has 32 clients. Make one attempt to send a framed
 * ERROR 0 SERVER_FULL, then close.
 */
static void reject_server_full(int fd)
{
    protocol_message_t msg;
    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_ERROR;
    msg.request_id = 0;
    msg.error_code = PROTOCOL_ERROR_SERVER_FULL;
    static const char text[] = "Server is full";
    memcpy(msg.text, text, sizeof text);
    msg.text_length = sizeof text - 1u;

    uint8_t frame[PROTOCOL_MAX_FRAME_BYTES];
    size_t frame_length = 0;
    if (protocol_encode_frame(&msg, frame, sizeof frame, &frame_length) == 0) {
        (void)send(fd, frame, frame_length, SERVER_SEND_FLAGS);
    }
    close(fd);
    fprintf(stderr, "server: rejected connection (server full)\n");
}

/*
 * Accept pending connections, at most SERVER_MAX_ACCEPTS_PER_PASS per pass.
 */
static void accept_new_clients(server_state_t *state)
{
    for (int n = 0; n < SERVER_MAX_ACCEPTS_PER_PASS; n++) {
        int fd = accept(state->listen_fd, NULL, NULL);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;      
            }
            if (errno == EINTR || errno == ECONNABORTED) {
                continue;
            }
            perror("server: accept");
            return;
        }

        if (set_nonblocking(fd) < 0) {
            perror("server: fcntl");
            close(fd);
            continue;
        }
        disable_sigpipe(fd);

        server_client_t *client = find_free_slot(state);
        if (client == NULL || state->next_session_id == 0) {
            reject_server_full(fd);
            continue;
        }

        reset_client(client);
        client->fd = fd;
        client->session_id = state->next_session_id++;
        state->client_count++;
        fprintf(stderr, "server: accepted session %u (fd %d), %zu active\n",
                (unsigned)client->session_id, fd, state->client_count);
    }
}

/* Output: queue and write*/

int server_queue_frame(server_client_t *client,
                       const uint8_t *frame,
                       size_t frame_length)
{
    if (client->fd < 0 || client->drop) {
        errno = EPIPE; 
        return -1;
    }

    /* Slow Reader protection */
    if (frame_length > SERVER_SEND_QUEUE_BYTES - client->send_len) {
        fprintf(stderr, "server: session %u send queue full, dropping\n",
                (unsigned)client->session_id);
        client->drop = true;
        errno = ENOBUFS;
        return -1;
    }

    /* If the free space is split between the front and the back, slide
     * the unsent bytes to the front so the new frame fits after them. */
    if (client->send_start + client->send_len + frame_length >
        SERVER_SEND_QUEUE_BYTES) {
        memmove(client->send_buf,
                client->send_buf + client->send_start,
                client->send_len);
        client->send_start = 0;
    }

    memcpy(client->send_buf + client->send_start + client->send_len,
           frame, frame_length);
    client->send_len += frame_length;
    return 0;
}

/*
 * Write as much queued output as the socket accepts in ONE send() call.
 * A partial write is normal: we move send_start forward and finish on a
 * later pass when poll() says the socket is writable again.
 */
static void write_to_client(server_client_t *client)
{
    if (client->send_len == 0) {
        return;
    }

    ssize_t n = send(client->fd,
                     client->send_buf + client->send_start,
                     client->send_len,
                     SERVER_SEND_FLAGS);
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            return;                  
        }
        fprintf(stderr, "server: send to session %u failed: %s\n",
                (unsigned)client->session_id, strerror(errno));
        client->drop = true;
        return;
    }

    client->send_start += (size_t)n;
    client->send_len -= (size_t)n;
    if (client->send_len == 0) {
        client->send_start = 0; 
        if (client->close_after_flush) {
            client->drop = true;
        }
    }
}

/* Input: read and split into frames                                    */

/*
 * Handle every complete frame in recv_buf, then keep any leftover partial
 * frame for the next read.
 */
static void extract_frames(server_state_t *state, server_client_t *client)
{
    size_t offset = 0;

    while (!client->drop && !client->close_after_flush) {
        size_t available = client->recv_len - offset;
        if (available < PROTOCOL_HEADER_BYTES) {
            break;                 
        }

        uint32_t payload_length = 0;
        if (protocol_frame_payload_length(client->recv_buf + offset,
                                          &payload_length) < 0) {
            fprintf(stderr, "server: session %u sent invalid frame length\n",
                    (unsigned)client->session_id);
            client->drop = true;
            return;
        }

        if (available < PROTOCOL_HEADER_BYTES + payload_length) {
            break;                      
        }

        /* One full frame is ready. Hand it to the request handler. */
        server_handle_frame(state, client,
                            client->recv_buf + offset + PROTOCOL_HEADER_BYTES,
                            payload_length);
        offset += PROTOCOL_HEADER_BYTES + payload_length;
    }

    /* Move the leftover partial frame (if any) to the front of the buffer. */
    if (offset > 0) {
        memmove(client->recv_buf, client->recv_buf + offset,
                client->recv_len - offset);
        client->recv_len -= offset;
    }
}

/*
 * ONE recv() into the free part of recv_buf, then process any complete
 * frames. Reading once per pass keeps the work for each client bounded.
 *
 * Space is always available: extract_frames() removes every complete
 * frame, so what is left is always less than one maximum-size frame, and
 * recv_buf holds exactly one maximum-size frame.
 */
static void read_from_client(server_state_t *state, server_client_t *client)
{
    size_t space = sizeof client->recv_buf - client->recv_len;
    ssize_t n = recv(client->fd, client->recv_buf + client->recv_len, space, 0);

    if (n == 0) {
        if (client->recv_len > 0) {
            fprintf(stderr, "server: session %u EOF mid-frame (%zu bytes)\n",
                    (unsigned)client->session_id, client->recv_len);
        }
        client->drop = true;
        return;
    }
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            return;                      
        }
        fprintf(stderr, "server: recv from session %u failed: %s\n",
                (unsigned)client->session_id, strerror(errno));
        client->drop = true;            
        return;
    }

    client->recv_len += (size_t)n;
    extract_frames(state, client);
}

/* SHUTDOWN */

/* Close every client and the listening socket, then free the state.
 * The task board is discarded, so the disconnect handler is not called. */
static void shutdown_server(server_state_t *state)
{
    for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
        if (state->clients[i].fd >= 0) {
            close(state->clients[i].fd);
        }
    }
    if (state->listen_fd >= 0) {
        close(state->listen_fd);
    }
    free(state);
}



int server_run(const server_config_t *config)
{
    /* ---- Validate the configuration ---- */
    if (config == NULL || config->port == 0) {
        errno = EINVAL;
        return -1;
    }

    /* ---- Allocate state ---- */
    server_state_t *state = calloc(1, sizeof *state);
    if (state == NULL) {
        return -1;                 
    }
    for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
        reset_client(&state->clients[i]);
    }
    state->next_session_id = 1;
    state->next_task_id = 1;

    /* ---- STEP 1: SETUP ---- */
    state->listen_fd = open_listener(config);
    if (state->listen_fd < 0) {
        int saved = errno;
        free(state);
        errno = saved;
        return -1;
    }

    struct pollfd pollfds[1 + PROJECT_MAX_CLIENTS];
    size_t slot_of[1 + PROJECT_MAX_CLIENTS];

    /* With a stop flag, wake up at least every 200 ms to check it.
     * Without one, poll() can wait forever. */
    int timeout_ms = (config->stop_requested != NULL) ? SERVER_POLL_TIMEOUT_MS
                                                      : -1;

    /* ---- STEP 2: EVENT LOOP ---- */
    while (!stop_was_requested(config)) {

        /* (a) Build the list of sockets to watch and what to watch for. */
        nfds_t count = 0;
        pollfds[count].fd = state->listen_fd;
        pollfds[count].events = POLLIN;
        pollfds[count].revents = 0;
        count++;

        for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
            server_client_t *client = &state->clients[i];
            if (client->fd < 0) {
                continue;
            }
            short events = 0;
            if (!client->close_after_flush) {
                events |= POLLIN;           
            }
            if (client->send_len > 0) {
                events |= POLLOUT;        
            }
            pollfds[count].fd = client->fd;
            pollfds[count].events = events;
            pollfds[count].revents = 0;
            slot_of[count] = i;
            count++;
        }

        /* (b) Sleep until a socket is ready (or the timeout expires). */
        int ready = poll(pollfds, count, timeout_ms);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;  
            }
            int saved = errno;              
            perror("server: poll");
            shutdown_server(state);
            errno = saved;
            return -1;
        }
        if (ready == 0) {
            continue;                      

        /* (c) Serve each ready client: at most one read and one write. */
        for (nfds_t k = 1; k < count; k++) {
            server_client_t *client = &state->clients[slot_of[k]];
            short revents = pollfds[k].revents;
            if (revents == 0 || client->drop) {
                continue;
            }

            if (revents & (POLLERR | POLLNVAL)) {
                client->drop = true;            
                continue;
            }
            if (revents & POLLIN) {
                read_from_client(state, client);  
            } else if (revents & POLLHUP) {
                client->drop = true;              
                continue;
            }
            if (!client->drop) {
                write_to_client(client);
            }
        }

        /* (d) Close connections */
        sweep_dropped_clients(state);

        /* (e) Accept new connections last, after the existing clients. */
        if (pollfds[0].revents & POLLIN) {
            accept_new_clients(state);
        }
    }

    /* ---- STEP 3: SHUTDOWN ---- */
    fprintf(stderr, "server: stop requested, shutting down\n");
    shutdown_server(state);
    return 0;
}
