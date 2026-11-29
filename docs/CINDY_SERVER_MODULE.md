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