/*
 * client_driver.c - Test-only entry point for the client module.
 *
 * Usage: client_driver HOST PORT
 *
 * Runs client_run() with stdin/stdout, like the real client executable
 * (whose main() Bill owns), then prints one final line with the return
 * value and the symbolic errno name, so the test runner can compare the
 * whole session against an expected transcript on any platform.
 * Exit status is 0 if client_run() returned 0, otherwise 1.
 *
 * Attribution: AI-assisted initial draft generated with Anthropic Claude
 * (Claude Code, Opus 5.5) on 2026-12-02; to be reviewed, tested and
 * modified by Jennifer.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#include "client.h"

/*
 * Symbolic name for the errno values client_run() documents. Names are
 * used instead of strerror() text, which differs between systems.
 */
static const char *errno_name(int errnum)
{
    switch (errnum) {
    case EPROTO:
        return "EPROTO";
    case ECONNRESET:
        return "ECONNRESET";
    case ECONNREFUSED:
        return "ECONNREFUSED";
    case EHOSTUNREACH:
        return "EHOSTUNREACH";
    case EPIPE:
        return "EPIPE";
    case EINVAL:
        return "EINVAL";
    case EOVERFLOW:
        return "EOVERFLOW";
    default:
        return "other";
    }
}

int main(int argc, char **argv)
{
    client_config_t config;
    char *end;
    long port;
    int result;
    int saved_errno;

    if (argc != 3) {
        fprintf(stderr, "usage: %s HOST PORT\n", argv[0]);
        return 2;
    }
    port = strtol(argv[2], &end, 10);
    if (*argv[2] == '\0' || *end != '\0' || port < 1 || port > 65535) {
        fprintf(stderr, "%s: invalid port '%s'\n", argv[0], argv[2]);
        return 2;
    }

    config.host = argv[1];
    config.port = (uint16_t) port;
    config.input = NULL;  /* stdin */
    config.output = NULL; /* stdout */

    result = client_run(&config);
    saved_errno = errno;

    if (result == 0) {
        printf("== client_run returned 0\n");
    } else {
        printf("== client_run returned %d (errno %s)\n", result,
               errno_name(saved_errno));
    }
    return result == 0 ? 0 : 1;
}
