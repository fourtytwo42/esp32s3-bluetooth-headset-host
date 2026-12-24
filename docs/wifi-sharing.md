# Wi-Fi and Bluetooth in one project

This lab can keep an ESP-IDF Wi-Fi station connected while its software
Bluetooth Classic controller uses the same radio. **The sharing layer is
experimental.** Twenty headset calls have completed with Wi-Fi connected. One had no
static, and one carried speech that the listener understood. See the [call](bench.md#a-headset-call-with-wi-fi-connected) and the
[throughput measurements](bench.md#sharing-the-radio-with-wi-fi).

## Try it

```text
wifiset NETWORK PASSWORD
reset
wifiprepare
share 192.0.2.10
```

Run `python3 tools/wifi_peer.py` on the machine whose address you give to
`share`. Without an address the command only pings the gateway. For a headset,
use `wifiprepare` instead of `prepare` and then any headset command.

## How it works

The ESP32-S3 has one 2.4 GHz radio. For each Bluetooth exchange the radio task

1. makes the Wi-Fi MAC see a busy channel, so it starts no new frame
2. waits for a frame already in the air to end
3. retunes, transmits, listens
4. puts back every register it changed and frees the channel.

An HV3 call needs this every 3.75 ms. Wi-Fi gets the time between exchanges.
The access point does not know the board is away and relies on its retries.

## Add it to your project

1. Copy `components/esp_sdr`, `components/bt_br`, `components/sdr_os` and
   `third_party/esp-sdr`. Keep `third_party` beside `components`, or change
   the path in the component's `CMakeLists.txt`.
2. Take the settings in [sdkconfig.defaults](../sdkconfig.defaults). The
   240 MHz clock, the certification-test PHY library, PLL tracking off, and
   Wi-Fi and lwIP on core 0 matter most.
3. Leave the 64 KiB at `0x3fcd0000` free. `radio_guard.ld` checks the static
   image at link time.
4. Run the SDR from one task pinned to core 1. Keep your application, Wi-Fi
   and audio services on core 0.
5. Join Wi-Fi first with power saving off and a 20 MHz channel.
   [wifi_link.c](../components/lab_wifi/wifi_link.c) is a small example. An existing station
   works if you pass its channel's centre frequency.

```c
#include <esp_sdr/esp_sdr.h>
#include <esp_sdr/esp_sdr_share.h>
#include "sdr_os.h"

esp_wifi_set_ps(WIFI_PS_NONE);
esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20);
// ...connect, then find the channel's centre in MHz...

if (esp_sdr_share_begin(wifi_mhz)) return;   // returns holding the radio
// Set the filter, gain and transmitter as radio_start() in components/br_headset/src/headset_call.c does.
esp_sdr_fastlock_reset();
esp_sdr_fastlock_enable(1);
for (unsigned mhz = 2402; mhz <= 2480; mhz++) esp_sdr_set_freq(mhz);
esp_sdr_share_give();                         // Wi-Fi runs again

for (;;) {
    // Sleep until ESP_SDR_SHARE_GUARD_US before your retune.
    esp_sdr_share_take();
    sdr_busy_wait_us(ESP_SDR_SHARE_GUARD_US);
    // Retune, transmit, capture.
    esp_sdr_share_give();
}
```

Learning all 79 channels up front matters. A channel's first tune takes much
longer and would overrun a voice slot.

`cadence()` in [headset_call.c](../components/br_headset/src/headset_call.c) shows a complete encrypted
link that takes and gives the radio around each exchange. `connect_trial()`, and
`probe()` in [lab_trials.h](../components/br_headset/lab/lab_trials.h), show longer paging and inquiry bursts with gaps for Wi-Fi.

Wi-Fi on the other core can delay your transmit setup past its start time. The
send call then returns `-ETIME` and nothing goes out. Treat it as a missed
slot and retry the same data.

[channel_map.h](../components/br_headset/src/channel_map.h) drops Bluetooth channels that lose
voice, based on replies and not on the Wi-Fi channel. Our bench data did not
show that avoiding the Wi-Fi channel alone would be enough. It needs a peer
that supports adaptive hopping.

## Longer turns and holding

A call leaves Wi-Fi gaps of about 2 ms. The access point does not know when they are, so frames get lost. It
answers losses by slowing down. At 1 Mbit/s a frame no longer fits a gap, and the link can stay there for
seconds. `RAW RATES` in the log shows it: `1M` and `repeats` go up together.

`turns N hold` does three things about it:

1. Every N voice frames it leaves one out, which opens a gap of over 5 ms.
2. Outside those gaps it tells the access point that the station sleeps, with the power management flag of
   IEEE 802.11, so that frames are kept there. [wifi_hold.c](../components/lab_wifi/wifi_hold.c) sends the two frames.
3. The board's own frames wait for the gap too. Anything sent in between would tell the access point that the
   station is awake.

While frames still arrive at 802.11b rates, the gaps come every 8 frames.

The driver refuses that flag in `esp_wifi_80211_tx()`. The lab replaces the driver's check, by linking with
`--allow-multiple-definition`, with one that passes only these two frames to its own access point. It depends
on the ESP-IDF version.

Tried and dropped: announcing every 2 ms gap (the notices themselves take up to 4 ms and results were no
better), and refusing the 802.11b rates when joining (the access point turned the station away).

## Repeats in a short window

Some headsets accept a repeat only 1.25 ms after the frame, 240 us after their own reply
ends. That is too soon to read the reply first. The board prepares the repeat while the
first frame is on the air, copies the reply out of the radio's memory, sends the repeat
and reads the reply during it. A headset that already has the frame ignores the second.

This only works with the radio code in internal memory (the `linker.lf` files, about
24 KB). From flash it was often late, because Wi-Fi uses the flash cache too.

Each repeat costs radio time. Calls of 1601 frames to a computer's adapter on a link
weakened with `step 4`, with Wi-Fi traffic both ways. Averages. Conditions changed between
sets, so compare within a set only:

| Set | Repeats | Undamaged at the headset | Wi-Fi data received (24 kbit/s sent) |
|---|---|---|---|
| 4 calls each | none | 89.1% | 14 kbit/s |
| | every frame | 95.7% | 7 kbit/s |
| 3 calls each | none | 95.2% | 9 kbit/s |
| | riskiest fifth | 97.2% | 9 kbit/s |
| | every frame | 99.0% | 6 kbit/s |

With `turns 32 hold`, repeating every frame kept the access point at its slow speed in three
of four calls. Repeating the riskiest fifth did so in none of three, but gained only about
one point. `components/br_headset/src/repeat_risk.h` picks those frames from recent losses, by channel and
overall. It caught about a third of the damaged frames. These are few and short calls.

Does a headset use the second copy? It never says so. `second` damages the first copies on
purpose. A T10 played those beeps, so it does, though the listener heard more pops in them
than in beeps with one good first copy. In a blind comparison of one call with every frame
repeated and one with none, the same listener heard no difference. Calls with fewer
damaged frames sounded better, with 2 of about 640 in the best one. One headset, one
listener and single calls.

## Late frames

`esco,late 2` sends every second voice frame only in the retransmission window, 1.25 ms after
its reserved slots. The peer still gets every frame, and sends its own there too. Wi-Fi gets
3.3 ms in one piece instead of about 1.9, every 7.5 ms. The frame after a late one has to follow in
2.5 ms, so it is prepared while the late one is on the air. `late 2 hold` also announces each
long gap to the access point.

With a computer's adapter as the headset, calls of 21 s with conversation traffic lost no more sound
than without: 98.8 to 100% arrived undamaged. Wi-Fi gained little. Of 24 kbit/s sent, 0 to 12 arrived
with `late 2 hold`, 0 with `late 2` and 6 with neither. That is five calls, one and one. An access point at
1 Mbit/s hardly fits a frame into 3.3 ms either. Not tried on a real headset yet.

## Two frames in one packet

`esco,double` asks for 2-EV3 packets: 60 bytes at 2 Mbit/s every 12 slots, in place of 30 bytes at
1 Mbit/s every 6. The access code and header stay GFSK. The payload is pi/4-DQPSK, made and read in
software like the rest (`bt_edr.h`, `edr_rx.h`). The radio is then free for about 5.5 ms at a time,
and control messages fit between two packets, where they cost no sound. The headset has to list the
packet type. If it does not, or turns the request down, the call uses ordinary frames.

Measured with a computer's adapter as the headset, calls of 21 s, alternating, no repeats, Wi-Fi's own
frames not held back:

| | Ordinary | Double |
| --- | --- | --- |
| Download at full speed, 5 calls each | 1, 12, 77, 61, 17 kbit/s | 694, 661, 303, 636, 290 kbit/s |
| Conversation at 24 kbit/s, 5 calls each | 4 kept up, 1 fell to 6 kbit/s | 5 kept up |
| Sound that arrived undamaged | 99.4 to 99.9% | 99.0 to 100% |
| Microphone frames read whole | 95 to 99% | 92 to 99% |

With ordinary frames the access point often falls back to 1 Mbit/s and stays there, see above.
Whether a conversation keeps up then depends on the minute it is tried in. Announcing the gaps to the
access point (`double hold`) brought nothing more. 
The second exchange starts 2.5 ms after the first, if either side missed something. It carries the same
packet, and the peer sends its own again. In that time the board reads the reply, checks it and builds
the packet: about 2.3 ms with the vector instructions of the S3. A reply whose header was lost is read while the repeat
is on the air. A window of 6 slots would leave more time, but the bench peer agreed to one and then never
listened to its last two slots.

At a transmit step chosen to lose packets (4), with conversation traffic, three calls each, alternating:

| | Without repeats | With repeats |
| --- | --- | --- |
| Sound that arrived undamaged | 89.8, 91.6, 92.4% | 93.9, 94.3, 95.1% |
| Microphone frames read | 98.4 to 99.6% | 99.5 to 99.6% |

At full strength, three calls gave 99.9 to 100% and 99.7 to 99.8%. The replies of the conversation still came in time.

When Wi-Fi delays the receiver past the start of a reply, the sound can still be read: it begins 131 us
later and has its own CRC. In one call that saved 189 of 193 such packets. With this, and with channels
judged after half as many packets, six more calls read 97 to 99.7% of the microphone frames.

One T10 took double packets for a whole call of 21 s, with speech recorded and played back: 2.6% refused,
about 92% of its microphone frames read, before those two changes. The listener called it clear, with less
popping than ordinary frames. Wi-Fi carried nothing during that call. Free memory is the suspect: the
echo test left 1 to 3 KB at the worst moment. The table for double packets has since moved to memory that
only ordinary repeats use, which leaves 7 KB or more.
A second call with both changes read 97% of the microphone frames, 3.4% were refused, and all three replies
of the conversation came in time. The listener called it better again. A third call, the first with repeats, was choppy throughout. This headset opens its audio about 4 seconds after
the call is set up, but took longer this time. After 4.9 seconds without an answer the board used to try
other slots, and the headset answered there: in its retransmission window. None of the 748 repeats was
acknowledged, and 49% of the microphone frames arrived. The bench peer shows the same when the board is moved
by two slots on purpose (`shift 2`), three calls each, alternating: 50 to 53% of the microphone frames, no
acknowledged repeats and 96.9 to 98.4% of the sound, against 99.5 to 99.8% and 99.5 to 100% in the agreed slot. The
board now keeps the agreed slot. In the next call the headset
opened its audio after 4.9 seconds, in the agreed slot: 98.7% of the microphone frames arrived, 310 of 480
repeats were acknowledged, 151 microphone packets were saved by one, and all three replies of the conversation
came in time. The listener called it perfect. 108 transmissions missed their moment in that call.

On the bench every missed transmission was a repeat, never a first packet: 952 of 4,783 in a call of ten minutes
with a conversation over Wi-Fi. That call still delivered 99.7% of the sound undamaged and 99.9% of the
microphone frames, and all 62 replies were complete.

A repeat has to be ready about 2.4 ms after the first packet began. Two changes save the time: samples
already averaged are used again when no header was found, and when the peer refuses a packet, its reply is
read while the repeat is on the air. At transmit step 4, 1 to 3% of the repeats then went out late or not at all,
instead of 27 to 70%, and 97.4, 98.6 and 97.9% of the sound arrived undamaged (91.4 to 92.8% before).
A damaged microphone packet is only known after decoding it, so some repeats for those are still skipped.

## Calling a known headset

A headset that waits for a call listens for 11.25 ms every 1.28 s or 2.56 s, on one of 32 channels that its
clock selects. Without that clock a call is a search: half of the answered ones took more than about 3 s, and one 16 s.

The channel it answers on gives its clock to within 0.64 s. The board keeps that clock as a difference from the
access point's, which runs on while the board restarts (`br_clock_heard()`, `wifi_link_clock()`). The next call uses
every other turn for the predicted channel and its two neighbours. The other turns search as before, because a
headset that was switched off may have a new clock. After 5.3 s all turns do.

The link manager could ask for the clock offset instead. The bench adapter answers that with a value that
follows the board's clock, not the difference, so the board does not ask.

After 2.7 s without an answer Wi-Fi gets half of the radio, in turns of about 22 ms. The search goes on for 40 s.

| Bench peer, conversation over Wi-Fi | Result |
| --- | --- |
| Clock remembered, 14 calls | answered after 0.19 to 1.53 s, 13 of them within 0.29 s |
| Clock wrong, 4 calls | 0.3, 4.2, 10.5 and 18.2 s |
| Nobody there, 3 searches of 40 s | all 10 replies complete. One needed 3.0 s of buffer, the others up to 1.5 s |

The bench adapter's clock can jump by 20.48 s when it is reset. Use `keep` with `tools/bench_headset.py` for these tests.

A T10 took 17.4 s to connect with its clock unknown. It had answered after 9.8 s, but that
attempt did not lead to a connection. The next call, after a restart of the board, was answered after 0.10 s.

Such an answer now aims the pages that follow. With the first answer dropped on purpose (`lostfirst`), the bench peer
answered again after 1.29 s in 6 of 7 calls and after 2.57 s in the other. The T10 had taken 7.6 s.

## Limits

- Plan for a voice stream, not bulk transfers. Pause large downloads during a
  call.
- Inquiry can stall Wi-Fi traffic for over a second.
- Do not scan, change channel, roam or stop Wi-Fi while sharing. The driver
  does not follow a channel change by the access point.
- Only a station on a 20 MHz channel was tried, with one access point. SoftAP,
  ESP-NOW and Espressif's own Bluetooth stack are untested or unsupported here.
- It writes undocumented radio registers whose meaning was inferred from the
  ESP32-S3 ROM. Other chips and ESP-IDF versions need their own check.
- The transmitter and test-mode PHY calls are for bench use in a suitable RF
  environment. This is not a certified Bluetooth product.
- `wifiset` stores the password unencrypted in NVS.
- The code is under the [AGPL](../LICENSE). Check that it suits your project.
