# CSC 209 Socket Final Project

This C project implements a concurrent, in-memory task board over IPv4 TCP. The server uses one `poll()` event loop for multiple clients. Each client exchanges length-prefixed, tab-separated protocol messages with the server.

## Build

On teach.cs, from a fresh clone of the final submission branch:

```sh
make clean
make
make check
```

The Makefile compiles each C source file separately and links the client and server with the shared codec. It uses only the C/POSIX system interfaces available on teach.cs.

## Run

In terminal 1, start the server on the loopback interface:

```sh
./server 5000
```

In terminals 2, 3, and 4, start three independent clients:

```sh
./client 127.0.0.1 5000
```

Each client accepts one command per line:

```text
WATCH ON
ADD Prepare the project demo
LIST
CLAIM 1
DONE 1
WATCH OFF
QUIT
```

Keep all three client processes connected while one watches and another adds or updates tasks to demonstrate concurrent sessions and watcher events. Use Ctrl-C in the server terminal for orderly shutdown. See [protocol v1](docs/protocol.md), [architecture and rubric evidence](docs/architecture.md), and [the Bill integration plan](docs/BILL_INTEGRATION_PLAN.md) for implementation details and acceptance checks.

To replay the included samples, start a fresh server and run these commands
in a separate terminal. The worker sample uses task ID 1, so run it before
adding any tasks by hand. The watcher sample lists the resulting board and exits.

```sh
./client 127.0.0.1 5000 < samples/client_worker.txt
./client 127.0.0.1 5000 < samples/client_watcher.txt
```

## Test

`make check` runs the shared codec round-trip and malformed-input checks, client checks against the real executable and codec, server checks over real TCP connections, and a three-process client integration check. The server test covers three simultaneous sessions, request/response behavior, watcher updates, disconnect cleanup, protocol errors, stream fragmentation/coalescing, task capacity, slow clients, and orderly shutdown. The report and demo video are separate course deliverables and must be prepared by the team from its final verified revision.
