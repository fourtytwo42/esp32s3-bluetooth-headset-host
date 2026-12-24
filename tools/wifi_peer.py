#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""TCP load peer for the Wi-Fi sharing trials: wifi_peer.py [port] [largest segment]. Stores nothing."""
import socket
import struct
import sys
import threading
import time


def loss(conn):
    """Segments sent and repeated, from Linux's struct tcp_info."""
    info = conn.getsockopt(socket.IPPROTO_TCP, 11, 232)
    if len(info) < 164:
        return ""
    return f"repeated {struct.unpack_from('I', info, 100)[0]} sent {struct.unpack_from('I', info, 156)[0]}"


def chat(conn):
    """A voice service: think for 1 s after a question, then 6 s of speech. See chat() in wifi_link.c."""
    data, reply = b"", 0
    while more := conn.recv(4096):
        data += more
        while len(data) >= 180:
            packet, data = data[:180], data[180:]
            if packet[0] == 1:
                reply += 1
                threading.Thread(target=speak, args=(conn, reply), daemon=True).start()


def speak(conn, reply):
    begin = time.monotonic() + 1
    try:
        for i in range(100):
            time.sleep(max(0, begin + max(0, i - 4) * 0.06 - time.monotonic()))
            conn.sendall(struct.pack("<BxH", 2, reply) + bytes(176))
    except OSError:
        pass


def serve(conn):
    with conn:
        way = b""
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
            if way == b"C":
                chat(conn)
        except OSError:
            pass
        try:
            print(time.strftime("%H:%M:%S"), way.decode(), loss(conn), flush=True)
        except OSError:
            pass


def stream(port):
    """Numbered datagrams for whoever asks. See wifi_hold.c."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("", port))
        while True:
            ask, who = s.recvfrom(256)
            if len(ask) != 12 or ask[:4] != b"STRM":
                continue
            count, every = struct.unpack_from("<II", ask, 4)
            begin = time.monotonic()
            for i in range(min(count, 4096)):
                time.sleep(max(0, begin + i * max(every, 5) / 1000 - time.monotonic()))
                try:
                    s.sendto(struct.pack("<I", i) + bytes(156), who)
                except OSError as e:            # the board did not answer an address request
                    print("stream", i, e, flush=True)
            s.setblocking(False)                    # what came meanwhile: speech, or the same request again
            try:
                while s.recvfrom(256):
                    pass
            except BlockingIOError:
                s.setblocking(True)


threading.Thread(target=stream, args=(int(sys.argv[1]) if len(sys.argv) > 1 else 5201,), daemon=True).start()
with socket.socket() as server:
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if len(sys.argv) > 2:
        server.setsockopt(socket.IPPROTO_TCP, socket.TCP_MAXSEG, int(sys.argv[2]))
    server.bind(("", int(sys.argv[1]) if len(sys.argv) > 1 else 5201))
    server.listen()
    while True:
        threading.Thread(target=serve, args=(server.accept()[0],), daemon=True).start()
