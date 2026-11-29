# CSC 209 Final Project

The project design is a shared task board. A C server holds the board in memory, and multiple C client processes interact with it over TCP.

- [Protocol v1](docs/protocol.md) defines wire bytes, message types, request and response rules, and task state.
- [Architecture and integration](docs/architecture.md) defines component boundaries, the planned build, integration order, and the rubric checks for the executable.
- [Cindy's server brief](docs/CINDY_SERVER_MODULE.md) describes the server module and its acceptance criteria.
- [Jennifer's client brief](docs/JENNIFER_CLIENT_MODULE.md) describes the client module and its acceptance criteria.
- [Shared headers](include/) declare the public client, server, and codec interfaces.

The four branches share this design baseline. Cindy and Jennifer work in their own branches and open pull requests targeting `Bill`. Bill owns the shared codec and entry points, reviews both modules, and verifies the assembled project on teach.cs. The verified implementation then goes from `Bill` to `main`.

The current repository snapshot is the design baseline. The build commands in the architecture document describe the expected interface once the modules and build files are implemented.
