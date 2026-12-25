# Bluetooth headsets on the ESP32-S3

Use an ordinary Bluetooth headset, microphone included, with an ESP32-S3.
Espressif supports only Bluetooth LE on this chip, and most headsets need
Bluetooth Classic for calls. This project runs the Classic side in software
on the chip's own radio. The board acts as the host, like a phone: it finds
the headset, pairs with it and opens a two-way voice call, while Wi-Fi stays
connected. No extra hardware, phone or PC is needed.

As far as we know, it is the first open project to make calls through
ordinary Bluetooth headsets from an ESP32-S3, with pairing, encryption and
Wi-Fi running. If you know of an earlier one, please open an issue. It
stands on [yu1745/esp32s3-classic-bt](https://github.com/yu1745/esp32s3-classic-bt),
which brought Bluetooth Classic to this chip, and on
[NoModem](https://github.com/jonathanmuller/NoModem).

> **Experimental.** It drives the radio through undocumented hardware
> interfaces. It is not qualified by the Bluetooth SIG or certified for radio
> compliance. Use your own equipment where you are allowed to transmit. Keep
> the headset off your ears while testing tones.

## What works

| | |
| --- | --- |
| Find, pair, reconnect | Search lists headsets by name. Up to four are saved. Links are encrypted. |
| Voice | Both ways. The microphone stays live while the headset plays. |
| Sound quality | 16 kHz wideband (mSBC) where the headset supports it, 8 kHz (CVSD) otherwise |
| Buttons and taps | Your application learns what the headset sends: play, next, hang up, assistant, volume |
| Kinds of session | A phone call, a voice assistant, or plain sound. This decides what the buttons send |
| Wi-Fi | Stays connected during a call, at reduced speed |
| Use in an application | A component with one header, tried in a voice assistant with a display and a wake word |

Tried with **two real headsets**: a T10, and one pair of true wireless
earbuds. A PC adapter also stood in for
[many other kinds](docs/pretend-headsets.md). In two calls with the T10
beside Wi-Fi traffic, 99.7% of the microphone frames arrived. Reports about
other headsets are very welcome.

**Limits**

- Sound travels over the call channel (Hands-Free Profile). A music
  connection (A2DP) and remote control (AVRCP) can be open beside it, for
  the buttons and a faster start, but carry no music. Speakers without a
  microphone, keyboards and controllers do not work.
- ESP32-S3 only. A call takes all of core 1 and a reserved 64 KiB of
  internal memory. See [what it costs](docs/component.md#what-it-costs).
- Headsets whose controller supports Secure Connections are refused.
- Connecting takes from a few seconds to 40 seconds.
- Weak signal and other 2.4 GHz traffic cause pops.

## Try it

You need a dual-core ESP32-S3 board with at least 4 MB of flash, ESP-IDF
release/v6.1, and a headset. **Flashing replaces the bootloader, partition
table and application of the board.** Use a spare one, or back it up first.

```sh
cd examples/starter
idf.py menuconfig      # Headset starter: your Wi-Fi network, and the button if it isn't BOOT
idf.py -p PORT flash monitor
```

Put the headset in pairing mode and press the board's button. It pairs, beeps, and then plays your own voice back. The
[starter's page](examples/starter/README.md) has the details and what to do if it doesn't work.

The starter compiles but has not been tried on a board yet. The component it uses has made calls on real hardware.
Please open an issue and say how it went for you.

## Use it in your project

Add this to `main/idf_component.yml`:

```yaml
dependencies:
  br_headset:
    git: https://github.com/fourtytwo42/esp32s3-bluetooth-headset-host.git
    path: components/br_headset
    version: v0.2.0
```

```c
br_headset_start();
br_headset_connect();                       // the saved headset
// once br_headset_status() says BR_HEADSET_TALKING:
br_headset_play(reply, count);
count = br_headset_record(speech, 160);
```

[Buttons and taps](docs/buttons.md) shows how a tap can start your assistant.
[Use it in your project](docs/component.md) lists the settings and the cost. [Connect it to your app](docs/your-app.md)
shows how to join it to an app that already has sound, such as a voice assistant.

## More to read

- [Wi-Fi and Bluetooth](docs/wifi-sharing.md): how the two share one radio.
- [Bench notes](docs/bench.md): every measurement, including what failed.
- [Pretend headsets](docs/pretend-headsets.md): a spare adapter imitates many kinds of device.
- [Engineering handover](docs/agent-handoff.md): open questions and next tests.

## Build and test

Use a dual-core ESP32-S3 development board with at least 4 MB of flash,
native USB Serial/JTAG, and a working recovery path. The target runs at
240 MHz. The radio driver reserves a single 64 KiB internal memory bank.
Use ESP-IDF release/v6.1 with its TinyCrypt sources available.

From an activated ESP-IDF environment, run

```sh
bash test.sh
idf.py build
```

For an independent offline check on Linux with ESP-IDF active and
`libbtbb-dev` installed, run `BTBB_CHECK=1 bash test.sh`. This optional
test uses three additional exported symbols available in Ubuntu's
2018.12.R1 package. The firmware has no libbtbb dependency. See the
[reference comparisons](docs/bench.md#independent-controller-checks).

For a container build on Linux, run

```sh
docker run --rm --network none -v "$PWD:/project" -w /project \
  espressif/idf:release-v6.1 bash -ec 'bash test.sh && idf.py build'
```

The host tests need Bash and a C11 compiler. Without `IDF_PATH`, the
script runs the baseband, codec, link and HFP tests and reports the
skipped TinyCrypt-dependent suite. Building alone never starts the radio.
The first configure creates an installation-specific key in
`.local/private_wrap.h`. Keep that file and all binaries private.

## Lab console

The lab build tests one step at a time and prints what the radio did.

This example uses experimental PHY access. Use owned equipment in an
appropriate RF test environment. Check the [partition layout](partitions.csv)
before flashing. A full flash replaces the board's bootloader, partition
table and application. Use a dedicated board and back it up first.

```sh
idf.py -p /dev/ttyACM0 flash monitor
```

Substitute the native USB serial port for your system. At the
`headset>` prompt, enter one command per line. Each boot allows one
bounded operation after `prepare`. Put the intended headset in pairing
mode immediately before the pair command. For example, a T10 advertising
class 0x240404 uses

```text
prepare
pair 240404 T10
```

The example arguments are supplied at the console. Use your headset's
actual six-digit hexadecimal class and complete advertised name.
The current parser accepts a single name token up to 26 bytes.

| Command | Purpose |
| --- | --- |
| `version` | Identify this console build |
| `reset` | Restart before another trial |
| `prepare` | Run local checks and initialize the radio with Wi-Fi off |
| `wifiset SSID PASSWORD` | Save the first Wi-Fi network in plain NVS. Refuses to replace one. No spaces. The console shows what you type. |
| `wifiprepare [OPTIONS]` | Like `prepare`, but joins Wi-Fi first and shares the radio. Options add 1 to refuse 802.11b rates and 2 to turn off frame aggregation. The default is 3. |
| `share [HOST]` | Measure Wi-Fi with and without voice-timed radio use. No headset needed. Run `tools/wifi_peer.py` on HOST for the data tests. |
| `wifiload HOST MODE` | Start Wi-Fi traffic before a headset command. 0 pings, 1 adds download, 2 upload, 3 a 64 kbit/s echo, 4 a conversation: speech up and replies down. |
| `turns N [aim] [hold]` | Type before a call. Leaves out one voice frame in N (8 to 2000) to give Wi-Fi a longer turn. `aim` waits for a beacon. `hold` asks the access point to keep its frames until then. See [Wi-Fi sharing](docs/wifi-sharing.md#longer-turns-and-holding). |
| `hold HOST` | Try holding without a headset, against `tools/wifi_peer.py` on HOST. |
| `inquire` | Count discovery replies without connecting |
| `headset CLASS NAME` | Exercise setup before saving a first bond, without committing one |
| `pair CLASS NAME` | Authenticate and store the first matching peer |
| `resume` | Call the stored peer directly for up to 40 s and attempt encrypted HFP control. It does not have to be discoverable. |
| `refresh` | Refresh the stored peer's clock through discovery |
| `repair CLASS NAME` | Re-pair only the saved headset after fresh authentication |
| `repairtone CLASS NAME` | Same-peer repair plus one simulated SCO call test in that session. Keep the headset off your ears. |
| `voice` | Request a short voice test on the bonded link. Keep the headset off your ears. |
| `calltest` | Repeat the bonded test with simulated outgoing call indicators. No number is dialed. Keep the headset off your ears. |
| `scotest` | Use the same simulated session on a bonded HV3-capable headset, with eSCO disabled. Keep the headset off your ears. |
| `hv2` | Request HV2 with 20-byte CVSD frames every 2.5 ms on a bonded headset that supports it. No gain request. Keep the headset off your ears. |
| `scofresh` | Refresh the saved peer's clock via inquiry before `scotest`. Requires a discoverable peer. Keep the headset off your ears. |
| `scolong` | Longer HV3 trial with a private per-window trace. Keep the headset off your ears. |
| `scotalk` | Direct call as in `resume`, then about 21 s of two-way HV3 with tones and microphone levels. Keep the headset off your ears. |
| `freshlong`, `freshtalk` | The same two trials after refreshing the saved peer's clock through inquiry. |
| `mix` | Type before a two-way trial. Replaces its tones with a steady tone, short beeps, a warble and your own clip, if `components/br_headset/lab/voice_clip.raw` existed at build time (16-bit little-endian mono at 8 kHz, up to 10 s). |
| `echo` | Type before a two-way trial. One beep, speak for 4 s, two beeps, then the headset plays your own voice back. Twice per call. The speech stays in RAM and is wiped when the call ends. |
| `replay` | Type after `echo` to hear one recording twice. Faults at the same places both times are in the recording. Those that move arise on the way back. |
| `filters` | Type before `air` to compare receive filter settings within one call. |
| `gains` | The same for receive gain settings. |
| `esco` | Type before `freshtalk`, `echo` or `air` to use eSCO, which checks each frame and repeats lost ones. Follow it with `once` to leave out the repeats, with `short` to ask for a two-slot window, with `always` to repeat every frame in such a window, or with `second` to learn whether the headset uses repeats there: it plays two groups of three beeps, and the second group depends on the second copies. Normally only the riskiest fifth is repeated there while Wi-Fi is on. |
| `double [hold [us]]` | Type after `esco` to send two frames of sound in each packet, at 2 Mbit/s, if the headset can. See [docs/wifi-sharing.md](docs/wifi-sharing.md). |
| `late N [hold [us]]` | Type after `esco` to send every Nth voice frame late for the sake of Wi-Fi. See [docs/wifi-sharing.md](docs/wifi-sharing.md). |
| `edges` | Type before `scotalk` to hear three beeps that start and stop abruptly, then three that fade in and out. Tells clicks in the sound from faults on the link. |
| `hear` | Type before `freshtalk` to count how often the headset answers a POLL, by channel and at three transmit steps. It answers only when it heard one, so this shows the direction a headset does not report. |
| `fixgain` | Keep the receive gain of the setup for the whole call. Normally it follows the level of the voice frames. |
| `bench ADDRESS [KEY]` | Use a [pretend headset](docs/pretend-headsets.md) until the next restart. Leaves the saved headset alone. |
| `pattern`, `brief` | Type before `freshtalk` to send known bits, and to end the call after 6 s of audio. |
| `clock N` | Type before a call to a test peer: the clock an earlier call printed as `RAW PEER clock=`. The saved headset's is kept in flash. |
| `pace ON PERIOD` | Type before a call to change how the radio is shared while the peer does not answer, in units of 312.5 us. |
| `minutes N` | Type before a call to make it last 1 to 10 minutes. |
| `step N` | Fix the transmit step, to imitate distance. Low steps lose frames and the lowest do not connect. |
| `lostid` | Test only. Forces the case where the peer misses the end of a page answer. |
| `lostfirst` | Test only. Drops the first page answer, as if the peer had not heard what follows it. |
| `airfind <address> <step>` | Like `air`, after searching for the peer as for a headset. |
| `compare`, `answers`, `sweep`, `wide` | Type before a trial. Count what the plain decoder reads too, record page answers without connecting, page without the clock a search found, or connect with the widest receive filter. |
| `repairtalk CLASS NAME` | Same-peer repair followed by the two-way trial. |
| `scomax` | Off-ear test only. Requests maximum HFP speaker gain during one bonded SCO test. |
| `freshmax` | Off-ear test only. Refresh the saved peer's clock before `scomax`. |
| `repairmax CLASS NAME` | Off-ear test only. Same-peer repair followed by the maximum gain trial. |

**Remove the headset before any audio trial.** Only the three explicit
maximum gain commands request level 15. They require remote volume support
and an actual gain report from the headset. The gateway queues the prior
gain again after the tones. A dropped link may leave the headset at
maximum. Check its volume before wearing it again. The two `queued`
counters describe local requests. They cannot confirm the physical level.
The generated PCM and microphone gain are unchanged.

Look for `stored=1` on pairing. Then use `reset`, `prepare`, `resume`.
The useful control milestones are `encryption stage=6` and `hfp=5`.
All audio tests request CVSD when the headset negotiates codecs. Look for
`selected=1` in that case. The test stops if the selection is unconfirmed.
The simulated call tests negotiate adaptive hopping with all 79 channels
when supported. Look for `ack=1`, `switched=1` and valid post-switch
replies on the `afh_peer` line. The two-way tests then drop channels that
lose voice. The `RAW MAP` lines show the effect. The SCO test begins with one acknowledgment
poll. The `continuous` count measures outgoing frame scheduling.
In all tests, `active=1` only means setup was accepted. Check the voice
`rx` count and CRC results separately. The test can emit short tones and
reports aggregate input levels. It does not record speech.

## Security and scope

The experimental implementation targets legacy BR/EDR SSP Just Works with
P-192 and full-size link encryption. It declines peers whose controller supports Secure
Connections. Just Works provides no user-verified identity check. Pair in
a controlled setting. The single stored peer record is sealed using
AES-CCM in NVS. The firmware contains its wrapping key, so this design
does not protect against full flash extraction. Losing the local key
prevents a rebuild from reading the previous record.

## Source map

- [Application interface](components/br_headset/include/br_headset.h) and a [starter](examples/starter) that uses it.
- [Scheduler](components/br_headset/src/headset_call.c) coordinates timed radio exchanges. [Trials](components/br_headset/lab/lab_trials.h) are the console commands.
- [Baseband](components/bt_br) and [SDR](components/esp_sdr) handle packet and radio operations.
- [Link setup](components/br_headset/src/link_setup.h), [pairing](components/br_headset/src/ssp.c) and [bond storage](components/br_headset/src/bond_store.c) manage session state.
- [SDP](components/br_headset/src/headset_sdp.c), [RFCOMM](components/br_headset/src/headset_rf.c) and [HFP](components/br_headset/src/hfp_ag.c) implement the control path.
- [Radio sharing](components/esp_sdr/include/esp_sdr/esp_sdr_share.h) and the [Wi-Fi station](components/lab_wifi/wifi_link.c) let Wi-Fi run beside the controller.
- [Voice transport](components/br_headset/src/headset_sco.h) and [CVSD](components/br_headset/src/cvsd.c) implement the experimental voice path.

Based on [yu1745/esp32s3-classic-bt](https://github.com/yu1745/esp32s3-classic-bt/tree/74aadb3938120017b07fa8630664fa48ef27ea7b).
See [NOTICE](NOTICE.md) for component provenance and [LICENSE](LICENSE)
for the GNU Affero General Public License.
