# CSC 209 Final Project

A team-selected concurrent task board implemented as a multi-process C application using TCP sockets. The task-board choice is our design; the course handout allows other suitable applications.

## Shared contract

- docs/protocol.md is the version-1 source of truth for application behavior, message types, wire encoding, limits, state transitions, and error handling.
- include/protocol.h, include/server.h, and include/client.h are the shared C interfaces.
- Update the specification and headers together on Bill before contributors implement dependent code. Do not invent or duplicate the protocol in module branches.

## Repository structure

- include/ — shared protocol and public module interfaces; maintained on Bill.
- src/client/ — client module owned by Jennifer.
- src/server/ — server module owned by Cindy.
- src/integration/ — entry points, protocol codec, build integration, and end-to-end tests owned by Bill.
- tests/client/ and tests/server/ — module-focused tests.
- docs/ — specification, task briefs, and submission notes.

## Branch workflow

- main — final reviewed branch for MarkUs submission.
- Cindy — server module work.
- Jennifer — client module work.
- Bill — shared contract, integration, debugging, and end-to-end testing.

Each contributor fetches and merges the latest origin/Bill into their branch after the contract is published, then commits only assigned module code and tests. Open pull requests from Cindy or Jennifer into Bill. Bill reviews and integrates both modules; after a clean teach.cs build and full verification, merge the final integration into main. Do not work directly on main.

Task briefs: docs/CINDY_SERVER_MODULE.md on Cindy and docs/JENNIFER_CLIENT_MODULE.md on Jennifer.

## Course acceptance targets

- C program builds and runs on teach.cs without downloaded libraries.
- TCP server genuinely supports at least three overlapping clients.
- Messages carry structured data and the interaction is more substantial than one request/reply followed by disconnect.
- Check important system-call results and handle at least two distinct failures across the project.
- Use separate compilation and a root Makefile; keep the final build warning-free.
- Submit source, Makefile, run instructions, sample inputs, a 2–3 page report.pdf, and a short demo (about 3 minutes, maximum 5). The report needs exact code line references and the demo URL.

See the official Socket handout for the complete requirements and rubric.