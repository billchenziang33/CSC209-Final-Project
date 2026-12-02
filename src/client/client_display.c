/*
 * client_display.c - Terminal output for the task-board client.
 *
 * Each server message type has one print function that writes exactly one
 * line and flushes the stream, so output appears immediately and stays in
 * order when stdout is redirected to a file or pipe. Lines start with a tag
 * that says where they came from:
 *   [ok] / [error]  reply to this client's own request
 *   [list]          start and end of a LIST response (TASK rows are indented)
 *   [event]         unsolicited watcher update from the server; may appear
 *                   at any time, even between the rows of a LIST
 *   [client]        local message from the client itself (e.g. bad input)
 * Fields were already validated by the codec and client.c, so these
 * functions only format them.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-11-30 from docs/protocol.md and
 * docs/architecture.md; to be reviewed, tested and modified by Jennifer.
 */

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

#include "client_internal.h"

/* Wire name of a task status (protocol.md section 5). */
static const char *status_name(protocol_task_status_t status)
{
    switch (status) {
    case PROTOCOL_TASK_OPEN:
        return "OPEN";
    case PROTOCOL_TASK_CLAIMED:
        return "CLAIMED";
    case PROTOCOL_TASK_DONE:
        return "DONE";
    }
    return "UNKNOWN"; /* Not reachable for decoded messages. */
}

/* Wire name of an ERROR code (protocol.md section 6). */
static const char *error_code_name(protocol_error_code_t code)
{
    switch (code) {
    case PROTOCOL_ERROR_BAD_VERSION:
        return "BAD_VERSION";
    case PROTOCOL_ERROR_BAD_REQUEST:
        return "BAD_REQUEST";
    case PROTOCOL_ERROR_UNKNOWN_COMMAND:
        return "UNKNOWN_COMMAND";
    case PROTOCOL_ERROR_TASK_NOT_FOUND:
        return "TASK_NOT_FOUND";
    case PROTOCOL_ERROR_TASK_NOT_OPEN:
        return "TASK_NOT_OPEN";
    case PROTOCOL_ERROR_NOT_OWNER:
        return "NOT_OWNER";
    case PROTOCOL_ERROR_CAPACITY_REACHED:
        return "CAPACITY_REACHED";
    case PROTOCOL_ERROR_SERVER_FULL:
        return "SERVER_FULL";
    case PROTOCOL_ERROR_SERVER_ERROR:
        return "SERVER_ERROR";
    }
    return "UNKNOWN"; /* Not reachable for decoded messages. */
}

/*
 * Print the handshake result.
 * Example: "Connected to the task board as session 4."
 */
void client_print_welcome(FILE *out, const protocol_message_t *message)
{
    fprintf(out, "Connected to the task board as session %" PRIu32 ".\n",
            message->session_id);
    fflush(out);
}

/*
 * Print a successful reply. The wording depends on the operation that
 * succeeded; message->operation was already matched against the request.
 * Example: "[ok] ADD: created task #5"
 */
void client_print_ok(FILE *out, const protocol_message_t *message)
{
    switch (message->operation) {
    case PROTOCOL_MSG_ADD:
        fprintf(out, "[ok] ADD: created task #%" PRIu32 "\n",
                message->task_id);
        break;
    case PROTOCOL_MSG_CLAIM:
        fprintf(out, "[ok] CLAIM: you now own task #%" PRIu32 "\n",
                message->task_id);
        break;
    case PROTOCOL_MSG_DONE:
        fprintf(out, "[ok] DONE: task #%" PRIu32 " is complete\n",
                message->task_id);
        break;
    case PROTOCOL_MSG_WATCH:
        fputs(message->enabled
              ? "[ok] WATCH ON: live task events enabled\n"
              : "[ok] WATCH OFF: live task events disabled\n", out);
        break;
    case PROTOCOL_MSG_QUIT:
        fprintf(out, "[ok] QUIT: disconnected from the task board\n");
        break;
    default:
        /* client.c rejects any other operation before printing. */
        fprintf(out, "[ok] request %" PRIu32 " succeeded\n",
                message->request_id);
        break;
    }
    fflush(out);
}

/*
 * Print an ERROR reply with its code and the server's message text.
 * Request ID 0 means a protocol-level error after which the server closes
 * the connection (protocol.md section 6), so it is labelled as fatal.
 * Example: "[error] NOT_OWNER: Task is claimed by another session"
 */
void client_print_error(FILE *out, const protocol_message_t *message)
{
    fprintf(out, "[error]%s %s: %s\n",
            message->request_id == 0 ? " (fatal)" : "",
            error_code_name(message->error_code), message->text);
    fflush(out);
}

/*
 * Print the header of a LIST response.
 * Example: "[list] 3 task(s)" or "[list] no tasks"
 */
void client_print_list_begin(FILE *out, const protocol_message_t *message)
{
    if (message->item_count == 0) {
        fprintf(out, "[list] no tasks\n");
    } else {
        fprintf(out, "[list] %" PRIu32 " task(s)\n", message->item_count);
    }
    fflush(out);
}

/*
 * Print one TASK row of a LIST response, indented under the [list] header.
 * Owner 0 means unclaimed and is shown as "-".
 * Example: "  #3     CLAIMED  owner 2      buy milk"
 */
void client_print_task(FILE *out, const protocol_message_t *message)
{
    if (message->owner_session_id == 0) {
        fprintf(out, "  #%-5" PRIu32 " %-8s owner %-6s %s\n",
                message->task_id, status_name(message->status), "-",
                message->text);
    } else {
        fprintf(out, "  #%-5" PRIu32 " %-8s owner %-6" PRIu32 " %s\n",
                message->task_id, status_name(message->status),
                message->owner_session_id, message->text);
    }
    fflush(out);
}

/*
 * Print the end of a LIST response. Printing it, rather than staying
 * silent, shows clearly where the list stops when [event] lines are mixed
 * into it.
 */
void client_print_list_end(FILE *out, const protocol_message_t *message)
{
    (void) message; /* LIST_END carries only the request ID. */
    fprintf(out, "[list] end\n");
    fflush(out);
}

/*
 * Print an unsolicited watcher event in plain words.
 * Example: "[event] task #3 claimed by session 2: buy milk"
 */
void client_print_event(FILE *out, const protocol_message_t *message)
{
    switch (message->event_kind) {
    case PROTOCOL_EVENT_TASK_ADDED:
        fprintf(out, "[event] task #%" PRIu32 " added: %s\n",
                message->task_id, message->text);
        break;
    case PROTOCOL_EVENT_TASK_CLAIMED:
        fprintf(out, "[event] task #%" PRIu32 " claimed by session %"
                PRIu32 ": %s\n",
                message->task_id, message->owner_session_id, message->text);
        break;
    case PROTOCOL_EVENT_TASK_DONE:
        fprintf(out, "[event] task #%" PRIu32 " completed by session %"
                PRIu32 ": %s\n",
                message->task_id, message->owner_session_id, message->text);
        break;
    case PROTOCOL_EVENT_TASK_REOPENED:
        fprintf(out, "[event] task #%" PRIu32
                " reopened (its owner disconnected): %s\n",
                message->task_id, message->text);
        break;
    default:
        /* Not reachable for decoded messages; show the raw fields. */
        fprintf(out, "[event] task #%" PRIu32 " is now %s: %s\n",
                message->task_id, status_name(message->status),
                message->text);
        break;
    }
    fflush(out);
}

/*
 * Print a message that comes from the client itself rather than the
 * server, such as a diagnostic for an invalid command. Takes printf-style
 * arguments (see client_internal.h).
 * Example: "[client] usage: WATCH ON | WATCH OFF"
 */
void client_print_notice(FILE *out, const char *format, ...)
{
    va_list args;

    fputs("[client] ", out);
    va_start(args, format);
    vfprintf(out, format, args);
    va_end(args);
    fputc('\n', out);
    fflush(out);
}
