#ifndef CSC209_SERVER_H
#define CSC209_SERVER_H

/*
 * AI-assisted initial module API draft (OpenAI ChatGPT, 2026-11-29), based on
 * the CSC209 Fall 2026 Sockets Project handout and team agreement.
 * The team must review and understand this interface before submission.
 */

#include <signal.h>
#include <stdint.h>

typedef struct {
    const char *bind_ipv4; /* Numeric IPv4 address; NULL means 0.0.0.0. The CLI passes 127.0.0.1 when omitted. */
    uint16_t port;         /* Must be in the range 1 through 65535. */
    const volatile sig_atomic_t *stop_requested; /* NULL disables flag checks. */
} server_config_t;

/*
 * Run until stop_requested becomes nonzero or a fatal error occurs.
 * Return 0 after orderly shutdown; return -1 and set errno on failure.
 * The server module owns its listening and accepted socket descriptors.
 */
int server_run(const server_config_t *config);

#endif
