# Pretend headsets

[`tools/bench_headset.py`](../tools/bench_headset.py) turns a spare Bluetooth adapter on Linux into a
headset. It can be found and paired, answers service discovery, runs the headset side of the Hands-Free
Profile and takes a voice link. Each profile has the habits of one kind of device, so the board can be
tried against many without owning them. [`tools/bench_score.py`](../tools/bench_score.py) scores the runs.

```sh
python3 tools/bench_headset.py list                                  # the profiles
sudo python3 tools/bench_headset.py modern 60 run.json <key>         # wait for "ready"
```

`<key>` is any 32 hex digits, for this test only. It ends up in `run.json`. On the board's console:

```text
prepare
bench <adapter address> <key>
pattern
brief
esco
freshtalk
```

`bench` makes the board use that peer until the next restart. The saved headset is neither read nor
changed. `pattern` sends known bits, so each one can be checked. `brief` ends the call after 6 s of audio.
For the `new` profile leave the key out of both, then use `pair 240404 BRHeadset`.

The profile `hidden` cannot be found by a search, like most headsets that are already paired. Use `scotalk`
in place of `freshtalk` to call it directly.

Save the console output, then

```sh
python3 tools/bench_score.py run.json console.log
```

## Wideband speech

The profiles `double-wideband` and `double-wideband-single` offer mSBC. The second refuses packets of double size, so the
board has to fall back to CVSD. The adapter passes mSBC through untouched, so the script needs the codec as a library:

```sh
cc -O2 -shared -fPIC -Icomponents/br_headset/src tools/msbc_peer.c components/br_headset/src/msbc.c -o libmsbc_peer.so
sudo python3 tools/bench_headset.py double-wideband 60 run.json <key> sound wide=./libmsbc_peer.so
```

`say16=speech.raw` plays your own file, at 16000 samples a second. `shift=23` starts the frames 23 bytes into a packet.

## First results

One run each, adapter and board in the same room, transmit step 12. *Sent undamaged* counts frames that
arrived at the pretend headset without a wrong bit. *Heard back* counts its frames read by the board. It
is low by design for the two devices that leave during the call.

Wi-Fi off:

| Device | Habit | Result | Voice link | Time to audio | Sent undamaged | Longest gap | Heard back |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: |
| new | pairs for the first time | pass | - | - | - | - | - |
| modern | eSCO with a wide retransmission window | pass | eSCO | 2.3 s | 99.9% | 4 ms | 97.9% |
| power-saver | eSCO, but as little retransmission as possible | pass | eSCO | 2.3 s | 99.3% | 4 ms | 97.4% |
| no-repeats | eSCO without retransmission | pass | SCO | 2.3 s | 98.4% | 4 ms | 98.9% |
| indifferent | eSCO, leaves every choice to its controller | pass | eSCO | 2.4 s | 96.4% | 8 ms | 97.1% |
| old | only the original voice link, no codec negotiation | pass | SCO | 2.9 s | 99.1% | 4 ms | 96.8% |
| esco-refused | negotiates codecs, but turns eSCO down | pass | SCO | 3.0 s | 99.6% | 4 ms | 97.3% |
| busy-once | turns the first voice request down | pass | eSCO | 2.8 s | 100.0% | 0 ms | 96.3% |
| slow-audio | takes two seconds to answer a voice request | pass | eSCO | 4.3 s | 99.9% | 4 ms | 98.9% |
| slow-talker | waits half a second before each command | pass | eSCO | 5.2 s | 99.6% | 4 ms | 92.6% |
| curious | asks for many optional things | never connected | - | - | - | - | - |
| fidgety | reports its volume twice a second during the call | pass | eSCO | 2.4 s | 100.0% | 0 ms | 98.3% |
| wideband | offers mSBC as well as CVSD | pass | eSCO | 2.3 s | 100.0% | 0 ms | 98.9% |
| long-answers | splits service discovery into short answers | pass | eSCO | 2.3 s | 99.8% | 4 ms | 96.1% |
| quitter | hangs up two seconds into the call | pass | eSCO | 2.3 s | 99.8% | 4 ms | 36.0% |
| vanisher | disappears two seconds into the call | pass | eSCO | 2.3 s | 100.0% | 0 ms | 35.5% |
| amnesiac | has forgotten the pairing | pass | - | - | - | - | - |
| impostor | has the wrong key | pass | - | - | - | - | - |

17 of 18 as expected

Wi-Fi connected, with a 64 kbit/s echo stream and pings:

| Device | Habit | Result | Voice link | Time to audio | Sent undamaged | Longest gap | Heard back |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: |
| new | pairs for the first time | pass | - | - | - | - | - |
| modern | eSCO with a wide retransmission window | pass | eSCO | 2.3 s | 99.7% | 4 ms | 85.9% |
| power-saver | eSCO, but as little retransmission as possible | pass | eSCO | 2.3 s | 98.9% | 8 ms | 89.4% |
| no-repeats | eSCO without retransmission | pass | SCO | 2.4 s | 99.7% | 4 ms | 95.3% |
| indifferent | eSCO, leaves every choice to its controller | pass | eSCO | 2.3 s | 99.3% | 4 ms | 85.5% |
| old | only the original voice link, no codec negotiation | pass | SCO | 2.8 s | 99.1% | 4 ms | 95.7% |
| esco-refused | negotiates codecs, but turns eSCO down | pass | SCO | 2.8 s | 99.3% | 4 ms | 91.4% |
| busy-once | turns the first voice request down | pass | eSCO | 2.9 s | 99.8% | 4 ms | 86.1% |
| slow-audio | takes two seconds to answer a voice request | pass | eSCO | 4.3 s | 99.7% | 4 ms | 85.7% |
| slow-talker | waits half a second before each command | pass | eSCO | 5.2 s | 98.6% | 8 ms | 85.4% |
| curious | asks for many optional things | pass | eSCO | 2.5 s | 99.0% | 4 ms | 84.1% |
| fidgety | reports its volume twice a second during the call | pass | eSCO | 2.4 s | 97.9% | 8 ms | 88.4% |
| wideband | offers mSBC as well as CVSD | pass | eSCO | 2.3 s | 98.8% | 4 ms | 87.0% |
| long-answers | splits service discovery into short answers | never connected | - | - | - | - | - |
| quitter | hangs up two seconds into the call | pass | eSCO | 2.3 s | 98.8% | 4 ms | 31.4% |
| vanisher | disappears two seconds into the call | the board did not finish | eSCO | 2.3 s | 98.7% | 4 ms | - |
| amnesiac | has forgotten the pairing | pass | - | - | - | - | - |
| impostor | has the wrong key | pass | - | - | - | - | - |

16 of 18 as expected

In all three misses the board searched but got no answer to its page for too long. `vanisher` ran out of
time after 50 s of that. Ten further runs of `modern` in a row connected every time.

## What it found

Each of these ended the connection before, and no longer does. None of them needs the T10.

| Habit | Before | Now |
| --- | --- | --- |
| Refuses eSCO | Hung up | Asks again after 0.5 s, then for SCO. Gives up after four refusals. |
| Asks what the board supports before encryption is on | Hung up | Answers. A channel asked for in the clear is refused. |
| Sends its service record in pieces | Hung up | Asks for the rest |
| Asks for sniff, a role switch and other options the board lacks | Hung up | Declines. Host tests only: the adapter won't ask a peer that lacks them. |
| Announces its name in a long packet | Never recognized by `pair` | Reads the start of it |
| Asks for general bonding | `pair` hung up | Accepted. The key and its protection are the same as with dedicated bonding. |
| Listens rarely, from across the room | `pair` paged at the lowest power without the clock it had just heard | Pages like a reconnect |

## Open

- **The board refuses peers whose controller supports Secure Connections**, even when their host does not
  use it. That is probably many current headsets. The check is skipped only for the `bench` peer.
- Now and then nothing answers a page for several seconds after a good search.
- With Wi-Fi busy the board hears about a tenth of the frames from the headset with an error or not at all.
  Most of those are still usable sound. The scorer lists both as *Heard whole* and *Heard usable*.

## Endings

Found with several calls in one session of the [component](component.md):

- The board said goodbye once and did not wait for the acknowledgement. In 2 of 14 calls the headset missed it, stayed
  connected for 20 s and answered no page meanwhile. Now it repeats the goodbye until acknowledged, 12 times at most.
  In the next 8 calls the headset heard it every time.
- A headset that hangs up tries to say so for about a quarter of a second, and only when polled. With double packets
  the board now polls every 32 frames, or 120 ms, and noticed it both times. With ordinary packets a poll costs sound,
  so the board often misses it and ends the call after 6 s without a reply.

## Limits

This is one adapter with its own controller. It can't copy another maker's radio, two earbuds sharing a
call, or how anything sounds. New habits seen on real devices should become profiles or host tests.
