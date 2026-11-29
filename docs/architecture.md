# Architecture and Integration

## Component boundaries

| Owner | Files and interface | Responsibilities |
| --- | --- | --- |
| Cindy | Server sources under `src/server/` and server checks under `tests/server/`. Entry point `server_run()` from `include/server.h`. | Listen and accept, multiplex clients with `poll()` or `select()`, manage sessions and task state, handle requests, queue replies and events, and clean up descriptors. |
| Jennifer | Client sources under `src/client/` and client checks under `tests/client/`. Entry point `client_run()` from `include/client.h`. | Connect over IPv4 TCP, perform the handshake, translate terminal commands into requests, handle responses and asynchronous events, and report errors and cleanup clearly. |
| Bill | Shared codec and executable entry points under `src/integration/`, root Makefile, run instructions, sample inputs, and integration checks. | Implement the shared codec from `include/protocol.h`, validate executable startup arguments, build both programs, review and merge the module PRs, and verify the complete project. |

Both modules use the shared message model and codec. Their private headers and source files stay on their respective sides of the connection. The codec transforms bytes and message values. The modules handle socket reads and writes. Bill should land the codec on `Bill` early and let both contributors sync that commit before linking against it. Until then each contributor can compile their own source as objects and design checks using a controlled peer. The public headers are declarations at the design stage.

## Runtime design

- The server is one multiplexing process with a listening socket, a task table, and independent receive buffers, send queues, and session state for each client. Watchers receive events while other clients are active. Give each ready client bounded work per iteration so a slow or busy client cannot starve other sessions. If `stop_requested` is non-NULL, use a finite readiness wait (or an equivalent wakeup mechanism) so the event loop checks the flag promptly; recheck it after interrupted waits. When it becomes nonzero, stop accepting, close all client and listening sockets, and return 0.
- A receive buffer can hold a maximum-sized frame of 4,100 bytes. Track partial reads and writes across readiness callbacks. Keep each server send queue bounded, with capacity for at least 64 KiB so a complete maximum-sized LIST snapshot fits on an empty queue. Close a slow connection if its queue exceeds the bound and release that session's claims.
- The client handles incoming frames while waiting for interactive input, including when no request is outstanding. Use `poll()` to monitor the TCP socket and the input stream's file descriptor together. Read input without blocking into a module-owned line buffer, process every complete buffered command before waiting again, and never block on input while socket frames may be pending. Do not mix `read()` and stdio input operations on the same stream. Keep at most one request in flight. Track list count and request ID independently of unsolicited events. Handle EOF and redirected input explicitly.
- Expected final commands are `make`, `./server <port> [bind_ipv4]`, and `./client <host> <port>`. If the optional bind argument is omitted, Bill's server entry point passes `127.0.0.1` to `server_run()`. If `server_config_t.bind_ipv4` itself is NULL, the server module binds to `0.0.0.0` (all IPv4 interfaces). An explicit numeric IPv4 bind address permits running clients from another host. The entry points own process options and usage text. Client input uses one command per line: `ADD <description>`, `LIST`, `CLAIM <task_id>`, `DONE <task_id>`, `WATCH ON`, `WATCH OFF`, and `QUIT`. The client maps these commands to the tab-separated wire format. An invalid local command prints a diagnostic without sending a request or consuming an ID. Display each task with ID, status, owner and description, and distinguish watcher events from replies. The modules own descriptors they open, and callers retain ownership of the client's streams.

## Integration order

1. Both contributors pull the latest version of their own branch. Cindy implements against `server.h` and Jennifer against `client.h`. Bill publishes the codec on `Bill` before either module needs to link it. Changes to the wire contract or signatures are made once on `Bill` and synced to both development branches.
2. Open separate PRs with `Cindy` or `Jennifer` as the head and `Bill` as the base. Each PR should state what changed, how to reproduce the checks, which failures were exercised, and the relevant source locations. Bill reviews the files and brings both PRs into `Bill`.
3. On teach.cs, clone the exact `Bill` candidate and run `make clean` and `make`. Require a clean build without warnings, using installed libraries and separate compilation. Then run the integration checks and sample input from the documented commands.
4. Open the `Bill` → `main` PR after the executable passes the checks below. Verify from a fresh clone of the resulting `main`. Prepare report and demo artifacts from this verified revision, then verify the final course group repository's `main` contains the complete submission.

## Executable acceptance checks

| Official criterion | Evidence to capture during implementation and integration |
| --- | --- |
| Communication Protocol (25%) | Run repeated structured exchanges for all operations. Check exact framing, split and coalesced frames, request IDs, empty and populated LIST responses, task ownership, and watcher events. Record code locations for each message's encoding, meaning and error behavior for the report. |
| Concurrency Model (25%) | Keep at least three separate client processes connected at the same time. While one watches, use the other two to change and query tasks. Show that a slow reader cannot block the others, and that disconnecting a claimant reopens its unfinished work. Record the socket setup, multiplexing and cleanup locations. |
| Code Quality (5%) | Confirm readable modules, consistent comments and external-source attribution, a warning-free teach.cs build, a root Makefile using separate compilation, and reproducible commands with sample inputs. |
| Error Handling (10%) | Show detection and response for at least two distinct failures. Include early EOF or disconnect and malformed data, plus partial I/O and connection refusal in integration coverage. Check that the unaffected sessions continue. Capture source locations and actual outcomes. |

The handout also grades the demo (15%), code references in the report (5%), and report and project quality (15%). The protocol, concurrency, and error-handling criteria include written explanations, so preserve evidence for the PDF even during the code phase. Record actual team contributions and cite code drawn from external sources, including AI, in source comments.
