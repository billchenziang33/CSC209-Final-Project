# Bill Branch Integration Plan

This plan covers the source-code and test work on the `Bill` branch. It does not create the report PDF or demo video; the team must prepare those from the final verified revision because the report needs the actual video URL and factual contribution statements.

## Official submission requirements

The CSC209 socket handout requires a C client/server application using TCP sockets, structured messages, and at least three clients that overlap in time. It must build and run on teach.cs without downloaded libraries. The project must provide source, a Makefile with separate compilation, readable commented code, sample input, and reproducible run instructions. Required course deliverables are the source project, a 2–3 page `report.pdf`, and a demo video of at most five minutes (three minutes targeted), recorded on teach.cs from a fresh clone. The report must use the handout's seven headings, include a working video URL, explain each protocol message and concurrency model, describe at least two handled failures, and cite implementation files and line numbers. Contributions are included for a group and omitted for a solo submission.

The rubric weights are: video 15%; Communication Protocol 25%; Concurrency Model 25%; Code References 5%; Code Quality 5%; Error Handling 10%; Report and Project Quality 15%. This repository implements a shared task board as the selected application; that choice is the team's design, not a handout requirement.

## Ownership and integration boundary

| Owner | Work |
| --- | --- |
| Cindy | Maintain `src/server/` and `tests/server/`; implement `server_run()` per `include/server.h`. |
| Jennifer | Maintain `src/client/` and `tests/client/`; implement `client_run()` per `include/client.h`. |
| Bill | Own `src/integration/protocol.c`, both executable entry points, root `Makefile`, integrated tests and run documentation; review both modules and verify the assembled project. |

## Phases

1. **Freeze and inspect the contract.** Keep `docs/protocol.md` as the wire contract and `include/*.h` as the shared APIs. Confirm each module's assumptions against those files before linking.
2. **Test the codec contract.** Add independent round-trip tests for every message in both directions, exact four-byte network-order framing, maximum description, strict decimal fields, malformed payload rejection, and unknown-command `ENOTSUP` behavior with the request ID retained.
3. **Implement the codec.** Implement frame length validation, encoding for all 14 message types, and decoding for every message type, without transmitting C structs. Preserve ASCII/tab field rules and `errno` behavior described in the protocol.
4. **Add the executable entry points.** `server` validates `<port> [bind_ipv4]`, installs a SIGINT handler that only sets a `sig_atomic_t` flag, calls `server_run()`, and reports errors. `client` validates `<host> <port>`, calls `client_run()`, and returns a useful exit status. Reject malformed and out-of-range ports.
5. **Build the complete project.** Add a root Makefile with separate `.o` compilation, `all`, `check`, and `clean` targets. Link the shared codec with the client/server modules. Remove temporary test-only codec/driver dependencies from the final test path, while retaining clearly isolated module checks if still useful.
6. **Run module and end-to-end checks.** Run client checks against the real codec and executable, server checks against the real executable, and integration checks with three concurrent client processes. Include framing splits/coalescing, request/response types, task ownership and watcher events, malformed frames, mid-frame EOF, disconnect/reopen, capacity, client isolation, and slow-reader behavior.
7. **Verify on teach.cs.** From a fresh clone of this candidate, run `make clean`, `make`, and all checks with the course compiler. Record exact commands, compiler version, counts, and failures. Windows-only results are not a substitute for the target environment.
8. **Rubric evidence review.** Map actual source locations and test observations to the protocol (25%), concurrency (25%), error handling (10%), code quality (5%), and report references (5%) criteria. Keep claims factual; capture exact source line numbers after the final edits.
9. **Commit and publish to `Bill` only.** Inspect the staged diff, commit integration work on `Bill`, push `Bill`, and verify the remote branch head. Leave `main` unchanged. The team can later open/review the `Bill` → `main` change after their own review.
10. **Team-owned final artifacts.** After the verified commit, record actual contributions; record the demo on teach.cs from a fresh clone; complete the 2–3 page report from the template, include line references and the video URL, render/check the PDF, then confirm the group repository's required submission branch contains all required files.

## Rubric evidence checklist

| Criterion | Implementation/evidence needed before claiming coverage |
| --- | --- |
| Communication Protocol (25%) | Every message's direction, wire fields, meaning, request-ID matching, framing, partial I/O behavior and disconnect handling documented and demonstrated. |
| Concurrency Model (25%) | Three independent clients connected concurrently; watcher receives changes from another client; slow reader does not stall other clients; server uses one multiplexing process and cleans up a disconnect. |
| Code References (5%) | Final report points to exact files and line numbers for protocol, concurrency, and error claims. |
| Code Quality (5%) | Warning-free teach.cs build, separate compilation, readable source, attribution comments for external/AI-derived code, sample inputs, and reproducible commands. |
| Error Handling (10%) | At least two distinct handled failures shown; include malformed input and disconnect/EOF, and verify unrelated sessions continue. |
| Report and Project Quality (15%) | Required headings/order, concise design explanation, verified results, honest contribution list, project instructions, and correct PDF. |
| Demo Video (15%) | <=5 minutes, recorded on teach.cs from fresh clone, shows actual commands, overlapping clients and meaningful behavior, and is accessible from the report URL. |

## Current status

- Confirmed: `Bill` contains the Cindy server module, Jennifer client module, shared headers, protocol/architecture docs, and independent client/server checks.
- Confirmed: the cloned baseline lacked the root Makefile, executable entry points, and `src/integration/protocol.c`. Those are now implemented; the module client checks use the real codec and the temporary codec stub has been removed.
- Verified in Ubuntu 24.04 WSL: warning-as-error build; codec checks; real client checks (24/24); server checks (37/37); and three independent client processes overlapping, receiving a watcher event, and observing shared state. The module-level client suite also passes 24/24 with the real codec.
- Still unverified: a fresh build on teach.cs itself and the remote push. A WSL-to-teach SSH attempt could not resolve `teach.cs.toronto.edu` in the current network environment.
- Not part of this code phase: final video, factual contribution statements, and report PDF. Those depend on the team's final code review, recorded demonstration, and actual contribution history.
