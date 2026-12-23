# Bench observations

One T10 headset was tested with the original ESP32-S3 development build.
The numbers describe short trials with Wi-Fi off. They do not establish
compatibility with other devices.

## What worked

Moving the central's LMP setup-complete exchange ahead of pairing let the
headset complete both key checks. Dedicated bonding and a fresh challenge
allowed repeated reconnects while the headset stayed on. Headset power
cycles sometimes returned status 0x06. Recovery used an explicit, same-peer
repair. The newer flow also completes HFP during initial pairing.

The headset initiated SDP first on some runs. Giving it a separate inbound
channel allowed the central to finish discovery. The T10 reported channel 4.
The gateway negotiated credit-based RFCOMM and handled 14 AT command lines
in a representative session. A one-bank test received 49 valid encrypted
control packets and no invalid ones.

## What remains open

| Trial | Observed return |
| --- | --- |
| HV3, 30 bytes every 3.75 ms | 413 NULL responses in 640 intervals, zero voice packets |
| EV3, 20 bytes every 2.5 ms | Proposal rejected with status 0x20 |
| EV3, 30 bytes every 3.75 ms | Setup and removal accepted. No valid voice response. |
| One-bank EV3 trial | 55 of 86 control replies, zero replies to 24 audio polls, zero incoming voice packets for 96 outbound attempts |

The radio can receive ACL traffic between unanswered voice attempts.
Listening at three return phases also found no matching voice header.
The EV3 diagnostic stops after 96 unanswered data attempts, before its
delayed tone bursts. There is no implemented retransmission scheduler.
The next useful measurement is an independent timestamped trace of the
negotiated slots and audio address at both ends.

## Separating codec selection from radio reception

In an expanded receive window, 56 valid control replies started at samples
892–908 relative to capture start (16 MS/s, nominal sample 896). There
were no valid synchronous headers during 24 audio polls, 96 data attempts
or 72 receive-only intervals. The receiver logs average absolute ADC
magnitudes in three windows. A strong reading alone can be interference.

With the HF codec negotiation bit enabled, the headset listed CVSD and
explicitly confirmed codec 1. Under the voice recognition indicator it
returned 55 valid control headers and zero audio frames. Simulating an
outgoing call also returned 55 valid control headers spread across all
four measurement periods, with the same zero audio frames. Link removal
was accepted on both runs. These comparisons used eSCO address 5 and
offset 0. The next build uses address 2 and tests offset 2 for the local
call and offset 0 for voice recognition.

With address 2 and offset 2, the local call produced 60 valid control
headers and still no EV3 returns. In a separate HV3 local call the
central sent 640 frames including both tone bursts. Of 409 valid headers
in those return windows, 408 were NULL and one carried traffic on the
RFCOMM channel. None carried HV3 audio. The radio saw that control packet
at frame 45. Its contents were not logged. A valid header in group 2
does not demonstrate microphone audio or speaker playback.

For `scotest`, the central now drains pending control replies during
the test. A responsive HV3 link can continue through both quiet tones
even without inbound audio. HV3 has no voice payload acknowledgement.
Keep the headset off your ears. The test ends after at most 640 frames.

If direct paging repeatedly times out but the saved headset is discoverable,
`scofresh` obtains a new clock estimate and runs the same authenticated test.
It cannot replace the bond. After codec selection the hexadecimal
`request_mask` records command families only. Bits 0 through 5 indicate
speaker gain, microphone gain, call list, codec connection, hangup and
other commands, respectively. No AT arguments are printed.

The `RAW RF` groups cover control (0), eSCO polls (1), audio attempts
(2) and passive observation (3). The `ctl` counters cover warmup, the
observation interval, other active exchanges and teardown. The
`off_slot` guard checks the central's local schedule only. It cannot
confirm which slots the headset used or whether it decoded the payload.

## Independent controller checks

* [libbtbb](https://github.com/greatscottgadgets/libbtbb) decodes the
  generated access codes and packet headers in the [optional host
  test](../tests/btbb_reference.c). Three synthetic piconets exercise
  HV3, EV3 and NULL, including clock boundaries. The decoder agreed on
  5,760 headers and the non-adaptive hop function matched for 11,520
  slots. The test has no device input. It cannot validate RF timing,
  audio payloads or headset behavior.
* [Bumble](https://github.com/google/bumble/blob/main/bumble/hfp.py)
  and [BTstack](https://github.com/bluekitchen/btstack/blob/master/src/classic/hfp.c)
  describe CVSD D1 (HV3) and S1 (EV3) host settings.
  [RootCanal](https://github.com/google/rootcanal/blob/main/model/controller/sco_connection.cc)
  models a six-slot interval for 30-byte EV3 at 8,000 bytes per second
  and a two-slot retransmission window with the power optimization
  setting. This agrees with the proposal here. The lab has no working
  retransmission scheduler yet.
* Following [Core Vol 2 Part B §8.6.2](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/br-edr-controller/baseband-specification.html),
  [the earlier probe](https://github.com/fourtytwo42/esp32s3-classic-headset/tree/21911ffa0fcdf10a5734376000abf76902bbfc2f)
  compared replies after POLL to receive-only windows at all
  three slot-pair positions. A peripheral can send
  HV3 in a reserved slot even when the central is silent. A quiet window
  is inconclusive. Inspect the actual HV3 counts separately from NULLs.

### T10 trial with the three-position check

The same-session repair test on the development board completed pairing,
encryption, codec selection and all five local call indicators. With
D-SCO set to 0, each of the three slot-pair positions returned 10 valid
headers in 16 POLL trials. The 16 silent trials at each position produced
no matching headers. None of the 640 outbound HV3 attempts yielded HV3
in return. The 389 valid replies in those windows were 387 NULLs and
two DM1 packets. The post-selection command mask included speaker gain.
The listener heard a connection prompt only, without either test tone.

These data do not isolate the failure to the headset or to the central.
An incorrect slot offset alone appears less likely.
The receiver also reported a PLL calibration delay before link setup.

### SCO startup

The SCO test now acknowledges acceptance with a single POLL and starts
HV3 without a warmup, echo request or slot sweep. The target times are
2.5 and 5 ms from the start of the transaction that returned acceptance.
The first HV3 transmission should log `first_ticks=16` (312.5 us per tick).
`gaps` counts departures from the 12-tick frame period between scheduled
transmissions. `continuous` is the longest uninterrupted run of outgoing
frames. Both counters describe the central's local schedule.

The first completed fast-start trial used basic hopping. The POLL got a
valid reply and the first voice transmission was scheduled at tick 16.
An inbound speaker gain command led to one break. The remaining 589
frames ran continuously. The listener heard nothing and the return
windows contained 386 NULLs, one DH1 and no HV3.

### Adaptive hopping comparison

Simulated call tests request AHS(79) if the peer advertises peripheral
AFH support. The request goes out after authentication and encryption,
at an ACL-U frame boundary. A 480-slot delay precedes the switch. The
response moves to the central's channel for that exchange. Header and
payload clocks still advance to the peripheral's slot. The `voice`
command retains the basic hopping path. AHS(79) keeps all channels in
use and does not implement simultaneous Wi-Fi operation.

The T10 acknowledged the switch. The SCO trial had 465 valid headers
in 734 post-switch exchanges. During the 640 outbound voice frames the
central saw 408 NULLs, one DH1 and no HV3. In a separate EV3 trial the
central saw 59 control headers but no responses to 24 eSCO polls or
96 EV3 transmissions. Both tests reached codec confirmation. These
results rule out a missing AFH request as the sole explanation.

For reproducible reports include the board, ESP-IDF revision, headset,
transport, control counts and voice counters. Omit addresses, private keys,
flash images, raw speech and unrelated serial logs.
