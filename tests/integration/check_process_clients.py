#!/usr/bin/env python3
"""Exercise three independent client processes against one server.

Attribution: AI-assisted test drafted with OpenAI ChatGPT (Codex, 2026-12-02)
from the project's client commands and concurrency requirements.
"""
import os
import selectors
import signal
import socket
import subprocess
import sys
import time


def unused_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def wait_for_text(selector, buffers, process, expected, timeout=5.0):
    deadline = time.monotonic() + timeout
    fd = process.stdout.fileno()
    while time.monotonic() < deadline:
        while b"\n" in buffers[fd]:
            line, buffers[fd] = buffers[fd].split(b"\n", 1)
            text = line.decode("ascii", errors="replace")
            if expected in text:
                return text
        remaining = deadline - time.monotonic()
        for key, _ in selector.select(remaining):
            chunk = os.read(key.fd, 4096)
            if not chunk:
                selector.unregister(key.fileobj)
                break
            buffers[key.fd] += chunk
    raise AssertionError(f"timed out waiting for {expected!r} from client")


def main():
    server_path = sys.argv[1] if len(sys.argv) > 1 else "./server"
    client_path = sys.argv[2] if len(sys.argv) > 2 else "./client"
    port = unused_port()
    server = subprocess.Popen([server_path, str(port)], stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True)
    clients = []
    selector = selectors.DefaultSelector()
    buffers = {}
    try:
        for _ in range(50):
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=0.1):
                    break
            except OSError:
                time.sleep(0.1)
        else:
            raise AssertionError("server did not start listening")

        for _ in range(3):
            proc = subprocess.Popen([client_path, "127.0.0.1", str(port)],
                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, bufsize=0)
            clients.append(proc)
            selector.register(proc.stdout, selectors.EVENT_READ)
            buffers[proc.stdout.fileno()] = b""
            wait_for_text(selector, buffers, proc, "Connected to the task board")
        print("PASS  three independent client processes overlap")

        clients[0].stdin.write(b"WATCH ON\n")
        clients[0].stdin.flush()
        wait_for_text(selector, buffers, clients[0], "[ok] WATCH")
        clients[1].stdin.write(b"ADD Cross-process integration task\n")
        clients[1].stdin.flush()
        wait_for_text(selector, buffers, clients[1], "[ok] ADD")
        wait_for_text(selector, buffers, clients[0], "[event] task #1 added:")
        print("PASS  watcher receives an update from another process")

        clients[2].stdin.write(b"LIST\n")
        clients[2].stdin.flush()
        wait_for_text(selector, buffers, clients[2], "Cross-process integration task")
        print("PASS  third process sees shared task state")

        for proc in clients:
            proc.stdin.write(b"QUIT\n")
            proc.stdin.flush()
        for proc in clients:
            wait_for_text(selector, buffers, proc, "[ok] QUIT")
            if proc.wait(timeout=5) != 0:
                raise AssertionError(f"client exited unsuccessfully: {proc.returncode}")
        print("PASS  all clients shut down normally")
    finally:
        for proc in clients:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        if server.poll() is None:
            server.send_signal(signal.SIGINT)
            try:
                server.wait(timeout=3)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait()
        selector.close()
        server.stderr.close()
        for proc in clients:
            if proc.stdout and not proc.stdout.closed:
                proc.stdout.close()
            if proc.stderr and not proc.stderr.closed:
                proc.stderr.close()


if __name__ == "__main__":
    main()
