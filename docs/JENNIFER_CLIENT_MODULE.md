# Jennifer — Client Module Work Brief

Work on the `Jennifer` branch. Your module runs the interactive TCP client for the in-memory task board. Bill reviews and merges your pull request into `Bill`.

## Start here

1. Pull the latest `Jennifer`. Read [Protocol v1](protocol.md), [Architecture and Integration](architecture.md), and [client.h](../include/client.h). The branch already contains the starter contract.
2. Implement `int client_run(const client_config_t *config)` in `src/client/`. The config gives an IPv4 host and port and optional input/output streams. NULL streams select stdin/stdout. The caller retains ownership of the streams. Return 0 after normal completion or -1 with `errno` set on an unrecoverable failure. Your module owns the socket it opens.
3. Use [protocol.h](../include/protocol.h) for the message data structure and codec signatures. Bill provides the codec and executable argument handling. Compile your module objects while the codec is pending, then sync Bill's codec commit for run checks. The input stream must be descriptor-backed (the default stdin and ordinary files/pipes are); use `poll()` on `fileno(input)` and the TCP socket, read input without blocking into your own line buffer, and process buffered complete lines before waiting again. Do not mix `read()` and stdio input calls on that stream.

## Implementation

- Resolve and connect to the supplied IPv4 host and port. Send `HELLO` version 1 and wait for `WELCOME` before issuing commands. Surface connection and handshake errors and release the socket.
- Read the CLI commands listed in the architecture document. Implement `ADD`, `LIST`, `CLAIM`, `DONE`, `WATCH ON`, `WATCH OFF`, and `QUIT`. Report invalid local input and keep the interaction running. Convert valid commands into typed messages with monotonically increasing request IDs. Keep one outstanding request. Continue processing socket input while waiting for user input, including unsolicited `EVENT` frames when no request is outstanding.
- TCP frames use a four-byte big-endian payload length, then 1–4,096 ASCII bytes. Fields are separated by literal tabs. Use the shared codec and handle partial and coalesced reads, incomplete writes and oversized or malformed responses.
- Present `OK` and matching `ERROR` responses, and enforce LIST count, request ID and `LIST_END` rules. Handle unsolicited `EVENT` frames both during a request and while waiting for input. Clearly distinguish those events in terminal output.
- Handle terminal protocol errors, unexpected disconnect during a response and normal shutdown. QUIT waits for its matching acknowledgment. On input EOF, finish a pending request before exiting or report that it failed. Verify interactive use and redirected sample input.

## Verification and handoff

- Use a controlled loopback peer under `tests/client/` to validate requests and return scripted replies. It can run independently of Cindy's source. Check version negotiation, sequential requests, LIST streams, interleaved and idle watcher events, invalid local commands, QUIT and redirected input. Exercise at least two concrete failures, such as connection refusal and server EOF during a frame. Record expected and actual results.
- Commit your client sources, private headers and checks. Bill maintains shared headers, codec, CLI entry points, and the root Makefile. Raise any needed shared change with Bill.
- Open a PR with head `Jennifer` and base `Bill`. Include compile and run commands, checks and results, known limitations, and source locations for connect, frame I/O, response dispatch, error handling and cleanup. Supply a short factual description of your contributions for the report.
- In source comments, cite code drawn from external sources, including AI. Be ready to explain the implementation.
