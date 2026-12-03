/*
 * Shared protocol-v1 codec for the CSC209 task board.
 *
 * Attribution: AI-assisted implementation drafted with OpenAI ChatGPT
 * (Codex, 2026-12-02) from the team-authored contract in docs/protocol.md
 * and interface in include/protocol.h. The team must review and understand
 * this code before submission.
 */
#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define PROTOCOL_MAX_FIELDS (PROTOCOL_MAX_PAYLOAD_BYTES + 1u)

static int malformed(void)
{
    errno = EPROTO;
    return -1;
}

static int parse_u32(const char *text, uint32_t *value)
{
    uint64_t result = 0;
    const unsigned char *p = (const unsigned char *) text;

    if (text == NULL || value == NULL || *p == '\0'
            || (*p == '0' && p[1] != '\0')) {
        return -1;
    }
    for (; *p != '\0'; ++p) {
        uint32_t digit;
        if (*p < '0' || *p > '9') {
            return -1;
        }
        digit = (uint32_t) (*p - '0');
        if (result > (UINT32_MAX - digit) / 10u) {
            return -1;
        }
        result = result * 10u + digit;
    }
    *value = (uint32_t) result;
    return 0;
}

static int parse_id(const char *text, uint32_t *value)
{
    return parse_u32(text, value) == 0 && *value != 0 ? 0 : -1;
}

static int copy_text(protocol_message_t *message, const char *text,
                     size_t max_length)
{
    size_t length = strlen(text);
    size_t i;

    if (length == 0 || length > max_length) {
        return -1;
    }
    for (i = 0; i < length; ++i) {
        unsigned char ch = (unsigned char) text[i];
        if (ch < 0x20u || ch > 0x7eu) {
            return -1;
        }
    }
    memcpy(message->text, text, length + 1u);
    message->text_length = length;
    return 0;
}

static int valid_text(const protocol_message_t *message, size_t max_length)
{
    size_t i;

    if (message->text_length == 0 || message->text_length > max_length
            || message->text[message->text_length] != '\0') {
        return 0;
    }
    for (i = 0; i < message->text_length; ++i) {
        unsigned char ch = (unsigned char) message->text[i];
        if (ch < 0x20u || ch > 0x7eu) {
            return 0;
        }
    }
    return 1;
}

static const char *status_name(protocol_task_status_t status)
{
    switch (status) {
    case PROTOCOL_TASK_OPEN: return "OPEN";
    case PROTOCOL_TASK_CLAIMED: return "CLAIMED";
    case PROTOCOL_TASK_DONE: return "DONE";
    default: return NULL;
    }
}

static const char *event_name(protocol_event_kind_t kind)
{
    switch (kind) {
    case PROTOCOL_EVENT_TASK_ADDED: return "TASK_ADDED";
    case PROTOCOL_EVENT_TASK_CLAIMED: return "TASK_CLAIMED";
    case PROTOCOL_EVENT_TASK_DONE: return "TASK_DONE";
    case PROTOCOL_EVENT_TASK_REOPENED: return "TASK_REOPENED";
    default: return NULL;
    }
}

static const char *error_name(protocol_error_code_t code)
{
    switch (code) {
    case PROTOCOL_ERROR_BAD_VERSION: return "BAD_VERSION";
    case PROTOCOL_ERROR_BAD_REQUEST: return "BAD_REQUEST";
    case PROTOCOL_ERROR_UNKNOWN_COMMAND: return "UNKNOWN_COMMAND";
    case PROTOCOL_ERROR_TASK_NOT_FOUND: return "TASK_NOT_FOUND";
    case PROTOCOL_ERROR_TASK_NOT_OPEN: return "TASK_NOT_OPEN";
    case PROTOCOL_ERROR_NOT_OWNER: return "NOT_OWNER";
    case PROTOCOL_ERROR_CAPACITY_REACHED: return "CAPACITY_REACHED";
    case PROTOCOL_ERROR_SERVER_FULL: return "SERVER_FULL";
    case PROTOCOL_ERROR_SERVER_ERROR: return "SERVER_ERROR";
    default: return NULL;
    }
}

static int encode_payload(const protocol_message_t *m, char *payload,
                          size_t capacity)
{
    const char *status;
    const char *event;
    const char *error;
    int n = -1;

    switch (m->type) {
    case PROTOCOL_MSG_HELLO:
        n = snprintf(payload, capacity, "HELLO\t%u", (unsigned) m->version);
        break;
    case PROTOCOL_MSG_WELCOME:
        if (m->session_id == 0) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "WELCOME\t%u", (unsigned) m->session_id);
        break;
    case PROTOCOL_MSG_ADD:
        if (m->request_id == 0 || !valid_text(m, PROTOCOL_MAX_DESCRIPTION_BYTES)) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "ADD\t%u\t%.*s", (unsigned) m->request_id, (int) m->text_length, m->text);
        break;
    case PROTOCOL_MSG_LIST:
    case PROTOCOL_MSG_QUIT:
        if (m->request_id == 0) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "%s\t%u", m->type == PROTOCOL_MSG_LIST ? "LIST" : "QUIT", (unsigned) m->request_id);
        break;
    case PROTOCOL_MSG_CLAIM:
    case PROTOCOL_MSG_DONE:
        if (m->request_id == 0 || m->task_id == 0) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "%s\t%u\t%u", m->type == PROTOCOL_MSG_CLAIM ? "CLAIM" : "DONE", (unsigned) m->request_id, (unsigned) m->task_id);
        break;
    case PROTOCOL_MSG_WATCH:
        if (m->request_id == 0) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "WATCH\t%u\t%s", (unsigned) m->request_id, m->enabled ? "ON" : "OFF");
        break;
    case PROTOCOL_MSG_OK:
        if (m->request_id == 0) { errno = EINVAL; return -1; }
        if (m->operation == PROTOCOL_MSG_QUIT) {
            n = snprintf(payload, capacity, "OK\t%u\tQUIT", (unsigned) m->request_id);
        } else if (m->operation == PROTOCOL_MSG_WATCH) {
            n = snprintf(payload, capacity, "OK\t%u\tWATCH\t%s", (unsigned) m->request_id, m->enabled ? "ON" : "OFF");
        } else if (m->operation == PROTOCOL_MSG_ADD || m->operation == PROTOCOL_MSG_CLAIM || m->operation == PROTOCOL_MSG_DONE) {
            if (m->task_id == 0) { errno = EINVAL; return -1; }
            n = snprintf(payload, capacity, "OK\t%u\t%s\t%u", (unsigned) m->request_id, m->operation == PROTOCOL_MSG_ADD ? "ADD" : m->operation == PROTOCOL_MSG_CLAIM ? "CLAIM" : "DONE", (unsigned) m->task_id);
        } else { errno = EINVAL; return -1; }
        break;
    case PROTOCOL_MSG_ERROR:
        error = error_name(m->error_code);
        if (error == NULL || !valid_text(m, PROTOCOL_MAX_ERROR_BYTES)) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "ERROR\t%u\t%s\t%.*s", (unsigned) m->request_id, error, (int) m->text_length, m->text);
        break;
    case PROTOCOL_MSG_LIST_BEGIN:
        if (m->request_id == 0 || m->item_count > PROJECT_MAX_TASKS) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "LIST_BEGIN\t%u\t%u", (unsigned) m->request_id, (unsigned) m->item_count);
        break;
    case PROTOCOL_MSG_TASK:
        status = status_name(m->status);
        if (m->request_id == 0 || m->task_id == 0 || status == NULL || !valid_text(m, PROTOCOL_MAX_DESCRIPTION_BYTES)) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "TASK\t%u\t%u\t%s\t%u\t%.*s", (unsigned) m->request_id, (unsigned) m->task_id, status, (unsigned) m->owner_session_id, (int) m->text_length, m->text);
        break;
    case PROTOCOL_MSG_LIST_END:
        if (m->request_id == 0) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "LIST_END\t%u", (unsigned) m->request_id);
        break;
    case PROTOCOL_MSG_EVENT:
        status = status_name(m->status);
        event = event_name(m->event_kind);
        if (m->task_id == 0 || status == NULL || event == NULL || !valid_text(m, PROTOCOL_MAX_DESCRIPTION_BYTES)) { errno = EINVAL; return -1; }
        n = snprintf(payload, capacity, "EVENT\t%s\t%u\t%s\t%u\t%.*s", event, (unsigned) m->task_id, status, (unsigned) m->owner_session_id, (int) m->text_length, m->text);
        break;
    default:
        errno = EINVAL;
        return -1;
    }
    if (n < 0 || (size_t) n >= capacity || (size_t) n > PROTOCOL_MAX_PAYLOAD_BYTES) {
        errno = EMSGSIZE;
        return -1;
    }
    return n;
}

int protocol_encode_frame(const protocol_message_t *message, uint8_t *frame,
                          size_t frame_capacity, size_t *frame_length)
{
    char payload[PROTOCOL_MAX_PAYLOAD_BYTES + 1u];
    uint32_t network_length;
    int payload_length;

    if (message == NULL || frame == NULL || frame_length == NULL) {
        errno = EINVAL;
        return -1;
    }
    payload_length = encode_payload(message, payload, sizeof payload);
    if (payload_length < 0) {
        return -1;
    }
    if (frame_capacity < PROTOCOL_HEADER_BYTES + (size_t) payload_length) {
        errno = EMSGSIZE;
        return -1;
    }
    network_length = htonl((uint32_t) payload_length);
    memcpy(frame, &network_length, PROTOCOL_HEADER_BYTES);
    memcpy(frame + PROTOCOL_HEADER_BYTES, payload, (size_t) payload_length);
    *frame_length = PROTOCOL_HEADER_BYTES + (size_t) payload_length;
    return 0;
}

int protocol_frame_payload_length(const uint8_t header[PROTOCOL_HEADER_BYTES],
                                  uint32_t *payload_length)
{
    uint32_t network_length;

    if (header == NULL || payload_length == NULL) {
        errno = EINVAL;
        return -1;
    }
    memcpy(&network_length, header, sizeof network_length);
    *payload_length = ntohl(network_length);
    if (*payload_length == 0 || *payload_length > PROTOCOL_MAX_PAYLOAD_BYTES) {
        errno = EMSGSIZE;
        return -1;
    }
    return 0;
}

static int parse_status(const char *text, protocol_task_status_t *status)
{
    if (strcmp(text, "OPEN") == 0) *status = PROTOCOL_TASK_OPEN;
    else if (strcmp(text, "CLAIMED") == 0) *status = PROTOCOL_TASK_CLAIMED;
    else if (strcmp(text, "DONE") == 0) *status = PROTOCOL_TASK_DONE;
    else return -1;
    return 0;
}

static int parse_event(const char *text, protocol_event_kind_t *kind)
{
    if (strcmp(text, "TASK_ADDED") == 0) *kind = PROTOCOL_EVENT_TASK_ADDED;
    else if (strcmp(text, "TASK_CLAIMED") == 0) *kind = PROTOCOL_EVENT_TASK_CLAIMED;
    else if (strcmp(text, "TASK_DONE") == 0) *kind = PROTOCOL_EVENT_TASK_DONE;
    else if (strcmp(text, "TASK_REOPENED") == 0) *kind = PROTOCOL_EVENT_TASK_REOPENED;
    else return -1;
    return 0;
}

static int parse_error(const char *text, protocol_error_code_t *code)
{
    unsigned value;
    for (value = PROTOCOL_ERROR_BAD_VERSION;
         value <= PROTOCOL_ERROR_SERVER_ERROR; ++value) {
        if (strcmp(text, error_name((protocol_error_code_t) value)) == 0) {
            *code = (protocol_error_code_t) value;
            return 0;
        }
    }
    return -1;
}

static int decode_ok(char **f, size_t count, protocol_message_t *m)
{
    if (count < 3u || parse_id(f[1], &m->request_id) == -1) return malformed();
    m->type = PROTOCOL_MSG_OK;
    if (strcmp(f[2], "QUIT") == 0 && count == 3u) {
        m->operation = PROTOCOL_MSG_QUIT;
        return 0;
    }
    if (count != 4u) return malformed();
    if (strcmp(f[2], "WATCH") == 0) {
        m->operation = PROTOCOL_MSG_WATCH;
        if (strcmp(f[3], "ON") == 0) m->enabled = true;
        else if (strcmp(f[3], "OFF") != 0) return malformed();
        return 0;
    }
    if (strcmp(f[2], "ADD") == 0) m->operation = PROTOCOL_MSG_ADD;
    else if (strcmp(f[2], "CLAIM") == 0) m->operation = PROTOCOL_MSG_CLAIM;
    else if (strcmp(f[2], "DONE") == 0) m->operation = PROTOCOL_MSG_DONE;
    else return malformed();
    return parse_id(f[3], &m->task_id) == 0 ? 0 : malformed();
}

static int unknown_command(const uint8_t *payload, size_t length,
                           protocol_message_t *m)
{
    size_t token_end = 0;
    size_t id_end;
    char token[64];
    char id_text[16];
    size_t token_length;
    size_t id_length;
    size_t i;

    while (token_end < length && payload[token_end] != '\t') ++token_end;
    if (token_end == 0 || token_end >= length || token_end >= sizeof token) return malformed();
    for (i = 0; i < token_end; ++i) {
        if (!((payload[i] >= 'A' && payload[i] <= 'Z') || payload[i] == '_')) return malformed();
    }
    id_end = token_end + 1u;
    while (id_end < length && payload[id_end] != '\t') ++id_end;
    if (id_end == token_end + 1u || id_end - token_end - 1u >= sizeof id_text) return malformed();
    token_length = token_end;
    id_length = id_end - token_end - 1u;
    memcpy(token, payload, token_length); token[token_length] = '\0';
    memcpy(id_text, payload + token_end + 1u, id_length); id_text[id_length] = '\0';
    if (strcmp(token, "HELLO") == 0 || strcmp(token, "WELCOME") == 0
            || strcmp(token, "ADD") == 0 || strcmp(token, "LIST") == 0
            || strcmp(token, "CLAIM") == 0 || strcmp(token, "DONE") == 0
            || strcmp(token, "WATCH") == 0 || strcmp(token, "QUIT") == 0
            || strcmp(token, "OK") == 0 || strcmp(token, "ERROR") == 0
            || strcmp(token, "LIST_BEGIN") == 0 || strcmp(token, "TASK") == 0
            || strcmp(token, "LIST_END") == 0 || strcmp(token, "EVENT") == 0) {
        return malformed();
    }
    if (parse_id(id_text, &m->request_id) == -1) return malformed();
    for (i = id_end; i < length; ++i) {
        if (payload[i] != '\t' && (payload[i] < 0x20u || payload[i] > 0x7eu)) return malformed();
    }
    errno = ENOTSUP;
    return -1;
}

int protocol_decode_payload(const uint8_t *payload, size_t payload_length,
                            protocol_message_t *message)
{
    char buffer[PROTOCOL_MAX_PAYLOAD_BYTES + 1u];
    char *fields[PROTOCOL_MAX_FIELDS];
    size_t count = 1;
    size_t i;

    if (payload == NULL || message == NULL || payload_length == 0
            || payload_length > PROTOCOL_MAX_PAYLOAD_BYTES
            || memchr(payload, '\0', payload_length) != NULL) {
        return malformed();
    }
    memset(message, 0, sizeof *message);
    memcpy(buffer, payload, payload_length);
    buffer[payload_length] = '\0';
    fields[0] = buffer;
    for (i = 0; i < payload_length; ++i) {
        unsigned char ch = (unsigned char) buffer[i];
        if (ch != '\t' && (ch < 0x20u || ch > 0x7eu)) return malformed();
        if (ch == '\t') {
            if (count == PROTOCOL_MAX_FIELDS) return malformed();
            buffer[i] = '\0';
            fields[count++] = buffer + i + 1u;
        }
    }

    if (strcmp(fields[0], "HELLO") == 0 && count == 2u) {
        message->type = PROTOCOL_MSG_HELLO;
        return parse_u32(fields[1], &message->version) == 0 ? 0 : malformed();
    }
    if (strcmp(fields[0], "WELCOME") == 0 && count == 2u) {
        message->type = PROTOCOL_MSG_WELCOME;
        return parse_id(fields[1], &message->session_id) == 0 ? 0 : malformed();
    }
    if (strcmp(fields[0], "ADD") == 0 && count == 3u) {
        message->type = PROTOCOL_MSG_ADD;
        if (parse_id(fields[1], &message->request_id) == -1
                || copy_text(message, fields[2], PROTOCOL_MAX_DESCRIPTION_BYTES) == -1) return malformed();
        return 0;
    }
    if ((strcmp(fields[0], "LIST") == 0 || strcmp(fields[0], "QUIT") == 0)
            && count == 2u) {
        message->type = strcmp(fields[0], "LIST") == 0 ? PROTOCOL_MSG_LIST : PROTOCOL_MSG_QUIT;
        return parse_id(fields[1], &message->request_id) == 0 ? 0 : malformed();
    }
    if ((strcmp(fields[0], "CLAIM") == 0 || strcmp(fields[0], "DONE") == 0)
            && count == 3u) {
        message->type = strcmp(fields[0], "CLAIM") == 0 ? PROTOCOL_MSG_CLAIM : PROTOCOL_MSG_DONE;
        if (parse_id(fields[1], &message->request_id) == -1 || parse_id(fields[2], &message->task_id) == -1) return malformed();
        return 0;
    }
    if (strcmp(fields[0], "WATCH") == 0 && count == 3u) {
        message->type = PROTOCOL_MSG_WATCH;
        if (parse_id(fields[1], &message->request_id) == -1) return malformed();
        if (strcmp(fields[2], "ON") == 0) message->enabled = true;
        else if (strcmp(fields[2], "OFF") != 0) return malformed();
        return 0;
    }
    if (strcmp(fields[0], "OK") == 0) return decode_ok(fields, count, message);
    if (strcmp(fields[0], "ERROR") == 0 && count == 4u) {
        message->type = PROTOCOL_MSG_ERROR;
        if (parse_u32(fields[1], &message->request_id) == -1
                || parse_error(fields[2], &message->error_code) == -1
                || copy_text(message, fields[3], PROTOCOL_MAX_ERROR_BYTES) == -1) return malformed();
        return 0;
    }
    if (strcmp(fields[0], "LIST_BEGIN") == 0 && count == 3u) {
        message->type = PROTOCOL_MSG_LIST_BEGIN;
        if (parse_id(fields[1], &message->request_id) == -1
                || parse_u32(fields[2], &message->item_count) == -1
                || message->item_count > PROJECT_MAX_TASKS) return malformed();
        return 0;
    }
    if (strcmp(fields[0], "TASK") == 0 && count == 6u) {
        message->type = PROTOCOL_MSG_TASK;
        if (parse_id(fields[1], &message->request_id) == -1
                || parse_id(fields[2], &message->task_id) == -1
                || parse_status(fields[3], &message->status) == -1
                || parse_u32(fields[4], &message->owner_session_id) == -1
                || copy_text(message, fields[5], PROTOCOL_MAX_DESCRIPTION_BYTES) == -1) return malformed();
        return 0;
    }
    if (strcmp(fields[0], "LIST_END") == 0 && count == 2u) {
        message->type = PROTOCOL_MSG_LIST_END;
        return parse_id(fields[1], &message->request_id) == 0 ? 0 : malformed();
    }
    if (strcmp(fields[0], "EVENT") == 0 && count == 6u) {
        message->type = PROTOCOL_MSG_EVENT;
        if (parse_event(fields[1], &message->event_kind) == -1
                || parse_id(fields[2], &message->task_id) == -1
                || parse_status(fields[3], &message->status) == -1
                || parse_u32(fields[4], &message->owner_session_id) == -1
                || copy_text(message, fields[5], PROTOCOL_MAX_DESCRIPTION_BYTES) == -1) return malformed();
        return 0;
    }
    return unknown_command(payload, payload_length, message);
}
