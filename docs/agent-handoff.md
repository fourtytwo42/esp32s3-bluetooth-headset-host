# Engineering handover · Direct Bluetooth audio

Take over development of this ESP32-S3 software Bluetooth Classic central.
The product goal is **direct pairing with most common Bluetooth speakers,
earbuds and headsets using the existing hardware, while Wi-Fi stays usable**.
Build a portable controller and a reproducible standalone example. The
first test headset is a generic T10. A fix specific to that headset would
leave the main goal unfinished.

> **Update.** The missing T10 audio was a slow start, not a transport
> fault. The headset sends HV3 four to six seconds after accepting the
> link. See [bench notes](bench.md#two-way-hv3-audio-on-the-t10). Use
> `scotalk`, `freshtalk` or `repairtalk` for the two-way check. The
> "First engineering task" below is complete. Open work is static
> on weak links, late transmit slots, intelligible speech, connection reliability, EV3 and
> A2DP. Twenty calls have completed with Wi-Fi connected, four
> without static. Static follows the quality of the radio link. See
> [Wi-Fi and Bluetooth](wifi-sharing.md). Statements below that Wi-Fi is
> disabled describe the earlier trials.

## Define success by device capabilities

| Peer | Required behavior |
| --- | --- |
| Headset, earbuds or speakerphone with a hands-free microphone | Play received speech through the peer and capture the peer microphone. Verify each direction independently and in a conversation. |
| Playback-only speaker or headphones | Send audio to the peer and leave the host microphone available. Clearly label the selected input. |
| Device advertising multiple audio services | Discover services, choose the appropriate transport, and handle transitions from playback to conversation and back. |
| Unsupported or unavailable peer | Report the specific reason and recover the local audio route automatically. Preserve other bonds and network connectivity. |

For conversation the host takes the Audio Gateway role in
[HFP](https://www.bluetooth.com/specifications/specs/hands-free-profile/).
For playback implement the Source role in
[A2DP](https://www.bluetooth.com/specifications/specs/advanced-audio-distribution-profile/),
including SDP discovery, AVDTP signaling, baseline SBC encoding, stream
timing, backpressure and recovery. A2DP alone gives no microphone return.
Measure sustainable ACL throughput before selecting media parameters.
Keep HFP, A2DP and any separate LE Audio implementation distinct. Use
advertised capabilities and the actual negotiation outcome. Record
unsupported modes rather than guessing from a marketing name or Bluetooth
version. This lab has experimental HFP control. A2DP is future work.

## Start here

1. Read `README.md`, `docs/bench.md`, `NOTICE.md` and the license. Inspect
   the current branch, diff and recent commits. The last radio code tested
   for this handover was `7eb4ae72685d446e62bb26e75aadc28bfed9d8ab`.
   Later work may supersede these results. Preserve unrelated edits.
2. Use an ESP-IDF release/v6.1 environment with TinyCrypt available. Run
   the commands below from the lab root. Check the actual test output.
   Without IDF_PATH the script skips the security-dependent suite.

   ```sh
   git status --short --branch
   git log -5 --oneline
   idf.py --version
   bash test.sh
   idf.py build
   # Optional on Linux with compatible libbtbb-dev, see README
   BTBB_CHECK=1 bash test.sh
   ```

3. Trace one complete session in source. Work on the live path. The
   simulator and radio do not exercise every function in common.

| Area | Entry points |
| --- | --- |
| Console, discovery and live radio loop | `components/br_headset/src/headset_call.c` functions `connect_trial`, `cadence`. Trials and `probe` in `components/br_headset/lab/lab_trials.h` |
| Interface for applications | `components/br_headset/include/br_headset.h`, `examples/starter` |
| Paging, clock, link control | `components/br_headset/src/central.c`, `components/br_headset/src/link_setup.h` |
| RF timing, GFSK, header and payload coding | `components/esp_sdr/`, `components/bt_br/`, `components/br_headset/src/scheduled_rx.h` |
| Authentication, bond persistence and encrypted ACL | `components/br_headset/src/ssp.c`, `components/br_headset/src/auth_link.h`, `components/br_headset/src/bond_store.c`, `components/br_headset/src/secure_acl.h` |
| SDP, L2CAP, RFCOMM, call indicators and AT commands | `components/br_headset/src/headset_sdp.c`, `components/br_headset/src/headset_rf.c`, `components/br_headset/src/hfp_ag.c` |
| Voice negotiation and live payloads | `components/br_headset/src/headset_sco.h` including `sco_setup`, `sco_generate`, `sco_level`, and `components/br_headset/src/cvsd.c` |
| Offline checks and audio buffers | `tests/ssp_test.c`, `tests/loopback.c`, `tests/btbb_reference.c`, `tests/hfp_test.c`, `components/br_headset/src/voice_pcm.c` |

## Evidence from the T10

The development board completed discovery, paging, SSP, two-way
authentication, encryption, SDP, RFCOMM, HFP control and explicit CVSD
selection. It has accepted SCO and eSCO setup. **No verified incoming
microphone frames or audible test tones** have been established. The
headset's connection announcements are generated locally. The diagnostic
intentionally detaches at the end. A disconnect prompt alone does not
identify a link failure.

The following are separate runs, all with Wi-Fi disabled. See
[bench notes](bench.md) for context and prior implementation references.

| Experiment | Observation |
| --- | --- |
| Single-POLL HV3 startup | First voice attempt at 16 half-slot ticks. 589 consecutive outbound frames after one interruption. No incoming HV3. |
| All-channel adaptive hopping | The peer acknowledged the switch. 465 valid headers in 734 post-switch exchanges. During 640 voice attempts, 408 NULL and one DH1. |
| Six-slot EV3 | Control remained responsive. No replies to 24 audio polls or 96 EV3 transmissions in the AFH trial. Since then `esco` carried two-way audio on the headset in a full call. Repeats work with the bench peer only, because this headset insists on a two-slot window. |
| Roughly one foot, saved bond, HV3 | Intermittent connection. In one full run, 347 NULL and one DH1 across 640 outbound windows. Only prompts were heard. |
| Speaker gain and delayed call | Peer reported 14/15. The host queued 15 and later 14. Of 640 windows, 371 returned NULL, three DM1 and one DH1. Zero voice frames. No matching access code in 47 passive windows spread over three phases. |
| Four-slot HV2 | Advertised by the T10. Both offset-zero attempts returned LMP rejection 0x20 before any voice transmission. This does not identify which parameter failed. |

Do not equate missing replies with decoded NULL packets. A valid NULL
has a header and no body. Missing or invalid headers require separate
counts. A transmitted frame count measures local progress. It cannot
prove peer playback. HV3 lacks a payload CRC. For EV3 require valid CRC.
The optional libbtbb test matched 5,760 synthetic headers and 11,520
basic-hop selections. It cannot establish over-the-air timing or codec
interoperability. Synthetic HV2 corrected one injected error in each of
640 frames. That test cannot establish peer support.

## First engineering task

Build a reproducible test that distinguishes a scheduling error, receiver
miss, control-state mismatch and missing peer transmission. There is no
confirmed root cause yet. Start with a small change and a falsifiable
prediction before requesting another pairing window.

1. Add a bounded, preallocated event buffer around SCO acceptance, the
   first 32 voice exchanges, control interruptions and teardown. Dump it
   after the timing-critical loop. Capture relative ticks, PDU classes,
   negotiated interval, offset, initialization flag, LT_ADDR, requested
   and measured TX/RX times, hop channel, access-code and header results,
   packet type, ARQN/SEQN, payload length and validation status. Retain
   aggregate levels only. Exclude addresses, keys, raw audio and private
   payloads.
2. Test the actual scheduler with a deterministic replay independent of
   its production alignment helpers. Cover acceptance on retries, primary
   versus assigned addresses, clock rollovers, the first acknowledgment,
   the AFH switch instant, control traffic during voice, and missed slots.
   Check actual TX start and RX arming against expected air time. In the
   current HV3 trial one tick is 312.5 microseconds, an interval is six
   slots or 3.75 ms, and a frame carries 30 CVSD bytes. Look for a
   divergence between the negotiated timeline and actual RF activity.
3. Cross-tabulate payload-window energy against **the same window's**
   sync, header type and validity. Prior counters aggregate them separately.
   This can tell whether longer signals coincide with undecodable frames,
   valid control data or unrelated energy. Check the ESP target slicer
   against the host decoder with generated noisy, offset and clipped
   signals. Preserve header, address, authentication and CRC checks.
4. If timing is sound, compare the HFP indicator sequence and negotiated
   settings with a known interoperable gateway or reference source. Test
   one variable per run. Complete EV3 retransmission and acknowledgment
   handling before calling that path interoperable. Check CVSD bit order,
   sample rate and gain independently of the matching local decoder.
   Repeating a volume increase or the same three-position sweep alone
   is unlikely to resolve this.
5. Pursue a separate playback milestone through A2DP even if the T10
   microphone remains unresolved. Keep everything device-agnostic.
   Replace single-token identification and single-peer storage through
   a deliberate migration when adding multi-device support. Do not choose
   or overwrite peers based on name or device class alone.

Useful comparisons include the Bluetooth Core
[Baseband](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/br-edr-controller/baseband-specification.html)
and [Link Manager](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/br-edr-controller/link-manager-protocol-specification.html)
specifications, [BTstack](https://github.com/bluekitchen/btstack),
[Bumble](https://github.com/google/bumble), [RootCanal](https://github.com/google/rootcanal)
and [libbtbb](https://github.com/greatscottgadgets/libbtbb). Distinguish
host profile code and simulated controllers from actual RF implementations.
Respect upstream licensing.

## Bench operation

Use only an authorized test peer and a board-specific recovery procedure.
The generic image uses a 4 MB layout. Never apply a generic full flash to
a provisioned product. Preserve the installation's private wrapping key.
The current lab stores one sealed bond and implements legacy SSP Just
Works. It declines Secure Connections-only peers. Preserve those checks.

After each reset use `prepare` followed by one operation. The public
console prompt is `headset>`. Use the saved bond first. Choose one row.

| Operation | When to use it |
| --- | --- |
| `resume` | Check authenticated control only. |
| `scotest` | Direct bonded HV3 test. |
| `scofresh` | Rediscover the saved peer for a clock estimate before HV3. |
| `voice` or `calltest` | Compare voice-assistant and simulated call paths. Check which transport actually negotiated. |
| `hv2` | Bonded four-slot diagnostic if investigating the earlier rejection. |
| `pair 240404 T10` | First bond only, if the intended peer actually advertises that name and class. |
| `repair 240404 T10` | Explicitly renew that same headset's bond after verified key loss. |

Reset between operations. A timeout alone does not establish a lost
bond. Coordinate pairing only once the board and console are ready.
Keep the headset off ears for experimental audio. Use the existing quiet
tones and leave maximum-gain commands alone. The RF step and receive gain
index control the radio, not speaker volume. Keep the watchdogs and
the step 12 cap, which the bench owner approved.

For every trial record the source commit, board, distance, negotiated
profile, connection steps, transport counters, listener report and Wi-Fi
state. Look for `encryption stage=6`, `hfp=5`, `selected=1` when codec
negotiation is enabled, then `active=1`, `tx`, `rx`, packet types, timing,
loss and orderly teardown. Report missing evidence explicitly.

## Completion criteria

Demonstrate real playback, responsive microphone levels during a controlled
test and intelligible speech in both directions. Verify reboot, reconnect,
out-of-range recovery, local fallback and concurrent Wi-Fi on the final
host. Track a compatibility matrix across brands, speaker-only devices,
headsets, earbuds and speakerphones. Record tested and untested profiles
separately. One working T10 cannot establish broad compatibility.

Keep this repository portable. Commit source, tests and anonymized
findings only. Exclude product code, board-specific adapters, private
keys, binaries, device identifiers, credentials, dumps and raw logs.
