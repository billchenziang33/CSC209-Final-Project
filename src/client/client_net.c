/*
 * client_net.c - TCP connection setup and framed socket I/O for the
 * task-board client.
 *
 * This file owns every system call the client makes on its socket:
 *   - client_connect_ipv4() resolves the server, connects, and switches the
 *     socket to non-blocking mode for the poll() loop in client.c.
 *   - client_queue_message() / client_flush_send() encode one frame with the
 *     shared codec and write it, resuming after partial writes.
 *   - client_read_socket() / client_next_frame() append received bytes to a
 *     buffer and pull out complete frames, so frames split across several
 *     reads, or several frames arriving in one read, are both handled.
 * Nothing here prints; callers decide how to report failures.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-11-30 from docs/protocol.md and
 * docs/JENNIFER_CLIENT_MODULE.md; to be reviewed, tested and modified by
 * Jennifer. Further sources are cited at the functions that use them.
 */

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include "client_internal.h"

/*
 * Writing to a socket whose peer has closed raises SIGPIPE, which would kill
 * the client silently instead of letting it report the disconnect. Linux
 * (teach.cs) suppresses the signal per call with MSG_NOSIGNAL; systems
 * without it (macOS) use the SO_NOSIGPIPE socket option set in
 * configure_socket(). Either way send() fails with EPIPE instead. This is
 * done per socket rather than with signal(SIGPIPE, SIG_IGN) because the
 * process-wide signal disposition belongs to the caller (main), not to this
 * module.
 */
#ifdef MSG_NOSIGNAL
#define CLIENT_SEND_FLAGS MSG_NOSIGNAL
#else
#define CLIENT_SEND_FLAGS 0
#endif

/*
 * Wait for a connect() that was interrupted by a signal to finish.
 *
 * After EINTR the kernel keeps connecting in the background, and calling
 * connect() again would fail with EALREADY. Instead, wait until the socket
 * is writable and read the final result from SO_ERROR.
 * Source: the EINTR/EINPROGRESS notes in connect(2),
 * https://man7.org/linux/man-pages/man2/connect.2.html
 *
 * Parameters:
 *   sockfd - socket whose connect() returned -1 with errno EINTR.
 *
 * Returns 0 once connected, or -1 with errno set to the connection error.
 */
static int finish_interrupted_connect(int sockfd)
{
    struct pollfd pfd;
    int so_error = 0;
    socklen_t so_error_len = sizeof so_error;
    int ready;

    pfd.fd = sockfd;
    pfd.events = POLLOUT;
    pfd.revents = 0;

    do {
        ready = poll(&pfd, 1, -1);
    } while (ready == -1 && errno == EINTR);
    if (ready == -1) {
        return -1;
    }

    if (getsockopt(sockfd, SOL_SOCKET, SO_ERROR, &so_error,
                   &so_error_len) == -1) {
        return -1;
    }
    if (so_error != 0) {
        errno = so_error;
        return -1;
    }
    return 0;
}

/*
 * Connect sockfd to addr, completing the connection if a signal interrupts
 * the blocking connect().
 *
 * Returns 0 on success, or -1 with errno set (e.g. ECONNREFUSED).
 */
static int connect_socket(int sockfd, const struct sockaddr *addr,
                          socklen_t addr_len)
{
    if (connect(sockfd, addr, addr_len) == 0) {
        return 0;
    }
    if (errno != EINTR) {
        return -1;
    }
    return finish_interrupted_connect(sockfd);
}

/*
 * Prepare a connected socket for the poll() loop: make it non-blocking so a
 * read() or send() never stalls the client, and, where MSG_NOSIGNAL is
 * unavailable, disable SIGPIPE on the socket.
 *
 * POLLOUT only promises some free buffer space, so a blocking send() of a
 * large frame could still stall; while stalled the client could not read,
 * and if the server were also waiting on us both sides would deadlock.
 * protocol.md section 2 asks for readiness notification on would-block
 * sockets, so would-block results (EAGAIN) are retried on the next poll().
 *
 * Returns 0, or -1 with errno set by fcntl() or setsockopt().
 */
static int configure_socket(int sockfd)
{
    int flags = fcntl(sockfd, F_GETFL);

    if (flags == -1) {
        return -1;
    }
    if (fcntl(sockfd, F_SETFL, flags | O_NONBLOCK) == -1) {
        return -1;
    }

#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    {
        int on = 1;

        if (setsockopt(sockfd, SOL_SOCKET, SO_NOSIGPIPE, &on,
                       sizeof on) == -1) {
            return -1;
        }
    }
#endif
    return 0;
}

/*
 * See client_internal.h for the full contract.
 *
 * The getaddrinfo() loop (try each result with socket() + connect(), keep
 * the first that works) is adapted from the client example in getaddrinfo(3),
 * https://man7.org/linux/man-pages/man3/getaddrinfo.3.html, restricted to
 * IPv4 TCP and changed to keep the errno of the last failure.
 */
int client_connect_ipv4(const char *host, uint16_t port, int *gai_error)
{
    struct addrinfo hints;
    struct addrinfo *results = NULL;
    struct addrinfo *candidate;
    char port_text[6]; /* "65535" plus NUL. */
    int sockfd = -1;
    int saved_errno = ECONNREFUSED; /* Used only if no address is tried. */
    int rc;

    *gai_error = 0;
    snprintf(port_text, sizeof port_text, "%u", (unsigned int) port);

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;       /* Protocol v1 is IPv4 only. */
    hints.ai_socktype = SOCK_STREAM; /* TCP. */
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_NUMERICSERV; /* port_text is always numeric. */

    rc = getaddrinfo(host, port_text, &hints, &results);
    if (rc != 0) {
        /* getaddrinfo() reports through its return value, not errno. */
        *gai_error = rc;
        errno = EHOSTUNREACH;
        return -1;
    }

    for (candidate = results; candidate != NULL;
         candidate = candidate->ai_next) {
        sockfd = socket(candidate->ai_family, candidate->ai_socktype,
                        candidate->ai_protocol);
        if (sockfd == -1) {
            saved_errno = errno;
            continue;
        }
        if (connect_socket(sockfd, candidate->ai_addr,
                           candidate->ai_addrlen) == 0) {
            break;
        }
        /* Save errno first: close() may overwrite it. */
        saved_errno = errno;
        close(sockfd);
        sockfd = -1;
    }
    freeaddrinfo(results);

    if (sockfd == -1) {
        errno = saved_errno;
        return -1;
    }

    if (configure_socket(sockfd) == -1) {
        saved_errno = errno;
        close(sockfd);
        errno = saved_errno;
        return -1;
    }
    return sockfd;
}

/*
 * See client_internal.h. The client keeps at most one request in flight
 * (protocol.md section 2), so the send buffer only ever holds one frame.
 */
int client_queue_message(client_state_t *state,
                         const protocol_message_t *message)
{
    size_t frame_length = 0;

    if (client_send_pending(state)) {
        errno = EBUSY;
        return -1;
    }
    if (protocol_encode_frame(message, state->send_buf,
                              sizeof state->send_buf, &frame_length) == -1) {
        return -1; /* errno set by the codec. */
    }
    state->send_len = frame_length;
    state->send_off = 0;
    return 0;
}

/* See client_internal.h. */
bool client_send_pending(const client_state_t *state)
{
    return state->send_off < state->send_len;
}

/*
 * See client_internal.h. send() may accept only part of the frame (a
 * partial write); send_off records how far we got so the next POLLOUT
 * resumes from there instead of resending bytes.
 */
int client_flush_send(client_state_t *state)
{
    while (state->send_off < state->send_len) {
        ssize_t written = send(state->sockfd,
                               state->send_buf + state->send_off,
                               state->send_len - state->send_off,
                               CLIENT_SEND_FLAGS);

        if (written == -1) {
            if (errno == EINTR) {
                continue; /* Interrupted before sending anything; retry. */
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0; /* Socket buffer full; wait for POLLOUT. */
            }
            return -1; /* EPIPE, ECONNRESET, ...: the connection is gone. */
        }
        state->send_off += (size_t) written;
    }

    /* Whole frame sent: mark the buffer empty for the next request. */
    state->send_len = 0;
    state->send_off = 0;
    return 0;
}

/*
 * See client_internal.h. One read() per call keeps the poll() loop fair:
 * after each read the caller drains complete frames, so the buffer always
 * has room for the rest of a maximum-sized frame.
 */
ssize_t client_read_socket(client_state_t *state)
{
    size_t space = sizeof state->recv_buf - state->recv_len;
    ssize_t received;

    if (space == 0) {
        /*
         * Cannot happen if the caller drains frames after every read: a full
         * buffer always starts with a complete (or invalid) frame.
         */
        errno = ENOBUFS;
        return -1;
    }

    do {
        received = read(state->sockfd, state->recv_buf + state->recv_len,
                        space);
    } while (received == -1 && errno == EINTR);

    if (received > 0) {
        state->recv_len += (size_t) received;
    }
    return received; /* > 0 data, 0 EOF, -1 error (EAGAIN: nothing yet). */
}

/*
 * See client_internal.h. Frame layout (protocol.md section 2): a 4-byte
 * big-endian payload length, then that many payload bytes.
 */
int client_next_frame(client_state_t *state, protocol_message_t *message)
{
    uint32_t payload_length;
    size_t frame_length;

    /* Partial header: wait for more bytes. */
    if (state->recv_len < PROTOCOL_HEADER_BYTES) {
        return 0;
    }

    /* Rejects lengths of 0 or above 4096, which are fatal framing errors. */
    if (protocol_frame_payload_length(state->recv_buf,
                                      &payload_length) == -1) {
        errno = EPROTO;
        return -1;
    }

    /* Partial payload: wait for more bytes. */
    frame_length = PROTOCOL_HEADER_BYTES + (size_t) payload_length;
    if (state->recv_len < frame_length) {
        return 0;
    }

    /*
     * Any decode failure is fatal for the client, including ENOTSUP (an
     * unknown command token), since the server never sends one; report all
     * of them as EPROTO.
     */
    if (protocol_decode_payload(state->recv_buf + PROTOCOL_HEADER_BYTES,
                                payload_length, message) == -1) {
        errno = EPROTO;
        return -1;
    }

    /*
     * Shift any bytes of the next frame (coalesced reads) to the front.
     * The buffer is at most 4100 bytes, so the copy is cheap.
     */
    state->recv_len -= frame_length;
    memmove(state->recv_buf, state->recv_buf + frame_length,
            state->recv_len);
    return 1;
}
