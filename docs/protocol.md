# Shared Task Board Protocol

**Status:** Team protocol contract, version 1. The team selects a small concurrent task board so the socket communication has concrete, testable behavior. The CSC209 handout permits any suitable application; it does not require this task board or these commands. Change this contract only by agreement on the Bill branch before dependent code is written.

## 1. Application behavior

The server keeps an in-memory list of tasks. Each task has a unique ID, description, status, and optional owning client session. Clients can add, list, claim, complete, watch for updates, and quit. The server notifies subscribed clients when a task is added, claimed, completed, or reopened after its owner disconnects. State resets when the server exits.

The server must support at least three genuinely overlapping TCP clients. Use one server process with poll() (or select()) and per-client input/output buffers. A slow client must not block service to other clients.

## 2. Transport and framing

- Use TCP over IPv4.
- Each frame is a four-byte unsigned payload length in network byte order, followed by exactly that many payload bytes. The length excludes the header.
- Valid payload length is 1–4096 bytes. Zero or greater than 4096 is a fatal framing error; close that connection.
- TCP is a byte stream. Reads may return a partial header/payload or multiple frames; writes may be partial. Buffer and continue until complete, retry after EINTR, and use readiness notification for would-block sockets.
- Never transmit C structs directly. Serialize the fields below as payload text.
- Payloads use ASCII with tab-separated fields. Description and error text may contain printable ASCII spaces and punctuation but no tab, CR, LF, NUL, or other control byte. Description length is 1–256 bytes. ERROR text length is 1–128 bytes. Printable ASCII means bytes 0x20–0x7e.
- Integers use unsigned decimal, no sign, and no leading zeroes except 0. IDs and request IDs are 1–4294967295. Owner ID 0 means unclaimed.
- A client sends one request at a time and waits for its full response before sending the next request. EVENT frames are unsolicited and may interleave with responses.

## 3. Handshake and request rules

The first client frame is HELLO<TAB>1. The server replies WELCOME<TAB><session_id>. The client waits for WELCOME before sending another request. An unsupported version receives ERROR<TAB>0<TAB>BAD_VERSION<TAB>Unsupported protocol version and the connection closes.

After the handshake, each request has a positive request ID chosen by that client connection. Start at 1 and increase for each request; do not reuse IDs. A syntactically valid request that cannot be completed receives ERROR with the same request ID and leaves the connection open. A malformed payload receives ERROR<TAB>0<TAB>BAD_REQUEST<TAB>Malformed request if safe to send, then closes. Invalid frame lengths and truncated frames are handled by closing the connection.

A request ID must be greater than the last accepted request ID on that connection. Repeated or decreasing IDs are protocol violations. Request IDs and session IDs must never wrap to zero. The handshake version is an unsigned decimal integer; decoding a syntactically valid version does not imply support.

## 4. Client-to-server message types

| Payload format | Meaning and action |
|---|---|
| `HELLO<TAB>1` | First frame only; negotiate version 1 and create a session. |
| `ADD<TAB><request_id><TAB><description>` | Create an OPEN task, allocate next ID, reply OK<TAB><request_id><TAB>ADD<TAB><task_id>, then notify watchers. |
| `LIST<TAB><request_id>` | Return all tasks in increasing task-ID order using LIST_BEGIN, TASK records, and LIST_END. |
| `CLAIM<TAB><request_id><TAB><task_id>` | Claim an OPEN task for this session; reply OK with operation CLAIM and task ID, then notify watchers. |
| `DONE<TAB><request_id><TAB><task_id>` | Complete a task CLAIMED by this session; reply OK with operation DONE and task ID, then notify watchers. |
| `WATCH<TAB><request_id><TAB>ON or OFF` | Subscribe/unsubscribe; reply OK with operation WATCH and ON/OFF. |
| `QUIT<TAB><request_id>` | Reply OK<TAB><request_id><TAB>QUIT, flush output, then close this connection. |

In the formats above, `<TAB>` means one literal tab byte. Angle-bracketed names are placeholders, not literal text.

## 5. Server-to-client message types

| Payload format | Meaning |
|---|---|
| `WELCOME<TAB><session_id>` | Completes handshake; session ID identifies ownership for this connection. |
| `OK<TAB><request_id><TAB><operation><TAB><value>` | Successful ADD/CLAIM/DONE (value is task ID) or WATCH (value is ON/OFF). QUIT has no value field. |
| `ERROR<TAB><request_id><TAB><code><TAB><message>` | Request failure. Display the message. ID 0 is reserved for protocol errors that cannot match a valid request. |
| `LIST_BEGIN<TAB><request_id><TAB><count>` | Starts LIST and states how many TASK records follow (0–128). An empty list has no TASK records. |
| `TASK<TAB><request_id><TAB><task_id><TAB><status><TAB><owner_id><TAB><description>` | One LIST record. Status is OPEN, CLAIMED, or DONE; owner 0 means unclaimed. |
| `LIST_END<TAB><request_id>` | Ends LIST. Exactly count TASK records with that ID must precede it. |
| `EVENT<TAB><kind><TAB><task_id><TAB><status><TAB><owner_id><TAB><description>` | Unsolicited watcher update. Kind is TASK_ADDED, TASK_CLAIMED, TASK_DONE, or TASK_REOPENED. |

LIST represents a snapshot when the server handles the request. Events may interleave with a LIST response. Clients identify them by the first field and keep collecting TASK records until the matching LIST_END.

## 6. State, capacity, and failures

- Task IDs start at 1, increase monotonically, and are never reused. There are at most 128 tasks. A full list returns CAPACITY_REACHED for ADD.
- New tasks are OPEN with owner 0. For CLAIM or DONE, a missing task returns TASK_NOT_FOUND. CLAIM on any other state returns TASK_NOT_OPEN. DONE on an OPEN or DONE task returns BAD_REQUEST. DONE on a CLAIMED task held by another session returns NOT_OWNER.
- DONE keeps the completing session ID in the task record. Only CLAIMED tasks reopen when their owner disconnects. Watchers start unsubscribed. Mutating requests queue the requester’s OK before delivering any matching event to that same session.
- When a client disconnects, its CLAIMED tasks return to OPEN with owner 0. Watchers receive TASK_REOPENED.
- At most 32 clients are active. If full, send a framed ERROR with ID 0 and code SERVER_FULL, then close the new connection.
- An unknown uppercase command token followed by a valid positive request ID after the handshake receives UNKNOWN_COMMAND with that ID and keeps the session open. Other decode or sequencing violations receive BAD_REQUEST with ID 0 when safe, then close. ERROR with ID 0 is terminal. On fatal I/O where sending is unsafe, close without an ERROR. Do not interpret ERROR message text as a machine-readable value.
- Check every important system-call result. Close an affected connection on EOF, reset, unrecoverable I/O error, invalid frame length, or output-queue overflow. A client failure must not terminate the server or corrupt other clients.

## 7. Shared C interfaces

Shared headers in include/ are owned by the integrator on Bill. Cindy and Jennifer use them and must not define competing versions.

- include/protocol.h: message model, limits, message enums, frame encode/decode declarations.
- include/server.h: server_config_t and server_run(); Cindy implements this API under src/server/.
- include/client.h: client_config_t and client_run(); Jennifer implements this API under src/client/.
- The integrator owns executable entry points, argument parsing, shared protocol codec implementation, root Makefile, and end-to-end tests.
- Bill maintains this contract and the public headers. The four branches share the starter version. Future protocol changes start on Bill and are coordinated before syncing to contributor branches.
- The codec is socket-independent. The caller handles partial I/O, EOF, request sequencing, message direction and state. Decode succeeds for syntactically valid HELLO versions even if unsupported. On an unknown uppercase command with a valid positive request ID and printable or tab-separated remaining bytes, decode returns `-1` with `errno = ENOTSUP` and stores the ID in `message->request_id`. Other malformed payloads return `-1` with `errno = EPROTO`. Callers never use other decoded fields on failure.

For a concrete frame, `HELLO<TAB>1` has seven payload bytes and starts with `00 00 00 07`. A frame buffer can hold four header bytes plus up to 4,096 payload bytes.

## 8. Acceptance evidence

The integrated project must demonstrate three independent clients connected at once, multiple request/response types, task-state changes, and live watcher events. Test fragmented and coalesced TCP reads, partial writes, disconnect, malformed input, ownership errors, capacity limits, and a slow reader. The handout requires at least two handled failure cases across the project; test additional cases where practical.

This is a team-selected design, not a rubric-prescribed protocol.
