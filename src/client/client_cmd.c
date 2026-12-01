/*
 * client_cmd.c - Translate terminal input lines into task-board requests.
 *
 * Accepted commands, one per line (docs/architecture.md, "Runtime design"):
 *   ADD <description>   LIST   CLAIM <task_id>   DONE <task_id>
 *   WATCH ON   WATCH OFF   QUIT
 *
 * Local syntax rules:
 *   - Command words are uppercase and separated from their argument by
 *     exactly one space; everything after "ADD " is the description.
 *   - One trailing '\r' is ignored, so files saved with Windows line
 *     endings still work. Lines that are empty or only spaces/tabs are
 *     ignored.
 *   - A task ID is decimal digits only with a value from 1 to 4294967295.
 *     Leading zeros are accepted here; the codec always encodes the
 *     canonical form required on the wire (protocol.md section 2).
 *   - A description is 1-256 printable ASCII bytes (0x20-0x7e), so it can
 *     never contain a tab or control byte that would break the wire format.
 * Rejecting bad input here means the server never sees it: the client
 * prints a diagnostic and no request ID is consumed.
 *
 * This file performs no I/O, so it can be unit-tested on its own.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-11-30 from docs/protocol.md,
 * docs/architecture.md and docs/JENNIFER_CLIENT_MODULE.md; to be reviewed,
 * tested and modified by Jennifer.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "client_internal.h"

/* Largest task ID allowed by protocol.md section 2. */
#define CLIENT_MAX_TASK_ID UINT32_MAX

/*
 * Return true if the length bytes at text equal the NUL-terminated word.
 * Comparing lengths first stops "LISTX" from matching "LIST".
 */
static bool word_equals(const char *text, size_t length, const char *word)
{
    size_t word_length = strlen(word);

    return length == word_length && memcmp(text, word, length) == 0;
}

/* Return true if line holds only spaces and tabs (or nothing at all). */
static bool is_blank(const char *line, size_t length)
{
    size_t i;

    for (i = 0; i < length; i++) {
        if (line[i] != ' ' && line[i] != '\t') {
            return false;
        }
    }
    return true;
}

/*
 * Parse a task ID argument.
 *
 * Parameters:
 *   text, length - the argument bytes (not NUL-terminated).
 *   task_id      - receives the value on success.
 *
 * Returns 0 if text is 1 or more decimal digits with a value from 1 to
 * 4294967295, otherwise -1. Signs, spaces and other characters are rejected.
 * strtoul() is not used because it accepts leading spaces, a sign and
 * wraps negative input, all of which this format forbids.
 */
static int parse_task_id(const char *text, size_t length, uint32_t *task_id)
{
    uint64_t value = 0;
    size_t i;

    if (length == 0) {
        return -1;
    }
    for (i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return -1;
        }
        value = value * 10u + (uint64_t) (text[i] - '0');
        /* Stop as soon as it is too large, so value cannot overflow. */
        if (value > CLIENT_MAX_TASK_ID) {
            return -1;
        }
    }
    if (value == 0) {
        return -1; /* Task IDs start at 1. */
    }
    *task_id = (uint32_t) value;
    return 0;
}

/*
 * Fill message for "ADD <description>".
 *
 * Parameters:
 *   text, length - the description bytes after "ADD ".
 *   message      - zeroed request to fill.
 *   diagnostic   - set to a static explanation on failure.
 *
 * Returns 0, or -1 if the description is empty, longer than 256 bytes, or
 * contains a byte outside printable ASCII (tab included).
 */
static int parse_add(const char *text, size_t length,
                     protocol_message_t *message, const char **diagnostic)
{
    size_t i;

    if (length == 0) {
        *diagnostic = "usage: ADD <description>";
        return -1;
    }
    if (length > PROTOCOL_MAX_DESCRIPTION_BYTES) {
        *diagnostic = "description is longer than 256 characters";
        return -1;
    }
    for (i = 0; i < length; i++) {
        unsigned char byte = (unsigned char) text[i];

        if (byte < 0x20 || byte > 0x7e) {
            *diagnostic = "description may contain only printable ASCII "
                          "characters (no tabs)";
            return -1;
        }
    }

    message->type = PROTOCOL_MSG_ADD;
    memcpy(message->text, text, length);
    message->text[length] = '\0'; /* text holds 256 + 1 bytes. */
    message->text_length = length;
    return 0;
}

/*
 * See client_internal.h for the full contract. Splits the line at its
 * first space into a command word and an argument, then dispatches on the
 * word.
 */
int client_parse_command(const char *line,
                         size_t length,
                         protocol_message_t *message,
                         const char **diagnostic)
{
    const char *space;
    const char *args = NULL;
    size_t word_length;
    size_t args_length = 0;
    bool has_args;

    memset(message, 0, sizeof *message);
    *diagnostic = NULL;

    /* Ignore one '\r' left by Windows-style "\r\n" line endings. */
    if (length > 0 && line[length - 1] == '\r') {
        length--;
    }
    if (memchr(line, '\0', length) != NULL) {
        *diagnostic = "input line contains a NUL byte";
        return -1;
    }
    if (is_blank(line, length)) {
        return 1;
    }

    /* "WORD" or "WORD argument", split at the first space. */
    space = memchr(line, ' ', length);
    if (space != NULL) {
        word_length = (size_t) (space - line);
        args = space + 1;
        args_length = length - word_length - 1;
        has_args = true;
    } else {
        word_length = length;
        has_args = false;
    }

    if (word_equals(line, word_length, "ADD")) {
        return parse_add(args, args_length, message, diagnostic);
    }

    if (word_equals(line, word_length, "LIST")) {
        if (has_args) {
            *diagnostic = "usage: LIST (no arguments)";
            return -1;
        }
        message->type = PROTOCOL_MSG_LIST;
        return 0;
    }

    if (word_equals(line, word_length, "QUIT")) {
        if (has_args) {
            *diagnostic = "usage: QUIT (no arguments)";
            return -1;
        }
        message->type = PROTOCOL_MSG_QUIT;
        return 0;
    }

    if (word_equals(line, word_length, "CLAIM")
            || word_equals(line, word_length, "DONE")) {
        bool is_claim = word_equals(line, word_length, "CLAIM");

        if (!has_args
                || parse_task_id(args, args_length,
                                 &message->task_id) == -1) {
            *diagnostic = is_claim
                ? "usage: CLAIM <task_id> (task_id is 1 to 4294967295)"
                : "usage: DONE <task_id> (task_id is 1 to 4294967295)";
            return -1;
        }
        message->type = is_claim ? PROTOCOL_MSG_CLAIM : PROTOCOL_MSG_DONE;
        return 0;
    }

    if (word_equals(line, word_length, "WATCH")) {
        if (has_args && word_equals(args, args_length, "ON")) {
            message->enabled = true;
        } else if (has_args && word_equals(args, args_length, "OFF")) {
            message->enabled = false;
        } else {
            *diagnostic = "usage: WATCH ON | WATCH OFF";
            return -1;
        }
        message->type = PROTOCOL_MSG_WATCH;
        return 0;
    }

    *diagnostic = "unknown command (expected ADD, LIST, CLAIM, DONE, "
                  "WATCH ON, WATCH OFF or QUIT)";
    return -1;
}
