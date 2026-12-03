#ifndef CSC209_SERVER_INTERNAL_H
#define CSC209_SERVER_INTERNAL_H

/*
 * server_internal.h — private data structures shared by the server's source
 * files. Nothing outside src/server/ should include this header; the public
 * interface is include/server.h.
 *
 * Assisted by Claude and Modified/Reviewed by Cindy
 *
 * How the pieces fit together:
 *
 *   server_state_t            one per running server
 *     ├── listen_fd           the socket new clients connect to
 *     ├── clients[32]         one server_client_t slot per connection
 *     └── tasks[128]          the in-memory task board
 *
 *   server_client_t           one per connected client
 *     ├── recv_buf            raw bytes read but not yet a complete frame
 *     └── send_buf            encoded frames waiting to be written
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol.h"

/* ------------------------------------------------------------------ */
/* Buffer sizes                                                         */
/* ------------------------------------------------------------------ */

/* The receive buffer holds exactly one maximum-size frame (4 + 4096 bytes).
 * Every complete frame is removed as soon as it arrives, so the bytes left
 * over are always less than one frame and the buffer can never overflow. */
#define SERVER_RECV_BUFFER_BYTES PROTOCOL_MAX_FRAME_BYTES

/* Each client's outgoing queue is capped at 64 KiB (architecture.md).
 * A full 128-task LIST is roughly 40 KiB, so it fits in an empty queue.
 * A client that stops reading and lets its queue fill up gets disconnected,
 * so one slow reader cannot use up server memory or hold up other clients. */
#define SERVER_SEND_QUEUE_BYTES (64u * 1024u)

/* ------------------------------------------------------------------ */
/* Task board                                                           */
/* ------------------------------------------------------------------ */

/* One task on the board. Filled in by the request handlers (step 3). */
typedef struct {
    uint32_t id;                    /* 1, 2, 3, ... never reused         */
    protocol_task_status_t status;  /* OPEN, CLAIMED or DONE             */
    uint32_t owner_session_id;      /* 0 means unclaimed                 */
    char description[PROTOCOL_MAX_DESCRIPTION_BYTES + 1u]; /* NUL-ended  */
} server_task_t;

/* ------------------------------------------------------------------ */
/* Per-client session                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    int fd;                     /* connected socket, or -1 if slot unused */

    /* --- protocol/session state (used by the request handlers) --- */
    uint32_t session_id;        /* assigned at accept, sent in WELCOME    */
    bool handshake_done;        /* true after a valid HELLO               */
    uint32_t last_request_id;   /* new requests must use a larger ID      */
    bool watching;              /* subscribed to EVENT frames?            */

    /* --- connection lifecycle flags --- */
    bool close_after_flush;     /* stop reading; close once send queue is
                                   empty (used for QUIT and fatal ERRORs) */
    bool drop;                  /* close this connection at the next
                                   cleanup sweep (EOF, error, overflow)   */

    /* --- input: bytes received but not yet processed --- */
    uint8_t recv_buf[SERVER_RECV_BUFFER_BYTES];
    size_t recv_len;

    /* --- output: queued bytes waiting to be sent ---
     * Valid data is send_buf[send_start .. send_start + send_len). */
    uint8_t send_buf[SERVER_SEND_QUEUE_BYTES];
    size_t send_start;
    size_t send_len;
} server_client_t;

/* ------------------------------------------------------------------ */
/* Whole-server state                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    int listen_fd;                              /* listening socket        */

    server_client_t clients[PROJECT_MAX_CLIENTS];
    size_t client_count;                        /* slots with fd >= 0      */
    uint32_t next_session_id;                   /* starts at 1; 0 = used up */

    server_task_t tasks[PROJECT_MAX_TASKS];
    size_t task_count;
    uint32_t next_task_id;                      /* starts at 1             */
} server_state_t;

/* ------------------------------------------------------------------ */
/* Provided by server.c (networking layer)                              */
/* ------------------------------------------------------------------ */

/*
 * Append one already-encoded frame to a client's send queue. The bytes are
 * written later by the event loop when the socket can accept them.
 * Return 0 on success. If the queue would go over SERVER_SEND_QUEUE_BYTES,
 * mark the client to be dropped and return -1 with errno = ENOBUFS.
 * Return -1 with errno = EPIPE if the client is already closing.
 */
int server_queue_frame(server_client_t *client,
                       const uint8_t *frame,
                       size_t frame_length);

/* ------------------------------------------------------------------ */
/* Provided by the request-handling module (step 3)                     */
/* ------------------------------------------------------------------ */

/*
 * Called once for each complete frame received from a client. The payload
 * does not include the 4-byte length header. The handler decodes it with
 * the codec, updates state, and queues replies and events with
 * server_queue_frame(). To close the client after its reply has been sent,
 * set client->close_after_flush. To close it right away, set client->drop.
 */
void server_handle_frame(server_state_t *state,
                         server_client_t *client,
                         const uint8_t *payload,
                         size_t payload_length);

/*
 * Called just before a client's socket is closed for any reason. The
 * handler reopens the client's CLAIMED tasks and queues TASK_REOPENED
 * events for watchers. It must not queue anything for the client that is
 * closing.
 */
void server_handle_disconnect(server_state_t *state, server_client_t *client);

#endif
