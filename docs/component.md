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
    br_headset_play(reply, count);          // mono, 16 bits, 8 kHz
    count = br_headset_record(speech, 160); // the microphone stays live during replies
}
br_headset_disconnect();
```

[example.c](../main/example.c) is a complete application. It replaces the lab's console trials when
`CONFIG_BR_HEADSET_LAB` is off:

```sh
idf.py -B build-example -D SDKCONFIG=build-example/sdkconfig \
  -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.example" build
```

## Steps

1. Copy `components/br_headset`, `bt_br`, `esp_sdr` and `sdr_os`. `lab_wifi` is only for the lab.
2. Take over the options of `sdkconfig.defaults` for the clock, the PHY and the task cores. The 64 KiB at
   `0x3fcd0000` have to stay free. A linker check fails if they are not.
3. Keep everything of yours on core 0. A task of the component holds core 1 without a pause from
   `br_headset_connect()` until the call is over.
4. Save a headset with the lab's `pair` command first. The component does not pair, and cannot choose between headsets yet.
   Its key is sealed with `.local/private_wrap.h` of the project that paired. An application needs the same file, and sets
   its folder with `BR_HEADSET_KEY_DIR` in CMake.

## What it costs

| | |
| --- | --- |
| Reserved bank | 64 KiB |
| Static memory of the four components | mostly 30 KB for samples, 8 KB for tables, 4 KB for your sound |
| Heap, from `br_headset_start()` | 21 KB for two tasks |
| Core 1 | all of it while connecting or talking |

## What to expect

Measured beside Wi-Fi with traffic, with a pretend headset unless noted.

- Finding the headset takes a fraction of a second when its clock is known and has not changed, and up to 40 s
  otherwise. The component saves the clock after each call.
- Over 30 calls, up to 8 in a row without a restart. Free memory did not shrink from call to call.
- Two calls in a row with a T10 passed the wearer's voice back live. 99.7% of the microphone frames arrived, and the wearer
  said it sounded good. Sound started after 10.9 and 7.5 s, 4.4 s of which the headset took to open its audio.
- Double packets, ordinary ones and the original SCO link all carried sound both ways.
- A wrong key ended the attempt in 0.3 s. A headset that vanished was given up after 6 s.
- After a restart of the access point on another channel, the component refuses to call until the board restarts.
- A headset whose controller supports Secure Connections is refused.
