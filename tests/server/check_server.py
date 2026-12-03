#!/usr/bin/env python3
"""
Server checks over real TCP connections, independent of the client module.

Usage: python3 tests/server/check_server.py <path-to-server-binary> [port]
The binary must accept `<port>` and call server_run(), stopping on SIGINT.

Drafted by Claude and Modified/Reviewed by Cindy
"""
import signal
import socket
import struct
import subprocess
import sys
import time

SERVER = sys.argv[1] if len(sys.argv) > 1 else "./server"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 50920
LOG = "server_check.log"
results = []


def check(name, ok, detail=""):
    results.append(ok)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else f"   [{detail}]"))


# ---------- framing helpers ----------

def frame(text):
    data = text.encode() if isinstance(text, str) else text
    return struct.pack("!I", len(data)) + data


def recv_exact(s, n):
    data = b""
    while len(data) < n:
        chunk = s.recv(n - len(data))
        if not chunk:
            raise EOFError("connection closed")
        data += chunk
    return data


def recv_msg(s):
    (n,) = struct.unpack("!I", recv_exact(s, 4))
    return recv_exact(s, n).decode()


def is_closed(s):
    try:
        while True:                       # skip any frames still queued
            if s.recv(4096) == b"":
                return True
    except ConnectionResetError:
        return True
    except socket.timeout:
        return False


def connect():
    s = socket.create_connection(("127.0.0.1", PORT))
    s.settimeout(2)
    return s


def session(name=None):
    """Connect and complete HELLO/WELCOME. Returns (socket, session_id)."""
    s = connect()
    s.sendall(frame("HELLO\t1"))
    reply = recv_msg(s).split("\t")
    assert reply[0] == "WELCOME", reply
    return s, int(reply[1])


class Client:
    """Tracks request IDs so each test reads like the protocol."""

    def __init__(self):
        self.sock, self.sid = session()
        self.rid = 0

    def send(self, cmd, *args):
        self.rid += 1
        self.sock.sendall(frame("\t".join([cmd, str(self.rid), *map(str, args)])))
        return self.rid

    def req(self, cmd, *args):
        self.send(cmd, *args)
        return recv_msg(self.sock)

    def list(self):
        rid = self.send("LIST")
        begin = recv_msg(self.sock).split("\t")
        assert begin[:2] == ["LIST_BEGIN", str(rid)], begin
        rows = [recv_msg(self.sock) for _ in range(int(begin[2]))]
        end = recv_msg(self.sock)
        assert end == f"LIST_END\t{rid}", end
        return rows


def no_frame_waiting(s, wait=0.2):
    s.settimeout(wait)
    try:
        s.recv(1, socket.MSG_PEEK)
        return False
    except socket.timeout:
        return True
    finally:
        s.settimeout(2)


# ---------- checks ----------

def run():
    # Handshake
    s = connect()
    s.sendall(frame("HELLO\t1"))
    check("HELLO 1 -> WELCOME <session_id>", recv_msg(s).startswith("WELCOME\t"))
    s.close()

    s = connect()
    s.sendall(frame("HELLO\t2"))
    m = recv_msg(s)
    check("HELLO 2 -> ERROR 0 BAD_VERSION, then closed",
          m.startswith("ERROR\t0\tBAD_VERSION\t") and is_closed(s), m)

    s = connect()
    s.sendall(frame("LIST\t1"))
    m = recv_msg(s)
    check("request before HELLO -> ERROR 0 BAD_REQUEST, then closed",
          m.startswith("ERROR\t0\tBAD_REQUEST\t") and is_closed(s), m)

    # Three concurrent clients
    a, b, c = Client(), Client(), Client()
    check("3 clients connected at once with distinct session IDs",
          len({a.sid, b.sid, c.sid}) == 3)

    check("empty LIST -> LIST_BEGIN 0 then LIST_END", a.list() == [])

    m = a.req("WATCH", "ON")
    check("WATCH ON -> OK <id> WATCH ON", m == f"OK\t{a.rid}\tWATCH\tON", m)

    m = b.req("ADD", "Write report")
    check("ADD -> OK <id> ADD 1", m == f"OK\t{b.rid}\tADD\t1", m)
    m = recv_msg(a.sock)
    check("watcher gets EVENT TASK_ADDED", m == "EVENT\tTASK_ADDED\t1\tOPEN\t0\tWrite report", m)
    check("non-watcher gets no EVENT", no_frame_waiting(b.sock) and no_frame_waiting(c.sock))

    m = c.req("CLAIM", 1)
    check("CLAIM open task -> OK CLAIM", m == f"OK\t{c.rid}\tCLAIM\t1", m)
    m = recv_msg(a.sock)
    check("watcher gets EVENT TASK_CLAIMED with owner",
          m == f"EVENT\tTASK_CLAIMED\t1\tCLAIMED\t{c.sid}\tWrite report", m)

    # Ownership and error codes (session stays open)
    m = b.req("CLAIM", 1)
    check("CLAIM claimed task -> TASK_NOT_OPEN", m.startswith(f"ERROR\t{b.rid}\tTASK_NOT_OPEN\t"), m)
    m = b.req("DONE", 1)
    check("DONE someone else's task -> NOT_OWNER", m.startswith(f"ERROR\t{b.rid}\tNOT_OWNER\t"), m)
    m = b.req("CLAIM", 99)
    check("CLAIM missing task -> TASK_NOT_FOUND", m.startswith(f"ERROR\t{b.rid}\tTASK_NOT_FOUND\t"), m)
    b.req("ADD", "Second task")
    recv_msg(a.sock)                                  # TASK_ADDED for task 2
    m = b.req("DONE", 2)
    check("DONE an OPEN task -> BAD_REQUEST with request ID (non-fatal)",
          m.startswith(f"ERROR\t{b.rid}\tBAD_REQUEST\t"), m)
    m = b.req("WATCH", "OFF")
    check("session still usable after non-fatal errors", m == f"OK\t{b.rid}\tWATCH\tOFF", m)

    # LIST with tasks
    rows = b.list()
    check("LIST returns tasks in ID order with status/owner",
          rows == [f"TASK\t{b.rid}\t1\tCLAIMED\t{c.sid}\tWrite report",
                   f"TASK\t{b.rid}\t2\tOPEN\t0\tSecond task"], rows)

    # Watcher's own change: OK must come before its own EVENT
    a.send("CLAIM", 2)
    first, second = recv_msg(a.sock), recv_msg(a.sock)
    check("requester's OK queued before its own EVENT",
          first == f"OK\t{a.rid}\tCLAIM\t2" and second.startswith("EVENT\tTASK_CLAIMED\t2\t"),
          f"{first} | {second}")

    m = a.req("DONE", 2)
    ev = recv_msg(a.sock)
    check("DONE by owner -> OK, EVENT TASK_DONE keeps owner",
          m == f"OK\t{a.rid}\tDONE\t2" and ev == f"EVENT\tTASK_DONE\t2\tDONE\t{a.sid}\tSecond task",
          f"{m} | {ev}")

    # Disconnect reopens claims
    c.sock.close()
    m = recv_msg(a.sock)
    check("claimant disconnects -> watcher gets TASK_REOPENED",
          m == "EVENT\tTASK_REOPENED\t1\tOPEN\t0\tWrite report", m)
    rows = b.list()
    check("reopened task is OPEN with owner 0 in LIST", rows[0].endswith("\t1\tOPEN\t0\tWrite report"), rows)
    check("DONE task is not reopened", rows[1].endswith(f"\t2\tDONE\t{a.sid}\tSecond task"), rows)

    # Protocol violations
    d = Client()
    d.sock.sendall(frame("FROB\t1\tx"))
    d.rid = 1
    m = recv_msg(d.sock)
    check("unknown command -> UNKNOWN_COMMAND with its ID, session stays open",
          m.startswith("ERROR\t1\tUNKNOWN_COMMAND\t") and d.req("LIST") .startswith("LIST_BEGIN"), m)
    recv_msg(d.sock); recv_msg(d.sock); recv_msg(d.sock)   # rest of that LIST

    d.sock.sendall(frame(f"LIST\t{d.rid}"))                 # repeated ID
    m = recv_msg(d.sock)
    check("repeated request ID -> ERROR 0 BAD_REQUEST, then closed",
          m.startswith("ERROR\t0\tBAD_REQUEST\t") and is_closed(d.sock), m)

    e = Client()
    e.sock.sendall(frame("ADD\t1\tbad\x01byte"))
    m = recv_msg(e.sock)
    check("malformed payload -> ERROR 0 BAD_REQUEST, then closed",
          m.startswith("ERROR\t0\tBAD_REQUEST\t") and is_closed(e.sock), m)

    f = Client()
    f.sock.sendall(struct.pack("!I", 5000))
    check("frame length > 4096 -> closed without reply", is_closed(f.sock))

    g = Client()
    g.sock.sendall(struct.pack("!I", 20) + b"ADD\t1\tcut")
    g.sock.close()
    time.sleep(0.2)
    check("EOF mid-frame closes only that client", b.req("WATCH", "OFF").startswith("OK"))

    # TCP stream handling
    data = frame(f"ADD\t{b.rid + 1}\tsplit across sends")
    b.rid += 1
    for i in range(0, len(data), 3):
        b.sock.send(data[i:i + 3])
        time.sleep(0.01)
    m = recv_msg(b.sock)
    check("split frame (3 bytes per send) handled", m == f"OK\t{b.rid}\tADD\t3", m)

    b.sock.sendall(frame(f"WATCH\t{b.rid + 1}\tON") + frame(f"WATCH\t{b.rid + 2}\tOFF"))
    b.rid += 2
    m1, m2 = recv_msg(b.sock), recv_msg(b.sock)
    check("coalesced frames (2 in one send) handled in order",
          m1.endswith("WATCH\tON") and m2.endswith("WATCH\tOFF"), f"{m1} | {m2}")
    recv_msg(a.sock)                                     # TASK_ADDED for task 3

    # Capacity: 128 tasks
    a.req("WATCH", "OFF")
    long_desc = "x" * 256
    for _ in range(125):
        b.req("ADD", long_desc)
    m = b.req("ADD", "one too many")
    check("ADD past 128 tasks -> CAPACITY_REACHED", m.startswith(f"ERROR\t{b.rid}\tCAPACITY_REACHED\t"), m)
    check("full 128-task LIST fits in the send queue", len(b.list()) == 128)

    # Slow reader: never reads, keeps asking for ~37 KB LISTs
    slow = Client()
    slow.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    for _ in range(20):
        slow.send("LIST")
    time.sleep(0.5)
    check("slow reader does not block other clients", b.req("WATCH", "OFF").startswith("OK"))
    time.sleep(0.3)
    check("slow reader dropped when its send queue overflows",
          "send queue full" in open(LOG).read())

    # QUIT
    q = Client()
    m = q.req("QUIT")
    check("QUIT -> OK <id> QUIT, then closed", m == f"OK\t{q.rid}\tQUIT" and is_closed(q.sock), m)

    # 32-client limit (a and b are still connected)
    extra = [connect() for _ in range(30)]
    time.sleep(0.3)
    over = connect()
    try:
        m = recv_msg(over)
    except Exception as exc:                                  # noqa: BLE001
        m = repr(exc)
    check("33rd client -> ERROR 0 SERVER_FULL, then closed",
          m.startswith("ERROR\t0\tSERVER_FULL\t") and is_closed(over), m)
    for s in extra:
        s.close()

    return a


def main():
    log = open(LOG, "w")
    srv = subprocess.Popen([SERVER, str(PORT)], stderr=log, stdout=subprocess.PIPE)
    for _ in range(50):                       # wait up to 5 s for the listener
        try:
            socket.create_connection(("127.0.0.1", PORT)).close()
            break
        except ConnectionRefusedError:
            time.sleep(0.1)
    try:
        a = run()
        srv.send_signal(signal.SIGINT)
        rc = srv.wait(timeout=3)
        check("SIGINT -> server_run returns 0", rc == 0, f"exit {rc}")
        check("shutdown closes client sockets", is_closed(a.sock))
    except Exception as exc:                                  # noqa: BLE001
        check("unexpected exception", False, repr(exc))
    finally:
        if srv.poll() is None:
            srv.kill()
    print(f"\n{sum(results)}/{len(results)} passed  (server log: {LOG})")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
