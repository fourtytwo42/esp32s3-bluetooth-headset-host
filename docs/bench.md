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

For reproducible reports include the board, ESP-IDF revision, headset,
transport, control counts and voice counters. Omit addresses, private keys,
flash images, raw speech and unrelated serial logs.
