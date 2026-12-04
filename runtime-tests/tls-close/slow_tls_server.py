#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""TLS server for TlsCloseStress: answers each HTTP/1.1 request with a 64 MiB body sent slowly, in chunks with
short pauses, so clients are in the middle of a read (often blocked in it) when their socket is closed.

usage: slow_tls_server.py <port> <cert.pem> <key.pem>     (listens on 127.0.0.1)
"""
import random
import socket
import ssl
import sys
import threading
import time

BODY = 64 << 20
CHUNK = b"x" * 16384
PAUSES = (0, 0, 0.001, 0.005, 0.02, 0.05)


def serve(conn, ctx):
    try:
        with ctx.wrap_socket(conn, server_side=True) as s:
            while True:  # keep-alive: one response per request
                request = b""
                while b"\r\n\r\n" not in request:
                    data = s.recv(4096)
                    if not data:
                        return
                    request += data
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                          b"Content-Length: %d\r\n\r\n" % BODY)
                sent = 0
                while sent < BODY:
                    s.sendall(CHUNK)
                    sent += len(CHUNK)
                    time.sleep(random.choice(PAUSES))
    except (OSError, ssl.SSLError):
        pass  # the client closed: that is the point


def main(port, cert, key):
    ctx = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
    ctx.load_cert_chain(cert, key)
    server = socket.create_server(("127.0.0.1", int(port)), backlog=512)
    print(f"slow_tls_server: listening on 127.0.0.1:{port}", flush=True)
    while True:
        conn, _ = server.accept()
        threading.Thread(target=serve, args=(conn, ctx), daemon=True).start()


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
