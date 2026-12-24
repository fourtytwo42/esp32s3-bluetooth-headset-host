#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Bench peer for the `air` command. Needs Linux, root and a spare adapter.

Accepts one encrypted connection and one raw voice link from the board, then
compares every received bit with the known pattern in components/br_headset/src/air_pattern.h.
Pairing keys stay in memory. Nothing here prints a device address.

With `mix` before `air` the board sends CVSD audio. Name a .pcm file to record
what the adapter's own decoder makes of it: 16-bit little-endian, 8 kHz. With
`echo` instead, name a second .pcm file to speak. It repeats until the call ends.

With `headset` as the last argument it can be found, and listens for 11.25 ms every
1.28 s as headsets do, for the `airfind` command. Otherwise it listens all the time.

With `quiet` as the last argument it stops listening for other devices during the call.

  air_peer.py [seconds] [output.json] [fixed step, or 0 when the board alternates] [speak.pcm] [headset] [quiet]
"""
import collections, fcntl, json, select, socket, struct, sys, time

STEPS = (3, 6, 8, 10, 12)
BYTES, REPLY = 30, 0x5A
BLUETOOTH, DEFER, VOICE, PKT_STATUS = 274, 7, 11, 16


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
    shifts = [s for s, n in votes.most_common() if n >= 20]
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
                          struct.pack('<IIIH2x', 1 << 4, 0xFFFFFFFF, 0xFFFFFFFF, 0))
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


def prime(voice, fill):
    left, end = 4, time.time() + 0.5
    while left:
        try:
            voice.send(bytes([fill]) * 60)
            left -= 1
        except OSError:                               # the kernel has yet to see its own event
            if time.time() > end:
                raise
            time.sleep(0.002)


def main():
    quiet = sys.argv[-1] == 'quiet'                   # stop listening for others once connected
    if quiet:
        sys.argv.pop()
    sparse = sys.argv[-1] == 'headset'
    if sparse:
        sys.argv.pop()
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 60
    pcm = len(sys.argv) > 2 and sys.argv[2].endswith('.pcm')
    speech, spoken = open(sys.argv[4], 'rb').read() if pcm and len(sys.argv) > 4 else b'\0' * 960, 0
    setting = struct.pack('<H', 0x0060 if pcm else 0x0063)
    hci = Adapter()
    hci.setup(3, 0x03)                                # reset, then report every event
    hci.setup(3, 0x01, b'\xff' * 7 + b'\x3f')
    hci.setup(3, 0x13, b'BR Bench Peer'.ljust(248, b'\0'))
    hci.setup(3, 0x56, b'\x01')                       # simple pairing
    hci.setup(3, 0x7A, b'\x00')                       # no Secure Connections: the board uses P-192
    listen = struct.pack('<HH', *((0x800, 0x12) if sparse else (0x90, 0x90)))
    hci.setup(3, 0x1C, listen)                        # for pages, all the time unless told otherwise
    hci.setup(3, 0x1E, listen)                        # and for searches
    hci.setup(3, 0x26, setting)                       # raw bits, or CVSD decoded to 16-bit samples
    # Listening sockets make the kernel accept both links.
    acl = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_L2CAP)
    acl.bind(('00:00:00:00:00:00', 0x1001))
    acl.listen(1)
    sco = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_SCO)
    sco.setsockopt(BLUETOOTH, VOICE, setting)
    sco.bind(b'00:00:00:00:00:00')
    if not pcm:
        # Accept by hand: the kernel then asks for retransmission, and for a wide enough window.
        sco.setsockopt(BLUETOOTH, DEFER, struct.pack('<I', 1))
    sco.listen(1)
    hci.setup(3, 0x1A, b'\x03' if sparse else b'\x02')      # connectable, and discoverable if asked
    print('ready', flush=True)
    t0, link, voice, events = time.time(), None, None, []
    stream, flags, stamps = bytearray(), collections.Counter(), []
    note = lambda *a: (events.append((round(time.time() - t0, 3),) + a), print(*events[-1], flush=True))
    sizes, asked, levels = collections.Counter(), 0, []
    while time.time() - t0 < seconds:
        ready = select.select([hci.s, sco] + ([voice] if voice else []), [], [], 0.2)[0]
        if voice in ready:
            try:
                data, extra, _, _ = voice.recvmsg(1024, 64)
            except OSError:
                data = b''
            if not data:
                voice.close()
                voice = None
                continue
            status = extra[0][2][0] if extra else 0       # 0 good, 1 maybe damaged, 2 lost, 3 partly lost
            flags[status] += 1
            sizes[len(data)] += 1
            stamps.append((round(time.time() - t0, 4), len(stream), status))
            stream += data
            try:                                          # same rate out as in
                if pcm:
                    voice.send(bytes(speech[(spoken + i) % len(speech)] for i in range(len(data))))
                    spoken += len(data)
                else:
                    voice.send(bytes([REPLY]) * len(data))
            except OSError:
                flags['send_failed'] += 1
        if sco in ready:
            voice = sco.accept()[0]
            if not pcm:
                voice.setsockopt(BLUETOOTH, VOICE, setting)
                voice.recv(1)                         # accepts the link, returns nothing
            voice.setblocking(False)
            try:
                voice.setsockopt(BLUETOOTH, PKT_STATUS, struct.pack('<I', 1))
            except OSError:
                note('no packet status here')
            note('voice socket open')
            if pcm:
                prime(voice, 0)
        if voice and time.time() - asked > 0.08:
            asked = time.time()
            hci.send(5, 5, struct.pack('<H', link))       # read RSSI
        if hci.s not in ready:
            continue
        p = hci.s.recv(1100)
        code, d = p[1], p[3:]
        if code == 0x0E and struct.unpack_from('<H', d, 1)[0] == 0x1405 and not d[3]:
            levels.append((len(stream) // BYTES, struct.unpack('b', d[6:7])[0]))
        elif code == 0x31:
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
            if not d[0]:                              # a raw socket stops the kernel closing an idle link
                hold = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_L2CAP)
                hold.setblocking(False)
                try:
                    hold.connect((':'.join(f'{b:02x}' for b in d[8:2:-1]), 0))
                except BlockingIOError:
                    pass
        elif code == 0x36:
            note('pairing', d[0])
        elif code == 0x08:
            note('encryption', d[0], d[3])
        elif code == 0x2C:
            if quiet:
                hci.send(3, 0x1A, b'\x00')
            if voice and not pcm and not d[0]:
                prime(voice, REPLY)
            note('voice', d[0], 'type', d[9], 'interval', d[10], 'window', d[11], 'rx', struct.unpack_from('<H', d, 12)[0], 'air', d[16])
        elif code == 0x05 and d[3] == 0x16:
            note('closed by this computer')
            break
        elif code == 0x05:
            note('disconnected', d[3])
            if struct.unpack_from('<H', d, 1)[0] == link:
                break
    hci.setup(3, 0x1A, b'\x00')
    if pcm:
        print('bytes', len(stream), 'status flags', dict(flags), 'sizes', dict(sizes))
        open(sys.argv[2], 'wb').write(stream)
        return
    placed = match(bytes(stream))
    report(placed, stream, flags, sizes, int(sys.argv[3]) if len(sys.argv) > 3 else 0)
    strength(placed, levels, int(sys.argv[3]) if len(sys.argv) > 3 else 0)
    if len(sys.argv) > 2:
        json.dump({'levels': levels, 'events': events, 'frames': placed, 'stamps': stamps, 'raw': bytes(stream).hex()},
                  open(sys.argv[2], 'w'))


def strength(placed, levels, fixed):
    """The adapter's own RSSI reading per transmit step, taken 32 to 63 frames into each step."""
    by = collections.defaultdict(list)
    for piece, rssi in levels:
        i = next((p[0] for p in placed[max(0, piece - 3):piece] if p[0] is not None), None)
        if i is not None and (fixed or i % 64 >= 32):
            by[fixed or STEPS[i // 64 % 5]].append(rssi)
    for step, v in sorted(by.items()):
        print(f'step {step:2} rssi min {min(v)} median {sorted(v)[len(v) // 2]} max {max(v)} n={len(v)}')


def report(placed, stream, flags, sizes, fixed=0):
    print('bytes', len(stream), 'status flags', dict(flags), 'sizes', dict(sizes))
    seen = {i: n for i, n, _ in placed if i is not None}
    if not seen:
        print('pattern never found')
        return
    first, last = min(seen), max(seen)
    print(f'frames {first}..{last}: found {len(seen)} of {last - first + 1}')
    print('step sent found% clean% bit_error%')
    for step in (fixed,) if fixed else STEPS:
        ids = [i for i in range(first, last + 1) if fixed or STEPS[i // 64 % 5] == step]
        got = [seen[i] for i in ids if i in seen]
        if got:
            print(f'{step:4} {len(ids):4} {100 * len(got) / len(ids):6.1f} '
                  f'{100 * sum(not n for n in got) / len(ids):6.1f} {100 * sum(got) / 240 / len(got):9.3f}')


if __name__ == '__main__':
    main()
