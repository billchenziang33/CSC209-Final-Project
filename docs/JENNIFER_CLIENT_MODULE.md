# Jennifer — Client Module Work Brief

## Purpose

Implement the client-side module for the CSC209 Fall 2026 Socket Project. This brief is a work assignment for the `Jennifer` branch; the official course handout is the authority for grading requirements.

The client must connect to the team's server over TCP, exchange structured messages using the shared protocol, and make the application's agreed features usable from the command line. The final application must be written in C and build and run on `teach.cs` without downloaded libraries.

## Source of truth and coordination

Before implementing commands or message encoding, obtain the application behavior and protocol contract from the project integrator on `Bill`. Follow the agreed `docs/protocol.md` and shared protocol header once they are published.

After the integrator publishes the contract, fetch and merge `origin/Bill` into your Jennifer branch before coding so `docs/protocol.md` and the shared headers are present locally. Keep committing to Jennifer after that merge.

- Do not invent message names, byte layouts, limits, or application features.
- Do not assume the example Task Board's commands are required. That project is only a reference example.
- If the protocol document and a header disagree, stop and ask the integrator to resolve the mismatch before coding against either version.
- Keep this module independent of Cindy's source files. The client communicates with the server through TCP and the agreed protocol; it must not include or call code from `src/server/`.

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

- `src/client/` — client implementation and its private headers.
- `tests/client/` — client-focused tests or test fixtures.

Do not edit:

- `src/server/`
- `src/integration/`
- Shared protocol headers or `docs/protocol.md`
- The root Makefile, README, report, or submission files

If the current branch does not yet contain these directories, create the needed directories and files under the paths above. Keep the public client API small and document it in a header so the integrator can invoke it without depending on private implementation details.

## Work sequence

1. **Confirm the user-visible behavior.** Ask the integrator for the list of supported operations, expected inputs, and how results and server errors should be presented. Do not add unapproved application features.
2. **Use the shared client API.** Implement the public interface in `include/client.h`. Do not create a competing client header or silently change the shared signature. If the implementation requires an API change, send the integrator a concrete proposal before changing the interface.
3. **Validate startup input.** Parse and validate the agreed host/address, port, and any application arguments. Print a concise usage message for invalid command lines and avoid using uninitialized or out-of-range values.
4. **Implement TCP connection and message exchange.** Use `socket()` and `connect()` correctly. Follow the shared message framing and encoding. TCP is a byte stream, so handle partial sends and receives and do not assume one call corresponds to one complete message.
5. **Support the agreed interaction flow.** Implement the commands and response display defined by the product/protocol contract. Support repeated exchanges for as long as the design requires; the handout considers a one-request/one-reply client that immediately exits too simple for an A-level project.
6. **Handle server responses and failures.** Display structured success and error responses clearly. Handle connection refusal, server disconnect/EOF, malformed or oversized responses, and send/receive errors without hanging or using invalid data.
7. **Keep the client testable without Cindy's code.** Write client-focused tests using a small mock TCP server or another agreed fixture. Verify input validation, message encoding, response parsing, repeated exchanges, and at least two failure cases. Do not import or copy the server implementation into these tests.
8. **Document the implementation for integration.** Provide exact module test/build commands and the file/line locations for argument parsing, `connect()`, message send/receive loops, response handling, and cleanup.

## Acceptance checklist

The client module is ready for integration when:

- It is written in C and uses only libraries available on `teach.cs`.
- Its public API and protocol assumptions are documented and agreed with the integrator.
- It connects to the specified server using TCP and follows the shared framing exactly.
- It supports the agreed application operations and repeated interactions.
- Partial I/O, server EOF/disconnect, malformed input, and ordinary connection errors are handled safely.
- At least two meaningful failure cases have repeatable tests and documented detection/response behavior.
- The module compiles cleanly with the project's separate-compilation build once the integrator wires it into the root Makefile.
- The handoff lists files changed, test commands/results, remaining limitations, and relevant code locations.

## Branch and handoff

Commit this work to the `Jennifer` branch only. Open a pull request with base branch `Bill`; do not merge directly into `main`. Keep commits focused. In the pull request description, state the server/protocol version used and summarize the client API so the integrator can review compatibility.

The final report and demo are team deliverables. Give the integrator accurate notes for the Contributions section and file/line references for the client connection, message handling, and error paths.

## Academic integrity

The course handout requires code from external sources, including generative AI, to be cited in code comments with a link or brief note about its origin. Ensure the team can explain every part of the client implementation.