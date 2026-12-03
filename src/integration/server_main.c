/*
 * Server executable entry point.
 * Attribution: CLI/signal glue drafted with OpenAI ChatGPT (Codex,
 * 2026-12-02) to call the team API in include/server.h; review before use.
 */
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile sig_atomic_t stop_requested;

static void request_shutdown(int signal_number)
{
    (void) signal_number;
    stop_requested = 1;
}

static int parse_port(const char *text, uint16_t *port)
{
    char *end;
    unsigned long value;

    if (text == NULL || *text == '\0' || *text == '-') return -1;
    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || value == 0 || value > 65535UL) return -1;
    *port = (uint16_t) value;
    return 0;
}

int main(int argc, char **argv)
{
    server_config_t config;
    struct sigaction action;
    struct in_addr bind_address;
    int result;

    if (argc < 2 || argc > 3 || parse_port(argc >= 2 ? argv[1] : NULL,
                                            &config.port) == -1) {
        fprintf(stderr, "Usage: %s <port> [bind_ipv4]\n", argv[0]);
        return 2;
    }
    config.bind_ipv4 = argc == 3 ? argv[2] : "127.0.0.1";
    if (inet_pton(AF_INET, config.bind_ipv4, &bind_address) != 1) {
        fprintf(stderr, "server: bind address must be a numeric IPv4 address\n");
        return 2;
    }

    memset(&action, 0, sizeof action);
    action.sa_handler = request_shutdown;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1) {
        perror("server: sigaction");
        return 1;
    }
    config.stop_requested = &stop_requested;

    result = server_run(&config);
    if (result == -1) {
        fprintf(stderr, "server: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
