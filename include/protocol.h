#ifndef CSC209_PROTOCOL_H
#define CSC209_PROTOCOL_H

/*
 * AI-assisted initial protocol/API draft (OpenAI ChatGPT, 2026-11-29), based
 * on the CSC209 Fall 2026 Sockets Project handout and team agreement.
 * The team must review and understand this interface before submission.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROTOCOL_VERSION 1u
#define PROTOCOL_HEADER_BYTES 4u
#define PROTOCOL_MAX_PAYLOAD_BYTES 4096u
#define PROTOCOL_MAX_FRAME_BYTES (PROTOCOL_HEADER_BYTES + PROTOCOL_MAX_PAYLOAD_BYTES)
#define PROTOCOL_MAX_DESCRIPTION_BYTES 256u
#define PROTOCOL_MAX_ERROR_BYTES 128u
#define PROJECT_MAX_CLIENTS 32u
#define PROJECT_MAX_TASKS 128u

typedef enum {
    PROTOCOL_MSG_HELLO = 1,
    PROTOCOL_MSG_WELCOME,
    PROTOCOL_MSG_ADD,
    PROTOCOL_MSG_LIST,
    PROTOCOL_MSG_CLAIM,
    PROTOCOL_MSG_DONE,
    PROTOCOL_MSG_WATCH,
    PROTOCOL_MSG_QUIT,
    PROTOCOL_MSG_OK,
    PROTOCOL_MSG_ERROR,
    PROTOCOL_MSG_LIST_BEGIN,
    PROTOCOL_MSG_TASK,
    PROTOCOL_MSG_LIST_END,
    PROTOCOL_MSG_EVENT
} protocol_message_type_t;

typedef enum {
    PROTOCOL_TASK_OPEN = 1,
    PROTOCOL_TASK_CLAIMED,
    PROTOCOL_TASK_DONE
} protocol_task_status_t;

typedef enum {
    PROTOCOL_EVENT_TASK_ADDED = 1,
    PROTOCOL_EVENT_TASK_CLAIMED,
    PROTOCOL_EVENT_TASK_DONE,
    PROTOCOL_EVENT_TASK_REOPENED
} protocol_event_kind_t;

typedef enum {
    PROTOCOL_ERROR_BAD_VERSION = 1,
    PROTOCOL_ERROR_BAD_REQUEST,
    PROTOCOL_ERROR_UNKNOWN_COMMAND,
    PROTOCOL_ERROR_TASK_NOT_FOUND,
    PROTOCOL_ERROR_TASK_NOT_OPEN,
    PROTOCOL_ERROR_NOT_OWNER,
    PROTOCOL_ERROR_CAPACITY_REACHED,
    PROTOCOL_ERROR_SERVER_FULL,
    PROTOCOL_ERROR_SERVER_ERROR
} protocol_error_code_t;

/*
 * Fields depend on type: HELLO.version; WELCOME.session_id; ADD.text and
 * request_id; LIST.request_id; CLAIM/DONE.task_id and request_id;
 * WATCH.enabled and request_id; QUIT.request_id; OK.request_id/operation/
 * task_id/enabled; ERROR.request_id/error_code/text;
 * LIST_BEGIN.request_id/item_count; TASK.request_id/task_id/status/
 * owner_session_id/text; LIST_END.request_id; EVENT.event_kind/task_id/
 * status/owner_session_id/text. Text is NUL-terminated in memory, not on wire.
 */
typedef struct {
    protocol_message_type_t type;
    protocol_message_type_t operation;
    uint32_t version;
    uint32_t request_id;
    uint32_t session_id;
    uint32_t task_id;
    uint32_t owner_session_id;
    uint32_t item_count;
    protocol_task_status_t status;
    protocol_event_kind_t event_kind;
    protocol_error_code_t error_code;
    bool enabled;
    size_t text_length;
    char text[PROTOCOL_MAX_DESCRIPTION_BYTES + 1u];
} protocol_message_t;

/* Encode one complete frame. Return 0, or -1 with errno set.
 * On success, *frame_length includes the header. Text length excludes NUL.
 */
int protocol_encode_frame(const protocol_message_t *message,
                          uint8_t *frame,
                          size_t frame_capacity,
                          size_t *frame_length);

/* Decode payload bytes after the header. Return 0 on success.
 * An unsupported command token with a usable request ID returns -1 with
 * errno set to ENOTSUP and that ID in message->request_id. Other malformed
 * payloads return -1 with errno set to EPROTO. A valid HELLO version number
 * is decoded even when the version is unsupported by the application.
 */
int protocol_decode_payload(const uint8_t *payload,
                            size_t payload_length,
                            protocol_message_t *message);

/* Decode/validate a network-order header; return 0 or -1 with errno set. */
int protocol_frame_payload_length(const uint8_t header[PROTOCOL_HEADER_BYTES],
                                  uint32_t *payload_length);

#endif
