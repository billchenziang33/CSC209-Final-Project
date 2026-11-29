# Cindy — Server Module Work Brief

## Purpose

Implement the server-side module for the CSC209 Fall 2026 Socket Project. This brief is a work assignment for the `Cindy` branch; the course handout is the authority for grading requirements.

The server must be part of a C application that uses TCP sockets, exchanges structured messages with clients, and supports at least three clients connected concurrently. The final application must build and run on `teach.cs` without downloaded libraries.

## Source of truth and coordination

Before implementing message handling, obtain the shared application behavior and protocol contract from the project integrator on `Bill`. Use the agreed `docs/protocol.md` and shared protocol header once they are published.

After the integrator publishes the contract, fetch and merge `origin/Bill` into your Cindy branch before coding so `docs/protocol.md` and the shared headers are present locally. Keep committing to Cindy after that merge.

- Do not invent message names, byte layouts, limits, or application features.
- Do not assume the example Task Board's commands are required. That project is only a reference example.
- If the protocol document and a header disagree, stop and ask the integrator to resolve the mismatch before coding against either version.
- Keep the module independent of Jennifer's source files. Integration happens through the agreed wire protocol and public C interfaces, not by including or calling code from `src/client/`.

## Frozen shared contract — version 1

This team has selected an in-memory, multi-client task board. The application supports adding, listing, claiming, and completing tasks, plus optional live notifications. This is the team's selected application; the course handout does not prescribe these features.

### Wire format and common limits

- TCP over IPv4. Each message is a four-byte unsigned payload length in network byte order, followed by the payload. The length excludes the header and must be 1–4096 bytes.
- Payloads are ASCII fields separated by literal TAB bytes. Do not send C structs directly. Descriptions are 1–256 printable ASCII bytes and cannot contain TAB, CR, LF, NUL, or other control bytes.
- Request and task IDs are unsigned decimal values from 1 to 4294967295, with no leading zeroes. Owner ID 0 means unclaimed.
- The server permits at most 32 connected clients and 128 tasks. Protocol constants and message structures are in include/protocol.h.
- TCP reads/writes may be partial or coalesce messages. Preserve per-connection input and output state; use the shared codec functions for complete frame encoding/decoding.

### Message catalog

| Direction | Message payload |
|---|---|
| Client → Server | HELLO<TAB>1 (first frame only) |
| Client → Server | ADD<TAB><request_id><TAB><description> |
| Client → Server | LIST<TAB><request_id> |
| Client → Server | CLAIM<TAB><request_id><TAB><task_id> |
| Client → Server | DONE<TAB><request_id><TAB><task_id> |
| Client → Server | WATCH<TAB><request_id><TAB>ON or OFF |
| Client → Server | QUIT<TAB><request_id> |
| Server → Client | WELCOME<TAB><session_id> |
| Server → Client | OK<TAB><request_id><TAB><operation><TAB><value>; QUIT has no value field |
| Server → Client | ERROR<TAB><request_id><TAB><code><TAB><message> |
| Server → Client | LIST_BEGIN<TAB><request_id><TAB><count>, then count TASK records, then LIST_END<TAB><request_id> |
| Server → Client | TASK<TAB><request_id><TAB><task_id><TAB><status><TAB><owner_id><TAB><description> |
| Server → Client | EVENT<TAB><kind><TAB><task_id><TAB><status><TAB><owner_id><TAB><description> (unsolicited) |

In these rows, <TAB> means one literal tab byte and angle-bracketed names are placeholders. Events may interleave with a LIST response. Event kinds are TASK_ADDED, TASK_CLAIMED, TASK_DONE, and TASK_REOPENED. Statuses are OPEN, CLAIMED, and DONE.

### Shared behavior and error rules

- The first frame must be HELLO version 1. The server responds WELCOME with a positive session ID before accepting other requests.
- Clients use positive, monotonically increasing request IDs per connection and send one request at a time. LIST finishes only at its matching LIST_END.
- ADD creates an OPEN task with a unique increasing ID. CLAIM succeeds only for OPEN tasks. DONE succeeds only for a task claimed by the same session. A disconnect reopens that session's claimed tasks and notifies watchers.
- Valid requests that fail receive an ERROR with the same request ID and keep the connection open. Malformed payloads receive ERROR with ID 0 if safe, then close. Invalid frame lengths, EOF, reset, unrecoverable I/O, or output-queue overflow close only the affected connection.
- Error codes: BAD_VERSION, BAD_REQUEST, UNKNOWN_COMMAND, TASK_NOT_FOUND, TASK_NOT_OPEN, NOT_OWNER, CAPACITY_REACHED, SERVER_FULL, SERVER_ERROR.
- Cindy owns the server's socket lifecycle, concurrency loop, per-client partial-frame buffers, output queues, and task state. Jennifer owns the client connection, terminal input/output, command mapping, and response/event presentation. Both use the same wire contract but must not include or call each other's source files.

### Stable module APIs

The shared headers are maintained on the Bill branch. Do not create local competing definitions.

- Server: include/server.h declares server_config_t with bind_ipv4, port, and stop_requested, plus int server_run(const server_config_t *config). Cindy implements this API.
- Client: include/client.h declares client_config_t with host, port, input, and output, plus int client_run(const client_config_t *config). Jennifer implements this API; NULL input/output means stdin/stdout.
- Protocol codec: include/protocol.h declares protocol_encode_frame(), protocol_decode_payload(), and protocol_frame_payload_length(). Bill owns the shared codec implementation. Use the functions; do not write a second serializer/parser.
- After these files are published on Bill, fetch and merge origin/Bill into your branch before coding so the files exist in your worktree. If a signature or field prevents your module from meeting the contract, propose one change to Bill first and wait for the shared decision.

The complete specification is docs/protocol.md. Keep it as the detailed source of truth if this summary and the protocol document ever differ; ask Bill to reconcile any mismatch before implementing.

## Ownership

Work only on:

- `src/server/` — server implementation and its private headers.
- `tests/server/` — server-focused tests or test fixtures.

Do not edit:

- `src/client/`
- `src/integration/`
- Shared protocol headers or `docs/protocol.md`
- The root Makefile, README, report, or submission files

If the current branch does not yet contain these directories, create the needed directories and files under the paths above. Keep the public server API small and document it in a header so the integrator can connect it without depending on private implementation details.

## Work sequence

1. **Inspect the project skeleton and course requirements.** Confirm the intended program behavior and protocol with the integrator before implementing feature-specific behavior.
2. **Use the shared server API.** Implement the public interface in `include/server.h`. Do not create a competing server header or silently change the shared signature. If the implementation requires an API change, send the integrator a concrete proposal before changing the interface.
3. **Build the TCP server lifecycle.** Correctly create, bind, and listen on the server socket; accept clients; and close descriptors on normal and error paths.
4. **Support genuine concurrency.** At least three clients must be connected at the same time. Use an architecture that meets the handout, such as a `select`/`poll` loop or a forking server. Do not serve clients one at a time. If using `fork`, implement and document child shutdown and collection with `wait` or `waitpid`.
5. **Implement the agreed protocol.** TCP is a byte stream: do not assume one read returns one complete message or one write sends every byte. Follow the agreed framing, validate lengths and fields, handle partial I/O, and bound per-client buffers.
6. **Keep clients isolated.** A slow or malformed client must not indefinitely block service to the other clients. Track per-client state and clean it up on disconnect or failure.
7. **Handle and test failures.** Check important system-call results. Include tests for at least two meaningful failures, such as a client disconnect, malformed input, partial message, refused connection, or write failure. Demonstrate how the server detects and responds to each case.
8. **Document the implementation for integration.** Add concise comments where needed and give the integrator exact build/test commands plus the files and line ranges for socket setup, accepting clients, concurrency, message processing, and cleanup.

## Acceptance checklist

The server module is ready for integration when:

- It is written in C and uses only libraries available on `teach.cs`.
- Its public API and protocol assumptions are documented and agreed with the integrator.
- Three independent client processes can overlap in time when connected to it.
- It handles repeated, structured client/server exchanges according to the shared contract.
- It handles disconnects and at least two tested failure cases without corrupting other clients' sessions.
- Socket descriptors and, if applicable, child processes are cleaned up correctly.
- The module compiles cleanly with the project's separate-compilation build once the integrator wires it into the root Makefile.
- The handoff lists files changed, test commands/results, remaining limitations, and relevant code locations.

## Branch and handoff

Commit this work to the `Cindy` branch only. Open a pull request with base branch `Bill`; do not merge directly into `main`. Keep commits focused. In the pull request description, summarize the server API and protocol version used so the integrator can review compatibility.

The final report and demo are team deliverables. Provide the integrator with accurate notes for the Contributions section and with file/line references that substantiate the server's concurrency and error-handling behavior.

## Academic integrity

The course handout requires code from external sources, including generative AI, to be cited in code comments with a link or brief note about its origin. Ensure the team can explain every part of the server implementation.