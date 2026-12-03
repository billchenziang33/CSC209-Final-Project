/*
 * Focused tests for the shared wire codec. The codec and protocol tests are
 * project-written from the team protocol in docs/protocol.md; message data
 * is never serialized as a C struct.
 */
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "protocol.h"

static int same_message(const protocol_message_t *a,
                        const protocol_message_t *b)
{
    return a->type == b->type && a->operation == b->operation
        && a->version == b->version && a->request_id == b->request_id
        && a->session_id == b->session_id && a->task_id == b->task_id
        && a->owner_session_id == b->owner_session_id
        && a->item_count == b->item_count && a->status == b->status
        && a->event_kind == b->event_kind && a->error_code == b->error_code
        && a->enabled == b->enabled && a->text_length == b->text_length
        && memcmp(a->text, b->text, a->text_length + 1u) == 0;
}

static void round_trip(const protocol_message_t *input)
{
    uint8_t frame[PROTOCOL_MAX_FRAME_BYTES];
    uint8_t expected_header[PROTOCOL_HEADER_BYTES];
    uint32_t net_length;
    uint32_t payload_length;
    size_t frame_length = 0;
    protocol_message_t output;

    assert(protocol_encode_frame(input, frame, sizeof frame, &frame_length) == 0);
    assert(frame_length >= PROTOCOL_HEADER_BYTES + 1u);
    memcpy(&net_length, frame, sizeof net_length);
    payload_length = ntohl(net_length);
    assert(frame_length == PROTOCOL_HEADER_BYTES + payload_length);
    memcpy(expected_header, frame, PROTOCOL_HEADER_BYTES);
    assert(protocol_frame_payload_length(expected_header, &payload_length) == 0);
    assert(payload_length == frame_length - PROTOCOL_HEADER_BYTES);
    assert(protocol_decode_payload(frame + PROTOCOL_HEADER_BYTES,
                                   payload_length, &output) == 0);
    assert(same_message(input, &output));
}

static void test_all_message_types(void)
{
    protocol_message_t m;

#define INIT(type_value) do { memset(&m, 0, sizeof m); m.type = (type_value); } while (0)
    INIT(PROTOCOL_MSG_HELLO); m.version = 1; round_trip(&m);
    INIT(PROTOCOL_MSG_WELCOME); m.session_id = 19; round_trip(&m);
    INIT(PROTOCOL_MSG_ADD); m.request_id = 1; strcpy(m.text, "write report"); m.text_length = strlen(m.text); round_trip(&m);
    INIT(PROTOCOL_MSG_LIST); m.request_id = 2; round_trip(&m);
    INIT(PROTOCOL_MSG_CLAIM); m.request_id = 3; m.task_id = 7; round_trip(&m);
    INIT(PROTOCOL_MSG_DONE); m.request_id = 4; m.task_id = 7; round_trip(&m);
    INIT(PROTOCOL_MSG_WATCH); m.request_id = 5; m.enabled = true; round_trip(&m);
    INIT(PROTOCOL_MSG_QUIT); m.request_id = 6; round_trip(&m);
    INIT(PROTOCOL_MSG_OK); m.request_id = 7; m.operation = PROTOCOL_MSG_ADD; m.task_id = 8; round_trip(&m);
    INIT(PROTOCOL_MSG_OK); m.request_id = 8; m.operation = PROTOCOL_MSG_WATCH; m.enabled = false; round_trip(&m);
    INIT(PROTOCOL_MSG_OK); m.request_id = 9; m.operation = PROTOCOL_MSG_QUIT; round_trip(&m);
    INIT(PROTOCOL_MSG_ERROR); m.request_id = 0; m.error_code = PROTOCOL_ERROR_SERVER_FULL; strcpy(m.text, "Server is full"); m.text_length = strlen(m.text); round_trip(&m);
    INIT(PROTOCOL_MSG_LIST_BEGIN); m.request_id = 10; m.item_count = 1; round_trip(&m);
    INIT(PROTOCOL_MSG_TASK); m.request_id = 10; m.task_id = 8; m.status = PROTOCOL_TASK_CLAIMED; m.owner_session_id = 19; strcpy(m.text, "write report"); m.text_length = strlen(m.text); round_trip(&m);
    INIT(PROTOCOL_MSG_LIST_END); m.request_id = 10; round_trip(&m);
    INIT(PROTOCOL_MSG_EVENT); m.event_kind = PROTOCOL_EVENT_TASK_REOPENED; m.task_id = 8; m.status = PROTOCOL_TASK_OPEN; strcpy(m.text, "write report"); m.text_length = strlen(m.text); round_trip(&m);
#undef INIT
}

static void expect_bad(const char *payload)
{
    protocol_message_t message;
    assert(protocol_decode_payload((const uint8_t *) payload, strlen(payload),
                                   &message) == -1);
    assert(errno == EPROTO);
}

static void test_invalid_payloads(void)
{
    uint8_t header[PROTOCOL_HEADER_BYTES];
    uint32_t length;
    uint32_t net_length;
    protocol_message_t message;
    static const char *const invalid[] = {
        "", "LIST\t0", "LIST\t01", "LIST\t+1", "CLAIM\t1\t0",
        "WATCH\t1\tMAYBE", "ADD\t1\t", "ADD\t1\tbad\ttext",
        "WELCOME\t0", "LIST_BEGIN\t1\t129", "ERROR\t1\tNOPE\terror",
        "TASK\t1\t1\tUNKNOWN\t0\ttask", "QUIT\t1\t2"
    };
    size_t i;

    memset(header, 0, sizeof header);
    assert(protocol_frame_payload_length(header, &length) == -1);
    assert(errno == EMSGSIZE);
    net_length = htonl(PROTOCOL_MAX_PAYLOAD_BYTES + 1u);
    memcpy(header, &net_length, sizeof net_length);
    assert(protocol_frame_payload_length(header, &length) == -1);
    assert(errno == EMSGSIZE);
    for (i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        expect_bad(invalid[i]);
    }
    {
        static const uint8_t embedded_nul[] = { 'L','I','S','T','\t','1','\0' };
        assert(protocol_decode_payload(embedded_nul, sizeof embedded_nul,
                                       &message) == -1);
        assert(errno == EPROTO);
    }
}

static void test_unknown_command(void)
{
    static const uint8_t payload[] = "FROB\t42\textra field";
    protocol_message_t message;

    assert(protocol_decode_payload(payload, sizeof payload - 1u, &message) == -1);
    assert(errno == ENOTSUP);
    assert(message.request_id == 42);
}

int main(void)
{
    test_all_message_types();
    test_invalid_payloads();
    test_unknown_command();
    puts("protocol codec: all checks passed");
    return 0;
}
