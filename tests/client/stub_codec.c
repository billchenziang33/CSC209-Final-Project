/*
 * stub_codec.c - TEMPORARY test double for the shared codec declared in
 * include/protocol.h. Used only by the client checks in this directory.
 *
 * Bill owns the real codec. This stub exists only so the client checks can
 * run before that codec lands; it covers only what the client needs
 * (encoding client requests and decoding server messages). Once the real
 * codec is on the Bill branch, build with
 *     make CODEC_SRC=<path to the real codec source>
 * and then delete this file. It is never linked into the client program.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-12-02 from docs/protocol.md sections 2-5;
 * to be reviewed, tested and modified by Jennifer.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "protocol.h"

#define MAX_FIELDS 8

/* Return -1 with errno = EPROTO; used for every malformed payload. */
static int malformed(void)
{
    errno = EPROTO;
    return -1;
}

/*
 * Parse an unsigned decimal field: digits only, no leading zero except
 * "0", value at most 4294967295. Returns 0, or -1 if invalid.
 */
static int parse_u32(const char *text, uint32_t *value)
{
    uint64_t result = 0;
    const char *p;

    if (*text == '\0' || (text[0] == '0' && text[1] != '\0')) {
        return -1;
    }
    for (p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return -1;
        }
        result = result * 10u + (uint64_t) (*p - '0');
        if (result > UINT32_MAX) {
            return -1;
        }
    }
    *value = (uint32_t) result;
    return 0;
}

/* Parse a positive ID (request, task or session). Returns 0 or -1. */
static int parse_id(const char *text, uint32_t *value)
{
    return (parse_u32(text, value) == 0 && *value != 0) ? 0 : -1;
}

/* Map OPEN/CLAIMED/DONE to the status enum. Returns 0 or -1. */
static int parse_status(const char *text, protocol_task_status_t *status)
{
    if (strcmp(text, "OPEN") == 0) {
        *status = PROTOCOL_TASK_OPEN;
    } else if (strcmp(text, "CLAIMED") == 0) {
        *status = PROTOCOL_TASK_CLAIMED;
    } else if (strcmp(text, "DONE") == 0) {
        *status = PROTOCOL_TASK_DONE;
    } else {
        return -1;
    }
    return 0;
}

/* Copy a text field of 1..max printable bytes. Returns 0 or -1. */
static int set_text(protocol_message_t *message, const char *text,
                    size_t max)
{
    size_t length = strlen(text);
    size_t i;

    if (length == 0 || length > max) {
        return -1;
    }
    for (i = 0; i < length; i++) {
        if ((unsigned char) text[i] < 0x20 || (unsigned char) text[i] > 0x7e) {
            return -1;
        }
    }
    memcpy(message->text, text, length + 1);
    message->text_length = length;
    return 0;
}

/* Map an ERROR code name to the enum. Returns 0 or -1. */
static int parse_error_code(const char *text, protocol_error_code_t *code)
{
    static const char *const names[] = {
        "BAD_VERSION", "BAD_REQUEST", "UNKNOWN_COMMAND", "TASK_NOT_FOUND",
        "TASK_NOT_OPEN", "NOT_OWNER", "CAPACITY_REACHED", "SERVER_FULL",
        "SERVER_ERROR"
    };
    size_t i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (strcmp(text, names[i]) == 0) {
            *code = (protocol_error_code_t) (PROTOCOL_ERROR_BAD_VERSION + i);
            return 0;
        }
    }
    return -1;
}

/* Map an EVENT kind name to the enum. Returns 0 or -1. */
static int parse_event_kind(const char *text, protocol_event_kind_t *kind)
{
    static const char *const names[] = {
        "TASK_ADDED", "TASK_CLAIMED", "TASK_DONE", "TASK_REOPENED"
    };
    size_t i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (strcmp(text, names[i]) == 0) {
            *kind = (protocol_event_kind_t) (PROTOCOL_EVENT_TASK_ADDED + i);
            return 0;
        }
    }
    return -1;
}

/* Decode the fields of an OK reply (fields[0] is "OK"). */
static int decode_ok(char **fields, int count, protocol_message_t *message)
{
    const char *operation;

    message->type = PROTOCOL_MSG_OK;
    if (count < 3 || parse_id(fields[1], &message->request_id) == -1) {
        return malformed();
    }
    operation = fields[2];
    if (strcmp(operation, "QUIT") == 0 && count == 3) {
        message->operation = PROTOCOL_MSG_QUIT;
        return 0;
    }
    if (count != 4) {
        return malformed();
    }
    if (strcmp(operation, "WATCH") == 0) {
        message->operation = PROTOCOL_MSG_WATCH;
        if (strcmp(fields[3], "ON") == 0) {
            message->enabled = true;
        } else if (strcmp(fields[3], "OFF") != 0) {
            return malformed();
        }
        return 0;
    }
    if (strcmp(operation, "ADD") == 0) {
        message->operation = PROTOCOL_MSG_ADD;
    } else if (strcmp(operation, "CLAIM") == 0) {
        message->operation = PROTOCOL_MSG_CLAIM;
    } else if (strcmp(operation, "DONE") == 0) {
        message->operation = PROTOCOL_MSG_DONE;
    } else {
        return malformed();
    }
    return parse_id(fields[3], &message->task_id) == 0 ? 0 : malformed();
}

/* See include/protocol.h. */
int protocol_frame_payload_length(const uint8_t header[PROTOCOL_HEADER_BYTES],
                                  uint32_t *payload_length)
{
    uint32_t length;

    memcpy(&length, header, sizeof length);
    length = ntohl(length);
    if (length == 0 || length > PROTOCOL_MAX_PAYLOAD_BYTES) {
        errno = EMSGSIZE;
        return -1;
    }
    *payload_length = length;
    return 0;
}

/* See include/protocol.h. Only client-to-server types are supported. */
int protocol_encode_frame(const protocol_message_t *message, uint8_t *frame,
                          size_t frame_capacity, size_t *frame_length)
{
    char payload[PROTOCOL_MAX_PAYLOAD_BYTES + 1];
    unsigned int rid = (unsigned int) message->request_id;
    uint32_t net_length;
    int length;

    switch (message->type) {
    case PROTOCOL_MSG_HELLO:
        length = snprintf(payload, sizeof payload, "HELLO\t%u",
                          (unsigned int) message->version);
        break;
    case PROTOCOL_MSG_ADD:
        length = snprintf(payload, sizeof payload, "ADD\t%u\t%s", rid,
                          message->text);
        break;
    case PROTOCOL_MSG_LIST:
        length = snprintf(payload, sizeof payload, "LIST\t%u", rid);
        break;
    case PROTOCOL_MSG_CLAIM:
    case PROTOCOL_MSG_DONE:
        length = snprintf(payload, sizeof payload, "%s\t%u\t%u",
                          message->type == PROTOCOL_MSG_CLAIM ? "CLAIM"
                                                               : "DONE",
                          rid, (unsigned int) message->task_id);
        break;
    case PROTOCOL_MSG_WATCH:
        length = snprintf(payload, sizeof payload, "WATCH\t%u\t%s", rid,
                          message->enabled ? "ON" : "OFF");
        break;
    case PROTOCOL_MSG_QUIT:
        length = snprintf(payload, sizeof payload, "QUIT\t%u", rid);
        break;
    default:
        errno = EINVAL;
        return -1;
    }

    if (length < 0 || (size_t) length + PROTOCOL_HEADER_BYTES
                          > frame_capacity) {
        errno = EMSGSIZE;
        return -1;
    }
    net_length = htonl((uint32_t) length);
    memcpy(frame, &net_length, PROTOCOL_HEADER_BYTES);
    memcpy(frame + PROTOCOL_HEADER_BYTES, payload, (size_t) length);
    *frame_length = PROTOCOL_HEADER_BYTES + (size_t) length;
    return 0;
}

/*
 * See include/protocol.h. Splits the payload at tabs, then checks the
 * field count and each field for the message type named by field 0.
 */
int protocol_decode_payload(const uint8_t *payload, size_t payload_length,
                            protocol_message_t *message)
{
    char buffer[PROTOCOL_MAX_PAYLOAD_BYTES + 1];
    char *fields[MAX_FIELDS];
    int count = 1;
    size_t i;

    memset(message, 0, sizeof *message);
    if (payload_length == 0 || payload_length > PROTOCOL_MAX_PAYLOAD_BYTES
            || memchr(payload, '\0', payload_length) != NULL) {
        return malformed();
    }
    memcpy(buffer, payload, payload_length);
    buffer[payload_length] = '\0';

    fields[0] = buffer;
    for (i = 0; i < payload_length; i++) {
        if (buffer[i] == '\t') {
            if (count == MAX_FIELDS) {
                return malformed();
            }
            buffer[i] = '\0';
            fields[count++] = buffer + i + 1;
        }
    }

    if (strcmp(fields[0], "WELCOME") == 0 && count == 2) {
        message->type = PROTOCOL_MSG_WELCOME;
        return parse_id(fields[1], &message->session_id) == 0 ? 0
                                                              : malformed();
    }
    if (strcmp(fields[0], "OK") == 0) {
        return decode_ok(fields, count, message);
    }
    if (strcmp(fields[0], "ERROR") == 0 && count == 4) {
        message->type = PROTOCOL_MSG_ERROR;
        if (parse_u32(fields[1], &message->request_id) == -1
                || parse_error_code(fields[2], &message->error_code) == -1
                || set_text(message, fields[3],
                            PROTOCOL_MAX_ERROR_BYTES) == -1) {
            return malformed();
        }
        return 0;
    }
    if (strcmp(fields[0], "LIST_BEGIN") == 0 && count == 3) {
        message->type = PROTOCOL_MSG_LIST_BEGIN;
        if (parse_id(fields[1], &message->request_id) == -1
                || parse_u32(fields[2], &message->item_count) == -1
                || message->item_count > PROJECT_MAX_TASKS) {
            return malformed();
        }
        return 0;
    }
    if (strcmp(fields[0], "LIST_END") == 0 && count == 2) {
        message->type = PROTOCOL_MSG_LIST_END;
        return parse_id(fields[1], &message->request_id) == 0 ? 0
                                                              : malformed();
    }
    if (strcmp(fields[0], "TASK") == 0 && count == 6) {
        message->type = PROTOCOL_MSG_TASK;
        if (parse_id(fields[1], &message->request_id) == -1
                || parse_id(fields[2], &message->task_id) == -1
                || parse_status(fields[3], &message->status) == -1
                || parse_u32(fields[4], &message->owner_session_id) == -1
                || set_text(message, fields[5],
                            PROTOCOL_MAX_DESCRIPTION_BYTES) == -1) {
            return malformed();
        }
        return 0;
    }
    if (strcmp(fields[0], "EVENT") == 0 && count == 6) {
        message->type = PROTOCOL_MSG_EVENT;
        if (parse_event_kind(fields[1], &message->event_kind) == -1
                || parse_id(fields[2], &message->task_id) == -1
                || parse_status(fields[3], &message->status) == -1
                || parse_u32(fields[4], &message->owner_session_id) == -1
                || set_text(message, fields[5],
                            PROTOCOL_MAX_DESCRIPTION_BYTES) == -1) {
            return malformed();
        }
        return 0;
    }
    if (strcmp(fields[0], "HELLO") == 0 && count == 2) {
        /* Decodable so the client can reject it as a wrong-direction type. */
        message->type = PROTOCOL_MSG_HELLO;
        return parse_u32(fields[1], &message->version) == 0 ? 0
                                                            : malformed();
    }
    return malformed();
}
