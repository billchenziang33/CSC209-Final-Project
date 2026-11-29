# Cindy — Server Module Work Brief

Work on the `Cindy` branch. Your module runs the TCP server for the in-memory task board. Bill reviews and merges your pull request into `Bill`.

## Start here

1. Pull the latest `Cindy`. Read [Protocol v1](protocol.md), [Architecture and Integration](architecture.md), and [server.h](../include/server.h). The branch already contains the starter contract.
2. If `bind_ipv4` is NULL, `server_run()` binds to `0.0.0.0`; Bill's command-line entry point passes `127.0.0.1` when its optional bind argument is omitted. If a `stop_requested` flag is provided, ensure blocking readiness waits wake or time out so you can check it; on stop, close the listening socket and all client sockets and return 0.
3. Implement `int server_run(const server_config_t *config)` in `src/server/`. The public config provides a numeric IPv4 bind address, port, and optional stop flag. Return 0 after orderly shutdown or -1 with `errno` set on fatal failure. Your module owns the listening and accepted sockets.
4. Use [protocol.h](../include/protocol.h) for the message data structure and codec signatures. Bill provides the codec and executable entry point. Compile your module objects while the codec is pending, then sync Bill's codec commit for run checks.

## Implementation

- Set up the listening socket and multiplex traffic using `poll()` or `select()`. Maintain separate receive buffers, output queues, session IDs, handshake state, last request IDs and watch subscriptions. Clean up client and listening descriptors at the appropriate exit points.
- TCP frames use a four-byte big-endian payload length, then 1–4,096 ASCII bytes. Fields are separated by literal tabs. Parse complete frames with the shared codec and retain partial input between reads. Track write offsets and apply the per-client queue limit in the architecture document. Handle split and coalesced frames without blocking other sessions.
- Receive `HELLO`, then send `WELCOME`. Handle `ADD`, `LIST`, `CLAIM`, `DONE`, `WATCH`, and `QUIT` with the exact request IDs and response types in the specification. LIST sends `LIST_BEGIN`, zero or more `TASK` records, then `LIST_END`. Queue `OK`, `ERROR`, and unsolicited `EVENT` frames as defined there.
- Keep up to 128 tasks and 32 active clients. Enforce the OPEN, CLAIMED and DONE transitions and ownership rules. A disconnected claimant's unfinished tasks reopen, and active watchers get a reopening event.
- Check socket call results and handle partial writes, EOF, reset, bad lengths, invalid requests and slow readers. Isolate client failures, and return from `server_run()` when the optional stop flag is seen.

## Verification and handoff

- Use controlled TCP peers under `tests/server/`. They can run independently of Jennifer's source. Verify three peers remain connected together, task ownership, LIST boundaries, watcher events and claim reopening. Exercise split frames and a slow reader, plus at least two concrete failure paths such as malformed input and mid-frame EOF. Record expected and actual results.
- Commit your server sources, private headers and checks. Bill maintains shared headers, codec, CLI entry points, and the root Makefile. Raise any needed shared change with Bill.
- Open a PR with head `Cindy` and base `Bill`. Include compile and run commands, checks and results, known limitations, and source locations for socket setup, multiplexing, request dispatch, error handling and cleanup. Supply a short factual description of your contributions for the report.
- In source comments, cite code drawn from external sources, including AI. Be ready to explain the implementation.
