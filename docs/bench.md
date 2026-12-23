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

For reproducible reports include the board, ESP-IDF revision, headset,
transport, control counts and voice counters. Omit addresses, private keys,
flash images, raw speech and unrelated serial logs.
