#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""TCP load peer for the Wi-Fi sharing trial. Moves zeros, stores nothing."""
import socket
import sys
import threading


def serve(conn):
    with conn:
        try:
            way = conn.recv(1)
            block = bytes(16384)
            while way == b"D":
                conn.sendall(block)
            while way == b"U" and conn.recv(65536):
                pass
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            while way == b"E" and (data := conn.recv(4096)):
                conn.sendall(data)
        except OSError:
            pass


with socket.create_server(("", int(sys.argv[1]) if len(sys.argv) > 1 else 5201)) as server:
    while True:
        threading.Thread(target=serve, args=(server.accept()[0],), daemon=True).start()
