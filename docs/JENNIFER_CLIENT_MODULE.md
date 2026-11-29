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