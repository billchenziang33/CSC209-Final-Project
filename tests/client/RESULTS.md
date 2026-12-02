# Client Module Checks — Results

`check_client.py` exercises the client over real TCP connections against
scripted fake servers. It does not need Cindy's server. This covers the
verification items in `docs/JENNIFER_CLIENT_MODULE.md`.

## How to run

```bash
make -C tests/client check     # build build/client_driver, then run the checks
# or, against any client binary that takes <host> <port>:
python3 tests/client/check_client.py ./client
```

## How it works

For each check, the script starts a fake server thread on 127.0.0.1 that
follows a short script: expect an exact payload, send a frame, send a frame
one byte at a time, send several frames in one write, send raw bytes, or
close. It then runs the client with a given stdin and checks three things:
- **Wire bytes:** the client sent exactly the scripted payloads, in order.
- **Output:** the key lines appear in order.
- **Exit status,** plus the errno name printed by the test driver.

| File | Role |
|---|---|
| `check_client.py` | All checks and the fake server |
| `client_driver.c` | **Temporary** `main()` that calls `client_run()` and prints the result and errno. Remove it when Bill's `./client` exists |
| `stub_codec.c` | **Temporary** stand-in for Bill's codec. Remove it when the real codec lands |
| `Makefile` | Builds `build/client_driver` with separate compilation |

## Results

**Run:** 2026-12-02, macOS (Darwin 24.6.0), Apple clang 17.0.0,
`-std=gnu99 -Wall -Wextra -pedantic`. The build was warning-free.
**Codec:** `stub_codec.c`.
**Outcome:** 24 / 24 passed.

### Normal operation

| Check | Expected | Actual |
|---|---|---|
| Handshake and QUIT | First frame `HELLO\t1`; WELCOME session shown; `QUIT\t1` waits for `OK\t1\tQUIT`; exit 0 | Pass |
| Sequential requests; coalesced and split frames | WATCH ON, ADD, CLAIM, DONE, WATCH OFF and QUIT sent with IDs 1–6. OK+EVENT sent in one write and an OK sent one byte at a time are both handled; each `[event]` follows its `[ok]` | Pass |
| Empty LIST, then LIST with an EVENT between TASK records | `[list] no tasks`; then 2 rows with the `[event]` between them; the row count is still enforced | Pass |
| Events while idle | Two `[event]` lines printed before any input arrives (input delayed 1 s) | Pass |
| ERROR replies with matching IDs | TASK_NOT_FOUND, NOT_OWNER and CAPACITY_REACHED shown; LIST and QUIT still work | Pass |
| Redirected input (CRLF, blank line, no final newline, no QUIT) | Last line runs, then `end of input; sending QUIT`; exit 0 | Pass |
| Lines after QUIT | Only `QUIT\t1` sent | Pass |
| 1500-character line | Reported once; later lines run | Pass |

### Local command parsing

| Check | Expected | Actual |
|---|---|---|
| Boundary values | `CLAIM 007` is sent as `CLAIM\t1\t7`; `CLAIM 4294967295` and a 256-byte ADD description are accepted | Pass |
| 21 invalid lines (unknown or lowercase commands, extra arguments, empty/tab/non-ASCII/NUL/257-byte descriptions, task IDs 0, -1, +1, double space, 2^32, non-numeric, bad WATCH arguments), with blank lines between them | Each prints its specific `[client]` diagnostic; blank lines are ignored; the server receives only `QUIT\t1`, so no request ID was used | Pass |

### Failure handling

| Check | Detection and response expected | Actual |
|---|---|---|
| Connection refused | `cannot connect to 127.0.0.1:<port>: Connection refused`; exit nonzero; errno `ECONNREFUSED` | Pass |
| Unknown host | `cannot resolve host no-such-host.invalid: ...`; exit nonzero | Pass |
| Server closes in the middle of a frame (7 of 18 bytes) | `server closed the connection in the middle of a message; pending LIST request failed`; errno `ECONNRESET` | Pass |
| Server closes while a request is outstanding | `server closed the connection; pending LIST request failed`; errno `ECONNRESET` | Pass |
| `ERROR\t0\tSERVER_FULL` instead of WELCOME | `[error] (fatal) SERVER_FULL: Server is full`; errno `EPROTO` | Pass |
| Frame length 5000; frame length 0; undecodable payload | Protocol error, session ends; errno `EPROTO` | Pass (3 checks) |
| Wrong request ID; LIST_END before the announced count; OK for a different operation; OK for a different task; a reply when nothing is outstanding; EVENT before WELCOME | A specific `protocol error: ...` line, session ends; errno `EPROTO` | Pass (6 checks) |

### Do the checks themselves work?

A copy of the script was edited to expect `ADD\t3` where the client
correctly sends `ADD\t2`. That check failed with
`server: expected 'ADD\t3\tbuy milk', got 'ADD\t2\tbuy milk'`, so a wrong
wire byte is detected and reported.

## Pending

- **Real codec:** results so far use `stub_codec.c`. When Bill's codec
  lands, run `make -C tests/client clean check CODEC_SRC=<path>` (the path
  is relative to `tests/client/`), update this file, and delete
  `stub_codec.c`.
- **Real `./client`:** when Bill's executable exists, run
  `python3 tests/client/check_client.py ./client`. The errno checks are
  skipped automatically, because only the driver prints errno. Then delete
  `client_driver.c`.
- **teach.cs:** not yet run there.
- **Interactive terminal:** typing live and pressing Ctrl-D (expect
  `end of input; sending QUIT`) still needs a manual check.
- **Not covered:** request-ID exhaustion, which would take 2^32 requests.
