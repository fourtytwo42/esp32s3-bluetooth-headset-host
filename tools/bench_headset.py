#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""A pretend headset for testing a gateway. Needs Linux, root, a spare adapter and air_peer.py.

It can be found and paired, answers service discovery, runs the headset side of the
Hands-Free Profile and takes a voice link. A profile gives it the habits of one kind of
device. Everything it sees goes to a JSON file. Use a test link key only: it ends up there.

  bench_headset.py <profile> <seconds> <output.json> [link key in hex, or none] [keep] [sound] [say=FILE] [drop=SECONDS] [vanish=SECONDS]
                   [wide=LIBRARY] [say16=FILE] [shift=BYTES]
  bench_headset.py list

With 'keep' the adapter is not reset, so its clock runs on from one call to the next, as a headset's does.
With 'say=FILE' its microphone speaks that file instead of a tone: 16 bits, 8000 samples a second, mono, repeated.
With 'drop=' or 'vanish=' it hangs up or disappears that long after the voice link opened.
With 'wide=' it speaks wideband to a gateway that chooses it. The library is built from msbc_peer.c. 'say16=' is the
file to speak then, at 16000 samples a second, and 'shift=' starts its frames that many bytes into a packet.
With 'sound' every profile decodes ordinary sound, as 'tones' does, instead of taking the bits as they are.
"""
import base64, collections, ctypes, json, math, select, signal, socket, struct, sys, time
from air_peer import BYTES, Adapter, match

BLUETOOTH, DEFER, VOICE = 274, 7, 11
NAME = b'BRHeadset'
EV3, HV3 = 0x08, 0x04
NO_EDR = 0x3C0                      # these bits forbid the EDR eSCO packets

# Accept_Synchronous_Connection: longest latency in ms, retransmission effort, packet types.
QUALITY, POWER, NONE, ANY = (13, 2), (10, 1), (7, 0), (0xFFFF, 255)

BASE = dict(
    about='',
    features=0x9F,                  # AT+BRSF: codec negotiation, volume, call waiting, voice recognition
    codecs='1',
    channel=4,                      # RFCOMM
    window=QUALITY,
    refuse_esco=False,              # answer eSCO with an error, take SCO
    refuse_first=0,                 # number of voice requests to turn down
    answer_after=0.0,               # seconds before a voice request is answered
    at_delay=0.0,                   # seconds before each AT command
    extra=(),                       # AT commands after the service level connection
    repeat_extra=0.0,               # send them again this often, in seconds
    scan=(0x800, 0x12),             # interval and window for being found and called, in slots
    hidden=False,                   # listens for calls, but cannot be found
    split_sdp=0,                    # bytes per service discovery answer, 0 for all at once
    drop_after=0.0,                 # hang up this long after the voice link opened
    vanish_after=0.0,               # or stop answering without a word
    button_after=0.0,               # or ask for the end of the call, as a button does
    forget=False,                   # has lost the link key
    wrong_key=False,
    air=0x63,                       # voice setting: 0x63 takes bits as they are, 0x60 has the adapter decode CVSD
    packets=NO_EDR | EV3 | HV3,     # which kinds of voice packet it takes
    expect='call',                  # call, pair, or fail: what a good gateway should manage
)
PROFILES = {
    'modern': dict(about='eSCO with a wide retransmission window'),
    'power-saver': dict(about='eSCO, but as little retransmission as possible', window=POWER),
    'no-repeats': dict(about='eSCO without retransmission', window=NONE),
    'indifferent': dict(about='eSCO, leaves every choice to its controller', window=ANY),
    'old': dict(about='only the original voice link, no codec negotiation', refuse_esco=True, features=0x1E, codecs=''),
    'esco-refused': dict(about='negotiates codecs, but turns eSCO down', refuse_esco=True),
    'busy-once': dict(about='turns the first voice request down', refuse_first=1),
    'slow-audio': dict(about='takes two seconds to answer a voice request', answer_after=2.0),
    'slow-talker': dict(about='waits half a second before each command', at_delay=0.5),
    'curious': dict(about='asks for many optional things', extra=(
        'AT+CMEE=1', 'AT+CLIP=1', 'AT+CCWA=1', 'AT+NREC=0', 'AT+BIA=1,1,1,1,1,1,1', 'AT+COPS=3,0', 'AT+COPS?',
        'AT+CNUM', 'AT+BTRH?', 'AT+XAPL=0000-0000-0100,10', 'AT+IPHONEACCEV=1,1,5', 'AT+BIND=1,2', 'AT+CLCC')),
    'fidgety': dict(about='reports its volume twice a second during the call', extra=('AT+VGS=9', 'AT+VGM=9'), repeat_extra=0.5),
    'wideband': dict(about='offers mSBC as well as CVSD', codecs='1,2'),
    'long-answers': dict(about='splits service discovery into short answers', split_sdp=12),
    'hidden': dict(about='already paired, so it takes calls but cannot be found', hidden=True),
    'tones': dict(about='like hidden, but decodes ordinary sound and lists the beeps', hidden=True, air=0x60, window=POWER, packets=NO_EDR & ~0x40 | EV3 | HV3),
    'double-wideband': dict(about='like double, and offers wideband speech', hidden=True, codecs='1,2', packets=NO_EDR & ~0x40 | EV3 | HV3),
    'double-wideband-single': dict(about='offers wideband speech, but refuses packets of double size', hidden=True, codecs='1,2'),
    'double': dict(about='like hidden, and takes voice packets of double size', hidden=True, packets=NO_EDR & ~0x40 | EV3 | HV3),
    'sleepy': dict(about='listens for a call only every 2.56 seconds', scan=(0x1000, 0x12)),
    'quitter': dict(about='hangs up two seconds into the call', drop_after=2.0, expect='drop'),
    'double-quitter': dict(about='the same with voice packets of double size', drop_after=2.0, window=POWER, packets=NO_EDR & ~0x40 | EV3 | HV3, expect='drop'),
    'vanisher': dict(about='disappears two seconds into the call', vanish_after=2.0, expect='drop'),
    'amnesiac': dict(about='has forgotten the pairing', forget=True, expect='fail'),
    'impostor': dict(about='has the wrong key', wrong_key=True, expect='fail'),
    'new': dict(about='pairs for the first time', expect='pair'),
}


def service_record(channel):
    def seq(b):
        return bytes([0x35, len(b)]) + b
    protocols = seq(seq(b'\x19\x01\x00') + seq(b'\x19\x00\x03\x08' + bytes([channel])))
    return seq(seq(b'\x09\x00\x04' + protocols))


def place(stream, period=16384, chunk=12000):
    """Which frame each piece of the call is, and its wrong bits. The pattern repeats in long calls."""
    if len(stream) < 9000 * BYTES:
        return [(i, n) for i, n, _ in match(stream) if i is not None]
    out, last = [], 0
    for at in range(0, len(stream), chunk * BYTES):
        expected = last
        for i, n, offset in match(stream[at:at + (chunk + 1) * BYTES], period):
            if i is not None:
                near = expected + offset // BYTES
                i += period * round((near - i) / period)
                out.append((i, n))
                last = i
    return out


WAVE = [round(3000 * math.sin(math.pi * i / 4)) for i in range(8)]


def beeps(stream, rate=8000):
    """Start, length in ms, pitch and level of each beep in 16-bit sound. Pieces under 50 ms apart are one beep."""
    pcm = struct.unpack(f'<{len(stream) // 2}h', stream[:len(stream) // 2 * 2])
    out, n, ms = [], rate // 100, rate // 1000
    for at in range(0, len(pcm) - n + 1, n):
        block = pcm[at:at + n]
        level = sum(map(abs, block)) / n
        if level < 200:
            continue
        crossings = sum((a < 0) != (b < 0) for a, b in zip(block, block[1:]))
        if out and at - out[-1][1] < 50 * ms:
            out[-1][1] = at + n
        else:
            out.append([at, at + n, 0, 0, 0])
        out[-1][2] += crossings
        out[-1][3] += level
        out[-1][4] += 1
    return [dict(start_ms=a // ms, ms=(b - a) // ms, hz=round(c * 50 / k), level=round(v / k), filled=round(n * k / (b - a), 2))
            for a, b, c, v, k in out]


class Headset:
    def __init__(self, profile, seconds, key):
        self.p = dict(BASE, **PROFILES[profile])
        self.words = WAVE
        self.words16 = [round(3000 * math.sin(math.pi * i / 8)) for i in range(16)]
        self.lib, self.wideband, self.shift = None, False, 0
        self.inbox, self.outbox, self.frames, self.holes = bytearray(), bytearray(), 0, 0
        for option in sys.argv[5:]:
            for name in 'drop', 'vanish', 'button':
                if option.startswith(name + '='):
                    self.p[name + '_after'] = float(option.split('=')[1])
            if option.startswith('wide='):
                self.lib = ctypes.CDLL(option[5:])
            if option.startswith('shift='):
                self.shift = int(option[6:])
            if option.startswith('say16='):
                said = open(option[6:], 'rb').read()
                self.words16 = struct.unpack(f'<{len(said) // 2}h', said[:len(said) // 2 * 2])
            if option.startswith('say='):
                said = open(option[4:], 'rb').read()
                self.words = struct.unpack(f'<{len(said) // 2}h', said[:len(said) // 2 * 2])
        if 'sound' in sys.argv[5:]:
            self.p['air'] = 0x60
        if self.lib:                    # Linux wants to know before anyone calls
            self.p['air'] = 0x63
        self.profile, self.seconds, self.key = profile, seconds, key
        self.t0, self.events, self.lines = time.time(), [], []
        self.stream, self.sent, self.spoken = bytearray(), 0, 0
        self.link = self.peer = self.sdp = self.rf = self.voice = self.voice_at = None
        self.requests, self.todo, self.buffer, self.steps = 0, [], b'', []
        self.sdp_rest, self.ready, self.wire = b'', False, collections.Counter()

    def note(self, *a):
        self.events.append((round(time.time() - self.t0, 3),) + a)
        print(*self.events[-1], flush=True)

    def later(self, seconds, action):
        self.todo.append((time.time() + seconds, action))

    def start(self):
        h = self.hci = Adapter()
        listen = struct.pack('<HH', *self.p['scan'])
        eir = bytes([0, len(NAME) + 1, 9]) + NAME + b'\x05\x03\x1e\x11\x08\x11'
        # A reset can move the clock of the bench adapter by 20.48 s, half its cycle of channels.
        for command in (() if 'keep' in sys.argv[5:] else ((3, 0x03),)) + ((3, 0x01, b'\xff' * 7 + b'\x3f'), (3, 0x13, NAME.ljust(248, b'\0')),
                        (3, 0x24, b'\x04\x04\x24'), (3, 0x52, eir.ljust(241, b'\0')), (3, 0x56, b'\x01'),
                        (3, 0x7A, b'\x00'), (3, 0x1C, listen), (3, 0x1E, listen), (3, 0x26, struct.pack('<H', self.p['air']))):
            h.setup(*command)
        any_address = '00:00:00:00:00:00'
        self.sdp_listen = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_L2CAP)
        self.sdp_listen.bind((any_address, 1))
        self.rf_listen = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
        self.rf_listen.bind((any_address, self.p['channel']))
        self.sco_listen = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_SEQPACKET, socket.BTPROTO_SCO)
        self.sco_listen.setsockopt(BLUETOOTH, VOICE, struct.pack('<H', self.p['air']))
        self.sco_listen.bind(any_address.encode())
        self.sco_listen.setsockopt(BLUETOOTH, DEFER, struct.pack('<I', 1))
        for s in self.sdp_listen, self.rf_listen, self.sco_listen:
            s.listen(2)
        h.setup(3, 0x1A, b'\x02' if self.p['hidden'] else b'\x03')
        print('ready', flush=True)

    # Service discovery: one record with the RFCOMM channel, however it is asked.
    def on_sdp(self):
        try:
            q = self.sdp.recv(1024)
        except OSError:
            q = b''
        if not q:
            self.sdp = None
            return
        body = service_record(self.p['channel'])
        size = self.p['split_sdp'] or len(body)
        at = 0
        if q[-3:-2] == b'\x02':
            at = struct.unpack('>H', q[-2:])[0]
        part, rest = body[at:at + size], at + size
        more = b'\x02' + struct.pack('>H', rest) if rest < len(body) else b'\0'
        answer = struct.pack('>H', len(part)) + part + more
        self.sdp.send(b'\x07' + q[1:3] + struct.pack('>H', len(answer)) + answer)
        self.note('service discovery', q[0], len(part), 'of', len(body))

    # Hands-Free Profile, the headset's side.
    def say(self, line):
        def now():
            if self.rf:
                self.lines.append((round(time.time() - self.t0, 3), '>', line))
                try:
                    self.rf.send(line.encode() + b'\r')
                except OSError:
                    pass
        self.later(self.p['at_delay'], now)

    def next_step(self):
        if self.steps:
            self.say(self.steps.pop(0))
        elif not self.ready:
            self.ready = True
            self.note('service level ready')
            self.ask_extra()

    def ask_extra(self):
        for i, line in enumerate(self.p['extra']):
            self.later(0.1 * i, lambda line=line: self.say(line))
        if self.p['repeat_extra']:
            self.later(self.p['repeat_extra'], self.ask_extra)

    def on_rf(self):
        try:
            data = self.rf.recv(1024)
        except OSError:
            data = b''
        if not data:
            self.note('serial channel closed')
            self.rf = None
            return
        self.buffer += data
        while b'\r\n' in self.buffer:
            line, self.buffer = self.buffer.split(b'\r\n', 1)
            if not line:
                continue
            line = line.decode('latin1')
            self.lines.append((round(time.time() - self.t0, 3), '<', line))
            if line.startswith('+BRSF:'):
                negotiate = int(line[6:]) & 512 and self.p['features'] & 128
                self.steps = (['AT+BAC=' + self.p['codecs']] if negotiate else []) + [
                    'AT+CIND=?', 'AT+CIND?', 'AT+CMER=3,0,0,1', 'AT+VGS=9']
            elif line.startswith('+BCS:'):
                codec = line[5:].strip()
                self.wideband = codec == '2'
                self.note('codec', codec)
                self.say('AT+BCS=' + codec)
            elif line in ('OK', 'ERROR') and not self.ready:
                self.next_step()

    # Voice requests are answered here, not by the kernel, to choose the terms.
    def on_voice_request(self, address, kind):
        self.requests += 1
        self.note('voice request', 'eSCO' if kind == 2 else 'SCO')
        if self.requests <= self.p['refuse_first'] or kind == 2 and self.p['refuse_esco']:
            self.note('voice refused')
            self.hci.send(1, 0x2A, address + b'\x0d')
            return
        latency, effort = self.p['window']
        terms = struct.pack('<IIHHBH', 8000, 8000, latency, 0x63 if self.wideband else self.p['air'], effort, self.p['packets'])
        self.later(self.p['answer_after'], lambda: self.hci.send(1, 0x29, address + terms))

    def on_voice(self):
        try:
            data = self.voice.recv(1024)
        except BlockingIOError:
            return
        except OSError:
            data = b''
        if not data:
            self.voice = None
            return
        if self.wideband and self.lib:
            return self.on_wideband(data)
        self.stream += data
        try:
            if self.p['air'] == 0x60:       # speak a steady 1 kHz tone, for the board's `echo` to play back
                n = len(data) // 2
                self.voice.send(struct.pack(f'<{n}h', *(self.words[(self.spoken + i) % len(self.words)] for i in range(n))))
                self.spoken += n
            else:
                self.voice.send(b'\x5a' * len(data))
        except OSError:
            self.wire['send failed'] += 1

    def on_wideband(self, data):
        self.inbox += data
        while len(self.inbox) >= 60:
            pcm = ctypes.create_string_buffer(240)
            self.holes += not self.lib.peer_unpack(bytes(self.inbox[:60]), pcm)
            self.frames += 1
            self.stream += pcm.raw
            del self.inbox[:60]
        while len(self.outbox) < len(data) + self.shift:
            words = self.words16
            pcm = struct.pack('<120h', *(words[(self.spoken + i) % len(words)] for i in range(120)))
            self.spoken += 120
            packed = ctypes.create_string_buffer(60)
            self.lib.peer_pack(pcm, packed)
            if self.shift:
                self.outbox += bytes(self.shift)
                self.shift = 0
            self.outbox += packed.raw
        try:
            self.voice.send(bytes(self.outbox[:len(data)]))
            del self.outbox[:len(data)]
        except OSError:
            self.wire['send failed'] += 1

    def hang_up(self):
        self.note('hanging up')
        self.hci.send(1, 6, struct.pack('<HB', self.link, 0x13))

    def vanish(self):
        self.note('vanishing')
        self.hci.send(3, 0x03)

    def on_hci(self):
        """True when the connection has ended."""
        p = self.hci.s.recv(1100)
        code, d, p = p[1], p[3:], self.p
        if code == 0x0F and d[0]:
            self.note('command refused', hex(struct.unpack_from('<H', d, 2)[0]), 'reason', d[0])
        elif code == 0x0E and struct.unpack_from('<H', d, 1)[0] == 0x1407 and len(d) >= 12:
            # Its own clock first, then the gateway's as it sees it, in units of 312.5 us.
            self.clocks.append((round(time.time(), 4), struct.unpack_from('<I', d, 6)[0]))
            if len(self.clocks) == 2:
                (at, own), (_, theirs) = self.clocks
                self.note('clock', 'own', own, 'at', at, 'offset', ((own >> 2) - (theirs >> 2)) & 0x7FFF)
        elif code == 0x31:
            self.hci.send(1, 0x2B, d[:6] + bytes([3, 0, 4]))       # no buttons, general bonding
        elif code == 0x33:
            self.hci.send(1, 0x2C, d[:6])
        elif code == 0x17:
            key = None if p['forget'] else self.key
            if key and p['wrong_key']:
                key = bytes(b ^ 0x55 for b in key)
            self.note('asked for the key', 'has one' if key else 'has none')
            self.hci.send(1, 0x0B if key else 0x0C, d[:6] + (key or b''))
        elif code == 0x18:
            self.key = d[6:22]
            self.note('new key')
        elif code == 0x04 and d[9] == 1:
            self.note('call')
        elif code == 0x04:
            self.on_voice_request(d[:6], d[9])
        elif code == 0x03 and not d[0] and d[9] == 1:
            self.link = struct.unpack_from('<H', d, 1)[0]
            self.note('connected')
            self.hold = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_L2CAP)
            self.hold.setblocking(False)
            try:
                self.hold.connect((':'.join(f'{b:02x}' for b in d[8:2:-1]), 0))
            except BlockingIOError:
                pass
        elif code == 0x36:
            self.note('pairing', d[0])
        elif code == 0x08:
            self.note('encryption', d[0], d[3])
        elif code == 0x2C:
            self.note('voice', d[0], 'type', d[9], 'interval', d[10], 'window', d[11], 'rx', struct.unpack_from('<H', d, 12)[0])
            if not d[0]:
                self.voice_at = time.time()
                self.clocks = []
                for which in 0, 1:
                    self.hci.send(5, 7, struct.pack('<HB', self.link, which))
                if p['drop_after']:
                    self.later(p['drop_after'], self.hang_up)
                if p['button_after']:
                    self.later(p['button_after'], lambda: self.say('AT+CHUP'))
                if p['vanish_after']:
                    self.later(p['vanish_after'], self.vanish)
        elif code == 0x05 and struct.unpack_from('<H', d, 1)[0] == self.link:
            self.note('disconnected', d[3])
            return True
        return False

    def run(self):
        self.start()
        end = time.time() + self.seconds
        stop = []                       # a caller that knows the test is over sends SIGTERM
        signal.signal(signal.SIGTERM, lambda *_: stop.append(1))
        while time.time() < end and not stop:
            due = [a for a in self.todo if a[0] <= time.time()]
            self.todo = [a for a in self.todo if a[0] > time.time()]
            for _, action in due:
                action()
            wait = [s for s in (self.hci.s, self.sdp_listen, self.rf_listen, self.sco_listen, self.sdp, self.rf, self.voice) if s]
            got = select.select(wait, [], [], 0.02)[0]
            if self.voice in got:
                self.on_voice()
            if self.sdp in got:
                self.on_sdp()
            if self.rf in got:
                self.on_rf()
            if self.sdp_listen in got:
                self.sdp = self.sdp_listen.accept()[0]
            if self.rf_listen in got:
                self.rf = self.rf_listen.accept()[0]
                self.note('serial channel open')
                self.say(f'AT+BRSF={self.p["features"]}')
            if self.sco_listen in got:
                self.voice = self.sco_listen.accept()[0]
                self.voice.setblocking(False)
            if self.hci.s in got and self.on_hci():
                break
        try:
            self.hci.setup(3, 0x1A, b'\0')
        except SystemExit:
            pass
        decoded = self.p['air'] == 0x60 or self.wideband
        good = {i for i, n in place(bytes(self.stream)) if not n} if self.stream and not decoded else set()
        longest = run = 0
        for i in range(min(good, default=0), max(good, default=-1) + 1):
            run = 0 if i in good else run + 1
            longest = max(longest, run)
        return {'rate': 16000 if self.wideband else 8000, 'wideband_frames': self.frames, 'wideband_holes': self.holes,
                'beeps': beeps(bytes(self.stream), 16000 if self.wideband else 8000) if decoded else [], 'sound': base64.b64encode(self.stream).decode() if decoded else '', 'longest_gap': longest, 'profile': self.profile, 'expect': self.p['expect'], 'about': self.p['about'], 'events': self.events, 'at': self.lines,
                'key': self.key.hex() if self.key else '', 'voice_bytes': len(self.stream),
                'first': min(good, default=0), 'last': max(good, default=-1), 'clean': len(good)}


if __name__ == '__main__':
    if sys.argv[1:] == ['list']:
        for name, p in PROFILES.items():
            print(name, p.get('expect', 'call'), p['about'], sep='\t')
        sys.exit()
    profile, seconds, output = sys.argv[1], float(sys.argv[2]), sys.argv[3]
    key = bytes.fromhex(sys.argv[4]) if len(sys.argv) > 4 and sys.argv[4] != 'none' else None
    result = Headset(profile, seconds, key).run()
    json.dump(result, open(output, 'w'))
