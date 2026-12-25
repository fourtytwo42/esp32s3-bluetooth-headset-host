# Use it in your project

`components/br_headset` makes a two-way voice call with a saved Bluetooth Classic headset while Wi-Fi stays
connected. The interface is one header, [br_headset.h](../components/br_headset/include/br_headset.h).

```c
#include "br_headset.h"

// Wi-Fi is connected by now, on a 20 MHz channel and with power saving off.
br_headset_start();
br_headset_connect();                       // returns at once

struct br_headset_status s;
br_headset_status(&s);
if (s.state == BR_HEADSET_TALKING) {
    br_headset_play(reply, count);          // mono, 16 bits, s.rate samples a second
    count = br_headset_record(speech, 160); // the microphone stays live during replies
}
br_headset_disconnect();
```

The [starter](../examples/starter) is a complete application in one file, with pairing and a button.
[Connect it to your app](your-app.md) covers sound, a lost headset and a busy application.

## Buttons, and a faster start

Three settings apply from the next call on. Without them everything is as in version 0.1.0, with two small changes: the
board tells headsets that it has a voice assistant, and accepts their assistant button.

| Setting | What it does |
| --- | --- |
| `br_headset_as()` | What the headset takes the sound for: a call, an assistant, or nothing in particular |
| `br_headset_music()` | Opens a music connection and remote control too, as a phone does. No music is sent |
| `br_headset_stay()` | Keeps the connection when the headset hangs up, and begins again at once |

`br_headset_sign()` then returns what the headset sends. See [Buttons and taps](buttons.md).

`br_headset_status.step_ms` tells how long each step of the last call took, and `br_headset_listen()` counts the
headset's own attempts to call the board, which it cannot answer yet.

## Two sound qualities

A headset that offers wideband speech (mSBC) and takes voice packets of double size gets a call at 16000 samples a second,
which carries speech up to 7 kHz. All others get CVSD at 8000, which ends below 4 kHz. `br_headset_status.rate` tells which
one it is, from the moment the call is open. Both codecs are whole-number code. Per 7.5 ms on an ESP32-S3, measured on
core 0 beside a running application, wideband takes 0.18 ms to pack and 0.25 ms to unpack, and CVSD 0.18 and 0.40 ms.

If the headset refuses double packets, the call is set up again with CVSD. Tried over the air with the bench headset: frames
that start with the packet, frames that start 23 bytes into it, and a headset that refuses. Host tests cover all 60 places
a frame can start. One real headset, true wireless earbuds, took wideband in three calls of about four minutes each, with
clear speech both ways in the two that were used to talk. That is one model, so please report others. [msbc_test.c](../tests/msbc_test.c) also compares the
codec with the one that comes with ESP-IDF, when built with it.

During a call the Wi-Fi station's MTU is 290, so that TCP connections opened then use small packets. An access point answers
losses by slowing down, at worst to 1 Mbit/s, where packets of 536 bytes do not fit between two turns of the headset. On the
bench that stalled a 4000 byte answer for 9.5, 11 and 17 s. With small packets the worst was 2.4 s in four calls. Datagrams
over 262 bytes are split. The old value returns when the call ends.

## Steps

1. Add this to `main/idf_component.yml`. The build then downloads the component and the three it needs.

   ```yaml
   dependencies:
     br_headset:
       git: https://github.com/fourtytwo42/esp32s3-bluetooth-headset-host.git
       path: components/br_headset
       version: v0.2.0
   ```

   Or copy `components/br_headset`, `bt_br`, `esp_sdr` and `sdr_os` into your project.
2. Take over the settings in the starter's [sdkconfig.defaults](../examples/starter/sdkconfig.defaults). The build stops
   and names the lines if a required one is missing. The 64 KiB at `0x3fcd0000` have to stay free. A linker check fails if
   they are not.
3. Keep everything of yours on core 0. A task of the component holds core 1 without a pause from
   `br_headset_connect()` until the call is over.
   This includes tasks that use floating point: they stay on the core where they first did so.
4. Keep Wi-Fi's power saving off during a call. The component turns it off at the start, but does not notice when your
   application turns it on again.
5. Put the headset in pairing mode. `br_headset_search(30)` looks for headsets, `br_headset_found()` lists them, and
   `br_headset_pair()` pairs with one and saves it. Up to four are kept: see `br_headset_saved()`, `br_headset_use()`
   and `br_headset_forget()`. Calls go to the chosen one. A search or pairing needs the radio like a call does, so only one runs at a time.
   Search for 30 seconds: 15 missed our test headset in 2 of 5 searches. Some headsets send no name, and speakers
   without a microphone are listed too. Always let the owner choose, never pair by name alone.
   The key is sealed with `.local/private_wrap.h` of the project that paired. An application needs the same file, and sets
   its folder with `BR_HEADSET_KEY_DIR` in CMake. The build makes the file. Never commit or share it, or the binaries.
6. Mind the license. AGPL-3.0 asks you to offer the source of your firmware to whoever gets it, or uses it over a network.

## What it costs

| | |
| --- | --- |
| Reserved bank | 64 KiB |
| Static memory of the four components | mostly 30 KB for samples, 8 KB for tables, 6 KB for your sound |
| Heap, from `br_headset_start()` | 20 KB for two tasks |
| Core 1 | all of it while connecting or talking |

## Beside a busy application

Both cores share the instruction cache. In an application with a display, a wake word and cloud speech, the radio loop
kept losing its code from it, and missed the start of 200 to 400 replies in a 15 s call. Three things changed that:

- During the first half second of sound the component looks up in the cache which of its code the call uses, and locks
  those lines there until the call ends: about 500 lines, 16 KB. It never takes more than half of the cache.
- All code between sending and listening is in internal RAM, and the driver's lock no longer goes through FreeRTOS there.
- A write to flash stops both cores for 20 ms or more. It now waits until the transmitter is off, and costs a few
  frames. If the radio's work is interrupted anyway, the call goes on, unless that happens eight times in a few seconds.

| Pretend headset, calls of 12 to 30 s | Late for a reply, per call | Frames confirmed the first time | Frames heard |
| --- | --- | --- | --- |
| Alone, with traffic | 0 | 87 to 96% | 92 to 97% |
| In that application, before | 200 to 400 | 79 to 93% | 92 to 98% |
| In that application, now | 0 to 10 | 94 to 99% | 94 to 99% |
| Also with traffic, a changing display and 25 ms stops of the core | 1 to 6 | 84 to 96% | 91 to 97% |

A 76 s call to a T10 also held in that application, with two spoken conversations with its cloud service. 99.5% of the
microphone frames arrived, and 94.9% of ours were confirmed the first time. Keep some sound in reserve: an echo without
one left the headset without sound for 1.6 s in total, which `play_missed` counts.

At the end of a call the component logs how many exchanges were late and how long the longest took. If the radio ended the
call, it logs why.

## What to expect

Measured beside Wi-Fi with traffic, with a pretend headset unless noted.

- Nothing calls again by itself. The end of a call says whether to: after `BR_HEADSET_END_PEER` the wearer hung
  up and wants no call, after `BR_HEADSET_END_GONE` the headset was switched off or put away, and after
  `BR_HEADSET_END_LOST` it went out of reach. `br_headset_connect_within(20)` keeps such an attempt short, since a
  search takes radio time from Wi-Fi. Leave growing pauses between attempts.
- Finding the headset takes a fraction of a second when its clock is known and has not changed, and up to 40 s
  otherwise. The component saves the clock after each call.
- Over 30 calls, up to 8 in a row without a restart. Free memory did not shrink from call to call.
- Two calls in a row with a T10 passed the wearer's voice back live. 99.7% of the microphone frames arrived, and the wearer
  said it sounded good. Sound started after 10.9 and 7.5 s, 4.4 s of which the headset took to open its audio.
- The T10 opened its sound 5.4 to 6.2 s after the hands-free part was ready, in six calls. With
  `br_headset_music(BR_HEADSET_MUSIC_OPEN)` it took 1.6 to 1.9 s, in seven. When the board only asked what the headset has
  (`BR_HEADSET_MUSIC_LOOK`), the sound never opened, in three tries.
- Double packets, ordinary ones and the original SCO link all carried sound both ways.
- A wrong key ended the attempt in 0.3 s. A headset that vanished was given up after 6 s.
- After a restart of the access point on another channel, the component refuses to call until the board restarts.
- A headset whose controller supports Secure Connections is refused.
