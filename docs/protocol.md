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
- Payloads use ASCII with tab-separated fields. Description and error text may contain printable ASCII spaces and punctuation but no tab, CR, LF, NUL, or other control byte. Description length is 1–256 bytes.
- Integers use unsigned decimal, no sign, and no leading zeroes except 0. IDs and request IDs are 1–4294967295. Owner ID 0 means unclaimed.
- A client sends one request at a time and waits for its full response before sending the next request. EVENT frames are unsolicited and may interleave with responses.

## 3. Handshake and request rules

The first client frame is HELLO<TAB>1. The server replies WELCOME<TAB><session_id>. The client waits for WELCOME before sending another request. An unsupported version receives ERROR<TAB>0<TAB>BAD_VERSION<TAB>Unsupported protocol version and the connection closes.

After the handshake, each request has a positive request ID chosen by that client connection. Start at 1 and increase for each request; do not reuse IDs. A syntactically valid request that cannot be completed receives ERROR with the same request ID and leaves the connection open. A malformed payload receives ERROR<TAB>0<TAB>BAD_REQUEST<TAB>Malformed request if safe to send, then closes. Invalid frame lengths and truncated frames are handled by closing the connection.

## 4. Client-to-server message types

| Payload format | Meaning and action |
|---|---|
| HELLO<TAB>1 | First frame only; negotiate version 1 and create a session. |
| ADD<TAB><request_id><TAB><description> | Create an OPEN task, allocate next ID, reply OK<TAB><request_id><TAB>ADD<TAB><task_id>, then notify watchers. |
| LIST<TAB><request_id> | Return all tasks in increasing task-ID order using LIST_BEGIN, TASK records, and LIST_END. |
| CLAIM<TAB><request_id><TAB><task_id> | Claim an OPEN task for this session; reply OK with operation CLAIM and task ID, then notify watchers. |
| DONE<TAB><request_id><TAB><task_id> | Complete a task CLAIMED by this session; reply OK with operation DONE and task ID, then notify watchers. |
| WATCH<TAB><request_id><TAB>ON or OFF | Subscribe/unsubscribe; reply OK with operation WATCH and ON/OFF. |
| QUIT<TAB><request_id> | Reply OK<TAB><request_id><TAB>QUIT, flush output, then close this connection. |

In the formats above, <TAB> means one literal tab byte. Angle-bracketed names are placeholders, not literal text.

## 5. Server-to-client message types

| Payload format | Meaning |
|---|---|
| WELCOME<TAB><session_id> | Completes handshake; session ID identifies ownership for this connection. |
| OK<TAB><request_id><TAB><operation><TAB><value> | Successful ADD/CLAIM/DONE (value is task ID) or WATCH (value is ON/OFF). QUIT has no value field. |
| ERROR<TAB><request_id><TAB><code><TAB><message> | Request failure. Display the message. ID 0 is reserved for protocol errors that cannot match a valid request. |
| LIST_BEGIN<TAB><request_id><TAB><count> | Starts LIST and states how many TASK records follow. |
| TASK<TAB><request_id><TAB><task_id><TAB><status><TAB><owner_id><TAB><description> | One LIST record. Status is OPEN, CLAIMED, or DONE; owner 0 means unclaimed. |
| LIST_END<TAB><request_id> | Ends LIST. Exactly count TASK records with that ID must precede it. |
| EVENT<TAB><kind><TAB><task_id><TAB><status><TAB><owner_id><TAB><description> | Unsolicited watcher update. Kind is TASK_ADDED, TASK_CLAIMED, TASK_DONE, or TASK_REOPENED. |

Events may interleave with a LIST response. Clients identify them by the first field and keep collecting TASK records until the matching LIST_END.

## 6. State, capacity, and failures

- Task IDs start at 1, increase monotonically, and are never reused. There are at most 128 tasks. A full list returns CAPACITY_REACHED for ADD.
- New tasks are OPEN with owner 0. CLAIM succeeds only for OPEN tasks; otherwise return TASK_NOT_OPEN.
- DONE succeeds only for a task CLAIMED by the requesting session. A different owner receives NOT_OWNER; a missing task receives TASK_NOT_FOUND.
- When a client disconnects, its CLAIMED tasks return to OPEN with owner 0. Watchers receive TASK_REOPENED.
- At most 32 clients are active. If full, send a framed ERROR with ID 0 and code SERVER_FULL, then close the new connection.
- Other error codes: BAD_REQUEST, UNKNOWN_COMMAND, TASK_NOT_FOUND, TASK_NOT_OPEN, NOT_OWNER, CAPACITY_REACHED, SERVER_ERROR. Error messages are short printable ASCII without tabs.
- Check every important system-call result. Close an affected connection on EOF, reset, unrecoverable I/O error, invalid frame length, or output-queue overflow. A client failure must not terminate the server or corrupt other clients.

## 7. Shared C interfaces

Shared headers in include/ are owned by the integrator on Bill. Cindy and Jennifer use them and must not define competing versions.

- include/protocol.h: message model, limits, message enums, frame encode/decode declarations.
- include/server.h: server_config_t and server_run(); Cindy implements this API under src/server/.
- include/client.h: client_config_t and client_run(); Jennifer implements this API under src/client/.
- The integrator owns executable entry points, argument parsing, shared protocol codec implementation, root Makefile, and end-to-end tests.
- Contributors fetch and merge the latest origin/Bill after the contract is published. Propose any API change to Bill first. Update this document and all affected headers together on Bill, then sync Bill into both module branches.

## 8. Acceptance evidence

The integrated project must demonstrate three independent clients connected at once, multiple request/response types, task-state changes, and live watcher events. Test fragmented and coalesced TCP reads, partial writes, disconnect, malformed input, ownership errors, capacity limits, and a slow reader. The handout requires at least two handled failure cases across the project; test additional cases where practical.

This is a team-selected design, not a rubric-prescribed protocol.