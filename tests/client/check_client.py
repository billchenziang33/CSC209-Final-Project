#!/usr/bin/env python3
"""
Client checks over real TCP connections, independent of the server module.

Usage: python3 tests/client/check_client.py [path-to-client-binary]
The binary must accept `<host> <port>`, read commands from stdin and call
client_run(). It defaults to tests/client/build/client_driver
(build it with `make -C tests/client`).

Each check starts a scripted fake server on 127.0.0.1 (a thread in this
script), runs the client with the given stdin, and then checks:
  - the exact payloads the client sent, in order (the server script),
  - key lines of the client's output, in order,
  - the exit status (0 for a normal session, nonzero for a failure), and,
    when the test driver is used, the errno that client_run() returned.

Drafted by Claude (Anthropic, Claude Code, Opus 5.5, 2026-12-02);
to be reviewed and modified by Jennifer.
"""
import os
import socket
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "build", "client_driver")
TIMEOUT = 10  # seconds allowed for any one check
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(("PASS  " if ok else "FAIL  ") + name)
    if not ok:
        print("      " + detail.replace("\n", "\n      "))


# ---------- framing helpers ----------

def frame(text):
    """4-byte big-endian length + payload (protocol.md section 2)."""
    data = text.encode() if isinstance(text, str) else text
    return struct.pack("!I", len(data)) + data


def recv_exact(s, n):
    data = b""
    while len(data) < n:
        chunk = s.recv(n - len(data))
        if not chunk:
            raise EOFError("client closed the connection")
        data += chunk
    return data


def recv_msg(s):
    (n,) = struct.unpack("!I", recv_exact(s, 4))
    if n == 0 or n > 4096:
        raise ScriptMismatch(f"client sent invalid frame length {n}")
    return recv_exact(s, n).decode(errors="replace")


# ---------- scripted fake server ----------

class ScriptMismatch(Exception):
    """The client did something other than what the script expects."""


class FakeServer(threading.Thread):
    """
    Accepts one client and follows a script, a list of steps:
      ("expect", payload)   read one frame; it must equal payload exactly
      ("send", payload)     send one complete frame
      ("split", payload)    send one frame one byte at a time (partial reads)
      ("batch", [p, ...])   send several frames in one sendall (coalesced)
      ("raw", data)         send raw bytes (truncated frame, bad header)
      ("sleep", seconds)
      ("close",)            close the connection
      ("wait_close",)       read until the client disconnects
    self.error holds the first deviation from the script, if any.
    """

    def __init__(self, script):
        super().__init__(daemon=True)
        self.script = script
        self.error = None
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(("127.0.0.1", 0))  # kernel picks a free port
        self.listener.listen(1)
        self.listener.settimeout(TIMEOUT)
        self.port = self.listener.getsockname()[1]

    def run(self):
        try:
            conn, _ = self.listener.accept()
        except OSError as e:
            self.error = f"client never connected ({e})"
            return
        finally:
            self.listener.close()
        conn.settimeout(TIMEOUT)
        try:
            for step in self.script:
                self.do(conn, step)
        except ScriptMismatch as e:
            self.error = str(e)
        except (EOFError, OSError) as e:
            self.error = f"{e} (at step {step!r})"
        finally:
            conn.close()

    def do(self, conn, step):
        kind = step[0]
        if kind == "expect":
            got = recv_msg(conn)
            if got != step[1]:
                raise ScriptMismatch(f"expected {step[1]!r}, got {got!r}")
        elif kind == "send":
            conn.sendall(frame(step[1]))
        elif kind == "split":
            for byte in frame(step[1]):
                conn.sendall(bytes([byte]))
                time.sleep(0.005)  # let each byte arrive in its own read()
        elif kind == "batch":
            conn.sendall(b"".join(frame(p) for p in step[1]))
        elif kind == "raw":
            conn.sendall(step[1])
        elif kind == "sleep":
            time.sleep(step[1])
        elif kind == "close":
            conn.close()
        elif kind == "wait_close":
            try:
                while conn.recv(4096):
                    pass
            except ConnectionResetError:
                pass
        else:
            raise ValueError(f"unknown script step {step!r}")


# Script fragments used by most checks.
def handshake(session=1):
    return [("expect", "HELLO\t1"), ("send", f"WELCOME\t{session}")]


def quit_ok(rid):
    return [("expect", f"QUIT\t{rid}"), ("send", f"OK\t{rid}\tQUIT"), ("close",)]


# ---------- running the client ----------

def run_client(port, stdin, delay=0.0):
    """Run the client against port, feeding stdin after delay seconds.
    Returns (exit status or None on timeout, combined output)."""
    proc = subprocess.Popen([CLIENT, "127.0.0.1", str(port)],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    time.sleep(delay)
    try:
        out, _ = proc.communicate(stdin, timeout=TIMEOUT)
        return proc.returncode, out.decode(errors="replace")
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
        return None, out.decode(errors="replace")


def lines_in_order(output, wanted):
    """Return the first wanted substring not found, in order, among the
    output lines (each on a later line than the previous), or None."""
    lines = output.splitlines()
    i = 0
    for text in wanted:
        while i < len(lines) and text not in lines[i]:
            i += 1
        if i == len(lines):
            return text
        i += 1
    return None


def scenario(name, script, stdin, lines, ok_exit=True, errno=None,
             delay=0.0, port=None):
    """Run one client session against a fake server following script
    (or against port with no server) and record PASS/FAIL."""
    server = None
    if port is None:
        server = FakeServer(script)
        server.start()
        port = server.port
    if isinstance(stdin, str):
        stdin = stdin.encode()

    status, out = run_client(port, stdin, delay)
    if server is not None:
        server.join(TIMEOUT)

    problems = []
    if status is None:
        problems.append("client did not finish (timeout)")
    elif (status == 0) != ok_exit:
        problems.append(f"unexpected exit status {status}")
    if server is not None and server.error:
        problems.append("server: " + server.error)
    missing = lines_in_order(out, lines)
    if missing is not None:
        problems.append(f"missing output line containing {missing!r}")
    # errno is visible only through the test driver's final line.
    if errno and "== client_run returned" in out and f"errno {errno}" not in out:
        problems.append(f"expected errno {errno}")
    check(name, not problems, "; ".join(problems) + "\n--- client output ---\n" + out)


def unused_port():
    """A port with no listener: bind, read the number, close."""
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


# ---------- checks ----------

def normal_operation():
    print("== normal operation")
    scenario("handshake and QUIT",
             handshake(7) + quit_ok(1),
             "QUIT\n",
             ["Connected to the task board as session 7.",
              "[ok] QUIT"])

    scenario("sequential requests; coalesced and split frames",
             handshake(3) + [
                 ("expect", "WATCH\t1\tON"), ("send", "OK\t1\tWATCH\tON"),
                 ("expect", "ADD\t2\tbuy milk"),
                 ("batch", ["OK\t2\tADD\t1",
                            "EVENT\tTASK_ADDED\t1\tOPEN\t0\tbuy milk"]),
                 ("expect", "CLAIM\t3\t1"), ("split", "OK\t3\tCLAIM\t1"),
                 ("send", "EVENT\tTASK_CLAIMED\t1\tCLAIMED\t3\tbuy milk"),
                 ("expect", "DONE\t4\t1"),
                 ("batch", ["OK\t4\tDONE\t1",
                            "EVENT\tTASK_DONE\t1\tDONE\t3\tbuy milk"]),
                 ("expect", "WATCH\t5\tOFF"), ("send", "OK\t5\tWATCH\tOFF"),
             ] + quit_ok(6),
             "WATCH ON\nADD buy milk\nCLAIM 1\nDONE 1\nWATCH OFF\nQUIT\n",
             ["[ok] WATCH ON",
              "[ok] ADD: created task #1", "[event] task #1 added: buy milk",
              "[ok] CLAIM: you now own task #1",
              "[event] task #1 claimed by session 3",
              "[ok] DONE: task #1", "[event] task #1 completed by session 3",
              "[ok] WATCH OFF", "[ok] QUIT"])

    scenario("empty LIST, then LIST with an EVENT between TASK records",
             handshake(4) + [
                 ("expect", "LIST\t1"),
                 ("batch", ["LIST_BEGIN\t1\t0", "LIST_END\t1"]),
                 ("expect", "LIST\t2"),
                 ("send", "LIST_BEGIN\t2\t2"),
                 ("send", "TASK\t2\t1\tCLAIMED\t3\twrite report"),
                 ("send", "EVENT\tTASK_REOPENED\t1\tOPEN\t0\twrite report"),
                 ("send", "TASK\t2\t2\tDONE\t5\tbook room"),
                 ("send", "LIST_END\t2"),
             ] + quit_ok(3),
             "LIST\nLIST\nQUIT\n",
             ["[list] no tasks", "[list] end",
              "[list] 2 task(s)", "#1     CLAIMED  owner 3      write report",
              "[event] task #1 reopened", "#2     DONE     owner 5      book room",
              "[list] end", "[ok] QUIT"])

    scenario("events while idle (input delayed 1 s)",
             handshake(2) + [
                 ("sleep", 0.2),
                 ("send", "EVENT\tTASK_ADDED\t5\tOPEN\t0\tfix printer"),
                 ("send", "EVENT\tTASK_CLAIMED\t5\tCLAIMED\t3\tfix printer"),
                 ("expect", "LIST\t1"),
                 ("batch", ["LIST_BEGIN\t1\t1",
                            "TASK\t1\t5\tCLAIMED\t3\tfix printer",
                            "LIST_END\t1"]),
             ] + quit_ok(2),
             "LIST\nQUIT\n",
             ["[event] task #5 added", "[event] task #5 claimed by session 3",
              "[list] 1 task(s)", "[ok] QUIT"],
             delay=1.0)

    scenario("ERROR replies with matching IDs keep the session open",
             handshake() + [
                 ("expect", "CLAIM\t1\t9"),
                 ("send", "ERROR\t1\tTASK_NOT_FOUND\tNo such task"),
                 ("expect", "DONE\t2\t2"),
                 ("send", "ERROR\t2\tNOT_OWNER\tTask is claimed by another session"),
                 ("expect", "ADD\t3\tone more"),
                 ("send", "ERROR\t3\tCAPACITY_REACHED\tTask list is full"),
                 ("expect", "LIST\t4"),
                 ("batch", ["LIST_BEGIN\t4\t0", "LIST_END\t4"]),
             ] + quit_ok(5),
             "CLAIM 9\nDONE 2\nADD one more\nLIST\nQUIT\n",
             ["[error] TASK_NOT_FOUND: No such task",
              "[error] NOT_OWNER: Task is claimed by another session",
              "[error] CAPACITY_REACHED: Task list is full",
              "[list] no tasks", "[ok] QUIT"])

    scenario("redirected input: CRLF, blank line, no final newline, no QUIT",
             handshake() + [
                 ("expect", "ADD\t1\tfrom file"), ("send", "OK\t1\tADD\t1"),
                 ("expect", "LIST\t2"),
                 ("batch", ["LIST_BEGIN\t2\t1", "TASK\t2\t1\tOPEN\t0\tfrom file",
                            "LIST_END\t2"]),
             ] + quit_ok(3),
             "ADD from file\r\n\r\nLIST",
             ["[ok] ADD: created task #1", "#1     OPEN     owner -      from file",
              "[client] end of input; sending QUIT", "[ok] QUIT"])

    scenario("lines after QUIT are not sent",
             handshake() + quit_ok(1),
             "QUIT\nLIST\nADD never sent\n",
             ["[ok] QUIT"])

    scenario("1500-character line is dropped; later lines still run",
             handshake() + [
                 ("expect", "LIST\t1"),
                 ("batch", ["LIST_BEGIN\t1\t0", "LIST_END\t1"]),
             ] + quit_ok(2),
             "x" * 1500 + "\nLIST\nQUIT\n",
             ["[client] input line longer than 510 characters ignored",
              "[list] no tasks", "[ok] QUIT"])


def local_input_rules():
    print("== local command parsing (nothing invalid reaches the server)")
    long_ok = "y" * 256
    scenario("boundary values are accepted and encoded canonically",
             handshake() + [
                 ("expect", "CLAIM\t1\t7"), ("send", "OK\t1\tCLAIM\t7"),
                 ("expect", "CLAIM\t2\t4294967295"),
                 ("send", "OK\t2\tCLAIM\t4294967295"),
                 ("expect", "ADD\t3\t" + long_ok), ("send", "OK\t3\tADD\t1"),
                 ("expect", "WATCH\t4\tON"), ("send", "OK\t4\tWATCH\tON"),
             ] + quit_ok(5),
             f"CLAIM 007\nCLAIM 4294967295\nADD {long_ok}\nWATCH ON\nQUIT\n",
             ["[ok] CLAIM: you now own task #7",
              "[ok] CLAIM: you now own task #4294967295",
              "[ok] ADD", "[ok] WATCH ON", "[ok] QUIT"])

    # Each invalid line and the diagnostic it must produce, in order.
    invalid = [
        (b"list", "unknown command"),
        (b"LISTX", "unknown command"),
        (b" LIST", "unknown command"),
        (b"LIST extra", "usage: LIST"),
        (b"QUIT now", "usage: QUIT"),
        (b"ADD", "usage: ADD"),
        (b"ADD ", "usage: ADD"),
        (b"ADD a\tb", "description may contain only printable ASCII"),
        (b"ADD caf\xc3\xa9", "description may contain only printable ASCII"),
        (b"ADD a\x00b", "input line contains a NUL byte"),
        (b"ADD " + b"z" * 257, "description is longer than 256 characters"),
        (b"CLAIM", "usage: CLAIM"),
        (b"CLAIM 0", "usage: CLAIM"),
        (b"CLAIM -1", "usage: CLAIM"),
        (b"CLAIM +1", "usage: CLAIM"),
        (b"CLAIM  1", "usage: CLAIM"),
        (b"CLAIM 4294967296", "usage: CLAIM"),
        (b"DONE x", "usage: DONE"),
        (b"WATCH", "usage: WATCH"),
        (b"WATCH on", "usage: WATCH"),
        (b"WATCH ON OFF", "usage: WATCH"),
    ]
    # Blank lines in between must be ignored silently. QUIT\t1 proves that
    # no request ID was used by any rejected line.
    stdin = b"\n  \t\n".join(line for line, _ in invalid) + b"\nQUIT\n"
    scenario(f"{len(invalid)} invalid lines rejected locally; no ID consumed",
             handshake() + quit_ok(1),
             stdin,
             ["[client] " + diag for _, diag in invalid] + ["[ok] QUIT"])


def failures():
    print("== failure handling")
    scenario("connection refused",
             None, "LIST\n",
             ["[client] cannot connect to 127.0.0.1:"],
             ok_exit=False, errno="ECONNREFUSED", port=unused_port())

    proc = subprocess.run([CLIENT, "no-such-host.invalid", "5000"],
                          input=b"LIST\n", capture_output=True, timeout=TIMEOUT)
    out = (proc.stdout + proc.stderr).decode(errors="replace")
    check("unknown host",
          proc.returncode != 0 and "[client] cannot resolve host no-such-host.invalid" in out,
          out)

    scenario("server closes in the middle of a frame",
             handshake() + [("expect", "LIST\t1"),
                            ("raw", frame("LIST_BEGIN\t1\t0")[:7]), ("close",)],
             "LIST\n",
             ["[client] server closed the connection in the middle of a message; "
              "pending LIST request failed"],
             ok_exit=False, errno="ECONNRESET")

    scenario("server closes while a request is outstanding",
             handshake() + [("expect", "LIST\t1"), ("close",)],
             "LIST\n",
             ["[client] server closed the connection; pending LIST request failed"],
             ok_exit=False, errno="ECONNRESET")

    scenario("ERROR 0 (SERVER_FULL) during the handshake is terminal",
             [("expect", "HELLO\t1"),
              ("send", "ERROR\t0\tSERVER_FULL\tServer is full"), ("close",)],
             "LIST\n",
             ["[error] (fatal) SERVER_FULL: Server is full",
              "[client] server ended the session"],
             ok_exit=False, errno="EPROTO")

    # Protocol violations: each must end the session with EPROTO.
    violations = [
        ("frame length 5000 (above 4096)", "LIST\n",
         [("expect", "LIST\t1"), ("raw", struct.pack("!I", 5000))],
         "invalid frame length or malformed message"),
        ("frame length 0", "LIST\n",
         [("expect", "LIST\t1"), ("raw", struct.pack("!I", 0))],
         "invalid frame length or malformed message"),
        ("undecodable payload", "LIST\n",
         [("expect", "LIST\t1"), ("send", "BOGUS\tpayload")],
         "invalid frame length or malformed message"),
        ("reply with the wrong request ID", "LIST\n",
         [("expect", "LIST\t1"), ("send", "LIST_BEGIN\t9\t0")],
         "reply does not match the outstanding request ID"),
        ("LIST_END after fewer TASK records than announced", "LIST\n",
         [("expect", "LIST\t1"), ("send", "LIST_BEGIN\t1\t2"),
          ("send", "TASK\t1\t1\tOPEN\t0\tonly one"), ("send", "LIST_END\t1")],
         "LIST_END without exactly the announced TASK records"),
        ("OK names a different operation", "CLAIM 3\n",
         [("expect", "CLAIM\t1\t3"), ("send", "OK\t1\tDONE\t3")],
         "OK operation does not match the request"),
        ("OK names a different task", "CLAIM 3\n",
         [("expect", "CLAIM\t1\t3"), ("send", "OK\t1\tCLAIM\t4")],
         "OK names a different task than requested"),
    ]
    for name, stdin, steps, diag in violations:
        scenario(name, handshake() + steps + [("wait_close",)], stdin,
                 ["[client] protocol error: " + diag], ok_exit=False, errno="EPROTO")

    scenario("reply while no request is outstanding",
             handshake() + [("send", "OK\t1\tADD\t1"), ("wait_close",)],
             "QUIT\n",
             ["[client] protocol error: reply does not match the outstanding request ID"],
             ok_exit=False, errno="EPROTO", delay=1.0)

    scenario("EVENT before WELCOME",
             [("expect", "HELLO\t1"),
              ("send", "EVENT\tTASK_ADDED\t1\tOPEN\t0\ttoo early"), ("wait_close",)],
             "LIST\n",
             ["[client] protocol error: expected WELCOME"],
             ok_exit=False, errno="EPROTO")


def main():
    if not os.access(CLIENT, os.X_OK):
        print(f"client binary {CLIENT} not found; build it with: make -C tests/client")
        return 2
    print(f"client: {CLIENT}")
    normal_operation()
    local_input_rules()
    failures()
    passed = sum(results)
    print(f"== {passed} passed, {len(results) - passed} failed")
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
