#ifndef CSC209_CLIENT_H
#define CSC209_CLIENT_H

/*
 * AI-assisted initial module API draft (OpenAI ChatGPT, 2026-11-29), based on
 * the CSC209 Fall 2026 Sockets Project handout and team agreement.
 * The team must review and understand this interface before submission.
 */

#include <stdint.h>
#include <stdio.h>

typedef struct {
    const char *host; /* Host name or IPv4 address resolved with AF_INET. */
    uint16_t port;    /* Must be in the range 1 through 65535. */
    FILE *input;      /* NULL selects stdin; input must be descriptor-backed for poll() (stdin/files/pipes). */
    FILE *output;     /* NULL selects stdout; useful for repeatable module tests. */
} client_config_t;

/*
 * Connect, complete version-1 handshake, process interactive task-board
 * commands, and close on QUIT or input EOF. Return 0 for normal exit or -1
 * with errno set for connection, protocol or unrecoverable I/O failure.
 * The caller retains ownership of input and output streams.
 */
int client_run(const client_config_t *config);

#endif
