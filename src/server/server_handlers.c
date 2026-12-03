/*
 * Assisted by Claude and Modified/Reviewed by Cindy
 *
 * Summary: request handling for the task board
 *
 *   server_handle_frame()        called by server.c for each complete frame
 *     decode payload (codec)
 *     before handshake  -> only HELLO allowed -> WELCOME
 *     after handshake   -> check request ID increases, then dispatch:
 *                          ADD / LIST / CLAIM / DONE / WATCH / QUIT
 *     replies and EVENTs are encoded and queued with server_queue_frame()
 *
 *   server_handle_disconnect()   called by server.c before closing a client
 *     reopen the client's CLAIMED tasks -> TASK_REOPENED to watchers
 */

#include "server_internal.h"
#include "protocol.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

/* Encode a message and append it to the client's send queue. */
static void queue_message(server_client_t *client, const protocol_message_t *msg)
{
    uint8_t frame[PROTOCOL_MAX_FRAME_BYTES];
    size_t frame_length = 0;

    if (protocol_encode_frame(msg, frame, sizeof frame, &frame_length) < 0) {
        client->drop = true;
        return;
    }
    (void)server_queue_frame(client, frame, frame_length);
}


static void send_error(server_client_t *client, uint32_t request_id,
                       protocol_error_code_t code, const char *text)
{
    protocol_message_t msg;
    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_ERROR;
    msg.request_id = request_id;
    msg.error_code = code;
    msg.text_length = strlen(text);
    memcpy(msg.text, text, msg.text_length + 1u);
    queue_message(client, &msg);

    if (request_id == 0) {
        client->close_after_flush = true;
    }
}

static void send_ok(server_client_t *client, uint32_t request_id,
                    protocol_message_type_t operation,
                    uint32_t task_id, bool enabled)
{
    protocol_message_t msg;
    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_OK;
    msg.request_id = request_id;
    msg.operation = operation;
    msg.task_id = task_id;
    msg.enabled = enabled;
    queue_message(client, &msg);
}

/* Find a task by ID, or NULL. */
static server_task_t *find_task(server_state_t *state, uint32_t task_id)
{
    if (task_id == 0 || task_id > state->task_count) {
        return NULL;
    }
    return &state->tasks[task_id - 1u];
}

/* Copy a task's fields into a TASK or EVENT message. */
static void fill_task_fields(protocol_message_t *msg, const server_task_t *task)
{
    msg->task_id = task->id;
    msg->status = task->status;
    msg->owner_session_id = task->owner_session_id;
    msg->text_length = strlen(task->description);
    memcpy(msg->text, task->description, msg->text_length + 1u);
}

/* Send an EVENT about this task to every client that is watching. */
static void broadcast_event(server_state_t *state, protocol_event_kind_t kind,
                            const server_task_t *task)
{
    protocol_message_t msg;
    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_EVENT;
    msg.event_kind = kind;
    fill_task_fields(&msg, task);

    for (size_t i = 0; i < PROJECT_MAX_CLIENTS; i++) {
        server_client_t *other = &state->clients[i];
        if (other->fd >= 0 && !other->drop && other->watching) {
            queue_message(other, &msg);
        }
    }
}

/* ADD: create an OPEN task, reply OK, then notify watchers. */
static void handle_add(server_state_t *state, server_client_t *client,
                       const protocol_message_t *req)
{
    if (state->task_count >= PROJECT_MAX_TASKS) {
        send_error(client, req->request_id, PROTOCOL_ERROR_CAPACITY_REACHED,
                   "Task list is full");
        return;
    }

    server_task_t *task = &state->tasks[state->task_count++];
    task->id = state->next_task_id++;
    task->status = PROTOCOL_TASK_OPEN;
    task->owner_session_id = 0;
    memcpy(task->description, req->text, req->text_length);
    task->description[req->text_length] = '\0';

    send_ok(client, req->request_id, PROTOCOL_MSG_ADD, task->id, false);
    broadcast_event(state, PROTOCOL_EVENT_TASK_ADDED, task);
}

/* LIST: LIST_BEGIN <count>, one TASK per task in ID order, LIST_END. */
static void handle_list(server_state_t *state, server_client_t *client,
                        const protocol_message_t *req)
{
    protocol_message_t msg;

    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_LIST_BEGIN;
    msg.request_id = req->request_id;
    msg.item_count = (uint32_t)state->task_count;
    queue_message(client, &msg);

    for (size_t i = 0; i < state->task_count; i++) {
        memset(&msg, 0, sizeof msg);
        msg.type = PROTOCOL_MSG_TASK;
        msg.request_id = req->request_id;
        fill_task_fields(&msg, &state->tasks[i]);
        queue_message(client, &msg);
    }

    memset(&msg, 0, sizeof msg);
    msg.type = PROTOCOL_MSG_LIST_END;
    msg.request_id = req->request_id;
    queue_message(client, &msg);
}

/* CLAIM: an OPEN task becomes CLAIMED by this session. */
static void handle_claim(server_state_t *state, server_client_t *client,
                         const protocol_message_t *req)
{
    server_task_t *task = find_task(state, req->task_id);
    if (task == NULL) {
        send_error(client, req->request_id, PROTOCOL_ERROR_TASK_NOT_FOUND,
                   "No such task");
        return;
    }
    if (task->status != PROTOCOL_TASK_OPEN) {
        send_error(client, req->request_id, PROTOCOL_ERROR_TASK_NOT_OPEN,
                   "Task is not open");
        return;
    }

    task->status = PROTOCOL_TASK_CLAIMED;
    task->owner_session_id = client->session_id;

    send_ok(client, req->request_id, PROTOCOL_MSG_CLAIM, task->id, false);
    broadcast_event(state, PROTOCOL_EVENT_TASK_CLAIMED, task);
}

/* DONE: a task CLAIMED by this session becomes DONE (owner is kept). */
static void handle_done(server_state_t *state, server_client_t *client,
                        const protocol_message_t *req)
{
    server_task_t *task = find_task(state, req->task_id);
    if (task == NULL) {
        send_error(client, req->request_id, PROTOCOL_ERROR_TASK_NOT_FOUND,
                   "No such task");
        return;
    }
    if (task->status != PROTOCOL_TASK_CLAIMED) {
        send_error(client, req->request_id, PROTOCOL_ERROR_BAD_REQUEST,
                   "Task is not claimed");
        return;
    }
    if (task->owner_session_id != client->session_id) {
        send_error(client, req->request_id, PROTOCOL_ERROR_NOT_OWNER,
                   "Task is claimed by another session");
        return;
    }

    task->status = PROTOCOL_TASK_DONE;

    send_ok(client, req->request_id, PROTOCOL_MSG_DONE, task->id, false);
    broadcast_event(state, PROTOCOL_EVENT_TASK_DONE, task);
}

/* Before the handshake only HELLO 1 is accepted. */
static void handle_handshake(server_client_t *client,
                             const protocol_message_t *msg)
{
    if (msg->type != PROTOCOL_MSG_HELLO) {
        send_error(client, 0, PROTOCOL_ERROR_BAD_REQUEST, "Malformed request");
        return;
    }
    if (msg->version != PROTOCOL_VERSION) {
        send_error(client, 0, PROTOCOL_ERROR_BAD_VERSION,
                   "Unsupported protocol version");
        return;
    }

    client->handshake_done = true;

    protocol_message_t reply;
    memset(&reply, 0, sizeof reply);
    reply.type = PROTOCOL_MSG_WELCOME;
    reply.session_id = client->session_id;
    queue_message(client, &reply);
}



void server_handle_frame(server_state_t *state,
                         server_client_t *client,
                         const uint8_t *payload,
                         size_t payload_length)
{
    protocol_message_t msg;
    memset(&msg, 0, sizeof msg);

    if (protocol_decode_payload(payload, payload_length, &msg) < 0) {
        if (errno == ENOTSUP && client->handshake_done &&
            msg.request_id > client->last_request_id) {
            client->last_request_id = msg.request_id;
            send_error(client, msg.request_id, PROTOCOL_ERROR_UNKNOWN_COMMAND,
                       "Unknown command");
            return;
        }
        send_error(client, 0, PROTOCOL_ERROR_BAD_REQUEST, "Malformed request");
        return;
    }

    if (!client->handshake_done) {
        handle_handshake(client, &msg);
        return;
    }

    /* Request IDs must strictly increase on each connection. */
    if (msg.request_id <= client->last_request_id) {
        send_error(client, 0, PROTOCOL_ERROR_BAD_REQUEST, "Malformed request");
        return;
    }

    switch (msg.type) {
    case PROTOCOL_MSG_ADD:
        client->last_request_id = msg.request_id;
        handle_add(state, client, &msg);
        break;
    case PROTOCOL_MSG_LIST:
        client->last_request_id = msg.request_id;
        handle_list(state, client, &msg);
        break;
    case PROTOCOL_MSG_CLAIM:
        client->last_request_id = msg.request_id;
        handle_claim(state, client, &msg);
        break;
    case PROTOCOL_MSG_DONE:
        client->last_request_id = msg.request_id;
        handle_done(state, client, &msg);
        break;
    case PROTOCOL_MSG_WATCH:
        client->last_request_id = msg.request_id;
        client->watching = msg.enabled;
        send_ok(client, msg.request_id, PROTOCOL_MSG_WATCH, 0, msg.enabled);
        break;
    case PROTOCOL_MSG_QUIT:
        client->last_request_id = msg.request_id;
        send_ok(client, msg.request_id, PROTOCOL_MSG_QUIT, 0, false);
        client->close_after_flush = true;
        break;
    default:
        /* A second HELLO, or a server-to-client message type. */
        send_error(client, 0, PROTOCOL_ERROR_BAD_REQUEST, "Malformed request");
        break;
    }
}

void server_handle_disconnect(server_state_t *state, server_client_t *client)
{
    /* Only CLAIMED tasks reopen. DONE tasks keep their owner. */
    for (size_t i = 0; i < state->task_count; i++) {
        server_task_t *task = &state->tasks[i];
        if (task->status == PROTOCOL_TASK_CLAIMED &&
            task->owner_session_id == client->session_id) {
            task->status = PROTOCOL_TASK_OPEN;
            task->owner_session_id = 0;
            broadcast_event(state, PROTOCOL_EVENT_TASK_REOPENED, task);
        }
    }
}
