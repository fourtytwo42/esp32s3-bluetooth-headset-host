#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Bench peer for the `air` command. Needs Linux, root and a spare adapter.

Accepts one encrypted connection and one raw voice link from the board, then
compares every received bit with the known pattern in main/air_pattern.h.
Pairing keys stay in memory. Nothing here prints a device address.

  air_peer.py [seconds] [output.json]
"""
import collections, fcntl, json, select, socket, struct, sys, time

STEPS = (3, 6, 8, 10, 12)
BYTES, REPLY = 30, 0x5A
BLUETOOTH, DEFER_SETUP, VOICE = 274, 7, 11


def frame(index):
    x = (index + 1) * 2654435761 & 0xFFFFFFFF
    out = bytearray()
    for _ in range(BYTES):
        x ^= x << 13 & 0xFFFFFFFF
        x ^= x >> 17
        x ^= x << 5 & 0xFFFFFFFF
        out.append(x >> 24)
    return bytes(out)


def wrong(a, b):
    return bin(int.from_bytes(a, 'little') ^ int.from_bytes(b, 'little')).count('1')


def match(stream, limit=9000):
    """Place each 30-byte piece. Returns [(frame index or None, wrong bits, offset)]."""
    known = [frame(i) for i in range(limit)]
    where = collections.defaultdict(list)
    for i, k in enumerate(known):
        for j in range(BYTES - 2):
            where[k[j:j + 3]].append((i, j))
    # Vote on byte alignment and on the distance between position and index.
    votes = collections.Counter()
    for p in range(len(stream) - 2):
        for i, j in where.get(stream[p:p + 3], ()):
            votes[p - j - i * BYTES] += 1
    if not votes:
        return []
    shifts = [s for s, n in votes.most_common(12) if n >= 20]
    out = []
    start = min(shifts, default=0) % BYTES
    for p in range(start, len(stream) - BYTES + 1, BYTES):
        piece, best = stream[p:p + BYTES], (None, 240)
        for s in shifts:
            i, r = divmod(p - s, BYTES)
            if r == 0 and 0 <= i < limit:
                n = wrong(piece, known[i])
                if n < best[1]:
                    best = (i, n)
        out.append((best[0] if best[1] <= 72 else None, best[1], p))
    return out


class Adapter:
    def __init__(self):
        ctl = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_HCI)
        try:
            fcntl.ioctl(ctl.fileno(), 0x400448C9, 0)
        except OSError as e:
            if e.errno != 114:                        # already up
                raise
        self.s = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_HCI)
        self.s.setsockopt(socket.SOL_HCI, socket.HCI_FILTER,
                          struct.pack('<IIIH2x', 1 << 4 | 1 << 3, 0xFFFFFFFF, 0xFFFFFFFF, 0))
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
        self.s.bind((0,))

    def send(self, ogf, ocf, data=b''):
        self.s.send(struct.pack('<BHB', 1, ogf << 10 | ocf, len(data)) + data)

    def setup(self, ogf, ocf, data=b''):
        op = ogf << 10 | ocf
        self.send(ogf, ocf, data)
        end = time.time() + 2
        while time.time() < end:
            if select.select([self.s], [], [], 0.5)[0]:
                e = self.s.recv(1100)
                if e[0] == 4 and e[1] == 0x0E and struct.unpack_from('<H', e, 4)[0] == op:
                    if e[6]:
                        raise SystemExit(f'command {op:04x} failed: {e[6]:#x}')
                    return e[7:]
        raise SystemExit(f'command {op:04x}: no answer')


def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 60
    hci = Adapter()
    hci.setup(3, 0x03)                                # reset, then report every event
    hci.setup(3, 0x01, b'\xff' * 7 + b'\x3f')
    hci.setup(3, 0x13, b'BR Bench Peer'.ljust(248, b'\0'))
    hci.setup(3, 0x56, b'\x01')                       # simple pairing
    hci.setup(3, 0x7A, b'\x00')                       # no Secure Connections: the board uses P-192
    hci.setup(3, 0x1C, struct.pack('<HH', 0x90, 0x90))    # listen for pages all the time
    hci.setup(3, 0x26, struct.pack('<H', 0x0063))         # raw bits, no voice codec
    # Listening sockets make the kernel accept both links.
    acl = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_L2CAP)
    acl.bind(('00:00:00:00:00:00', 0x1001))
    acl.listen(1)
    sco = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_SCO)
    sco.setsockopt(BLUETOOTH, VOICE, struct.pack('<H', 0x0063))
    sco.bind(b'00:00:00:00:00:00')
    sco.listen(1)
    hci.setup(3, 0x1A, b'\x02')                       # connectable, not discoverable
    print('ready', flush=True)
    t0, link, voice, events = time.time(), None, None, []
    stream, flags, stamps = bytearray(), collections.Counter(), []
    note = lambda *a: (events.append((round(time.time() - t0, 3),) + a), print(*events[-1], flush=True))
    sizes = collections.Counter()
    while time.time() - t0 < seconds:
        ready = select.select([hci.s, sco], [], [], 0.2)[0]
        if sco in ready:
            voice = sco.accept()[0]
            voice.setblocking(False)
            note('voice socket open')
            for _ in range(4):
                voice.send(bytes([REPLY]) * 60)
        if hci.s not in ready:
            continue
        p = hci.s.recv(1100)
        if p[0] == 3:
            handle, n = struct.unpack_from('<HB', p, 1)
            flags[handle >> 12 & 3] += 1
            sizes[n] += 1
            stamps.append((round(time.time() - t0, 4), len(stream), handle >> 12 & 3))
            stream += p[4:4 + n]
            if voice:                                 # same rate out as in
                try:
                    voice.send(bytes([REPLY]) * n)
                except OSError:
                    flags['send_failed'] += 1
            continue
        code, d = p[1], p[3:]
        if code == 0x31:
            hci.send(1, 0x2B, d[:6] + bytes([3, 0, 0]))     # no input, no output, no bonding
        elif code == 0x33:
            hci.send(1, 0x2C, d[:6])
        elif code == 0x17:
            hci.send(1, 0x0C, d[:6])
        elif code == 0x04:
            note('call', 'link type', d[9])
        elif code == 0x03:
            note('connected', d[0])
            link = struct.unpack_from('<H', d, 1)[0]
        elif code == 0x36:
            note('pairing', d[0])
        elif code == 0x08:
            note('encryption', d[0], d[3])
        elif code == 0x2C:
            note('voice', d[0], 'type', d[9], 'rx', struct.unpack_from('<H', d, 12)[0], 'air', d[16])
        elif code == 0x05:
            note('disconnected', d[3])
            if struct.unpack_from('<H', d, 1)[0] == link:
                break
    hci.setup(3, 0x1A, b'\x00')
    placed = match(bytes(stream))
    report(placed, stream, flags, sizes)
    if len(sys.argv) > 2:
        json.dump({'events': events, 'frames': placed, 'stamps': stamps, 'raw': bytes(stream).hex()},
                  open(sys.argv[2], 'w'))


def report(placed, stream, flags, sizes):
    print('bytes', len(stream), 'status flags', dict(flags), 'sizes', dict(sizes))
    seen = {i: n for i, n, _ in placed if i is not None}
    if not seen:
        print('pattern never found')
        return
    first, last = min(seen), max(seen)
    print(f'frames {first}..{last}: found {len(seen)} of {last - first + 1}')
    print('step sent found% clean% bit_error%')
    for step in STEPS:
        ids = [i for i in range(first, last + 1) if STEPS[i // 64 % 5] == step]
        got = [seen[i] for i in ids if i in seen]
        if got:
            print(f'{step:4} {len(ids):4} {100 * len(got) / len(ids):6.1f} '
                  f'{100 * sum(not n for n in got) / len(ids):6.1f} {100 * sum(got) / 240 / len(got):9.3f}')


if __name__ == '__main__':
    main()
