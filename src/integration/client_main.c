/*
 * Client executable entry point.
 * Attribution: CLI glue drafted with OpenAI ChatGPT (Codex, 2026-12-02)
 * to call the team API in include/client.h; review before use.
 */
#include "client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    client_config_t config;
    int result;

    if (argc != 3 || parse_port(argc == 3 ? argv[2] : NULL,
                                &config.port) == -1) {
        fprintf(stderr, "Usage: %s <host> <port>\n", argv[0]);
        return 2;
    }
    config.host = argv[1];
    config.input = stdin;
    config.output = stdout;

    result = client_run(&config);
    if (result == -1) {
        if (errno == 0) errno = EIO;
        fprintf(stderr, "client: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
