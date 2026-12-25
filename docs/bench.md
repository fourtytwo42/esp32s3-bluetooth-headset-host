# Bench observations

One T10 headset was tested with the original ESP32-S3 development build.
The numbers describe short trials. Wi-Fi was off except where a section
says otherwise. They do not establish compatibility with other devices.

## A headset call with Wi-Fi connected

One `freshtalk` run on the T10, with a 64 kbit/s echo stream and pings over
Wi-Fi throughout.

| Measure | Result |
| --- | --- |
| Incoming HV3 | Started 3.9 s after the first outgoing frame. 2,430 of 5,601 intervals (43%) over 21 s. |
| First 1,200 voice intervals | 92% had the headset's access code. The Wi-Fi-off run had 88%. |
| Wi-Fi | No disconnection. 543 of 552 pings returned, 6 ms average, 101 ms slowest. Slowest echo 62 ms. |
| Late transmit slots | 7, each costing one exchange |
| Removal | Orderly |
| Listener | Heard three high and two low tones, all that were sent, with static |

Reception fell suddenly about 7 s after voice began. The received level
dropped while the noise level did not, so the path got worse. The cause of
that is unknown.

Two earlier attempts ended during setup because a single late transmit was
treated as fatal. Wi-Fi work on the other core probably delays the setup code.
Such an exchange is now skipped and tried again.

**The static is unexplained.** The headset sent `LMP_INCR_POWER_REQ` 7 times
in this call and 10 times in the earlier Wi-Fi-off one. The central answered
that it was at maximum power while at step 3 of its 0 to 8 range. It now moves
one step per request and stays within that range. HV3 has no error correction,
so a weak signal is a plausible cause.

### Second call: more power, and a band of bad channels

The next `freshtalk` run raised its power from step 3 to step 8. The headset
asked 13 times, so it still wanted more at the limit. The call completed with
2,942 of 5,601 intervals (53%), 13 late transmit slots and an orderly removal.
Wi-Fi did not disconnect and returned 555 of 564 pings, with 141 ms for the
slowest echo. No listener report was recorded for this run. The two runs can't
be compared for power alone, because the levels received from both the headset
and the access point were lower from the start of the second one.

Loss depended strongly on the channel in this run. These figures count traced
voice intervals that had an access code:

| Channels | 0-7 | 8-15 | 16-23 | 24-31 | 32-39 | 40-47 | 48-55 | 56-63 | 64-71 | 72-78 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Received | 92% | 88% | 90% | 77% | 62% | 32% | 9% | 13% | 47% | 73% |

The first call had no such pattern. Wi-Fi was centred on Bluetooth channel 60
in both. The missing intervals had little energy, which suggests a multipath
null more than interference, but neither is proven.

The central used to announce adaptive hopping with all 79 channels, which
avoids nothing. [channel_map.h](../components/br_headset/src/channel_map.h) now compares voice
replies per channel during the call. It drops channels that do clearly worse
than the better ones, keeps at least 24, and tries dropped ones again later.
In a replay of the recorded trace with a similar rule, the kept channels had
74 to 91% in the next stretch, against 57 to 60% for all channels. In the
steady part of the first call it dropped nothing. Look for `RAW MAP` lines, which list the reply
percentage of each window and every announced map.

### Third call: no static, one dropout per tone

This `freshtalk` run had 4,777 of 5,601 intervals (85%), at power step 8 after
14 requests. **The listener heard all five tones without static, each with a
short dropout near its middle.**

* No group of eight channels fell below 83% in the traced part, so this run
  says little about how much the channel selection helps. One change was made, 15 s in, and dropped four
  channels. Replies were 91, 89 and 91% in the next windows. The headset
  followed the switch.
* What removed the static is not separated. Power and reception both improved.
* 50 transmit slots were late, about 1%. Wi-Fi stayed connected and returned
  604 of 609 pings, 51 ms slowest, but one TCP echo took 7 s. Both are open.

The central gave up one voice frame every 128 frames, about half a second, to
poll for commands. Tones last 107 frames and start 267 frames apart. From the
start frame of this call, those polls fall 54 to 87 frames into each tone,
which seemed to fit the report until the fifth call below. The trace, which covers the three high tones, shows
them there. They now wait for silence, for at most 1,024 frames
(3.8 s).

In a host check of the encoder and decoder alone, a clean 1 kHz tone had 35 dB
between tone and noise. One dropped frame in 128 cut that to 20 dB, and 1%
random bit errors to 13 dB. The headset's own concealment is not modelled.

### Fourth call: static again, with a third of the band lost

`freshtalk` again, at power step 8 after 13 requests. **The listener reported
static.** 3,965 of 5,601 intervals arrived (71%).

* `polls_in_sound` was 0, so no control poll fell inside a tone.
* In the traced part, channels 0-31 delivered 1 to 35% and channels 32-78
  delivered 80 to 84%. After about 500 voice frames the central dropped 35
  channels. Replies went from 53% to 77 to 85% in the next three windows. The
  headset followed all four map changes in this call.
* Replies fell again to 54 to 60% before and during the two low tones.
* Only 5 transmit slots were late. All five had begun on time and then took
  too long to set up. This run is not comparable with the others on that
  point: the Wi-Fi peer was down by mistake, so there were pings (677 of 687)
  but no echo stream.

Across the third and fourth calls, static followed a poor link. We only see
replies from the headset, so what it receives is inferred.

The first tones came before the central had enough voice to judge channels. It
now also judges the 800 frames before voice, then every 200 voice frames
instead of 400. A replay of the four recorded traces through the real code
gives these figures for the first 1,800 voice frames:

| Call | All channels | Channels kept |
| --- | --- | --- |
| 1 | 92% | 92% |
| 2 | 58% | 81% |
| 3 | 88% | 88% |
| 4 | 75% | 85% |

Transmit setup also starts 40 us earlier while sharing with Wi-Fi.

### Fifth call: less static, and a dip that is not a missing frame

4,719 of 5,601 intervals arrived (84%), at power step 8 after 14 requests.
**The listener reported less static, and a drop in the middle of each tone.**

* The central did not find a bad band before voice, so the early choice had no
  effect. Five later maps left 36 to 71 channels in use.
* 4 transmit slots were late with the echo stream running, none inside a sound.
  The third call had 50. Wi-Fi stayed connected and returned 618 of 622 pings,
  but one TCP echo again took 7 s. That is unexplained.
* No control poll or late slot fell inside a tone. The trace shows no missing
  transmission in the three high tones, and no link loss that repeats every
  second or at the same place in each tone.
* An independent decoder gives a steady level through the generated tones.

So the polls that did fall inside tones in the third call do not explain the
dip, or not all of it. The leading idea is that the headset turns a steady tone
down as if it were noise. That is untested. The new `mix` command replaces the
tones with a steady tone, short beeps, a warble and an optional speech clip to
find out.

The first attempt with `mix` gave no result. The headset answered inquiry, and
then the console stayed silent until the capture ended after 75 s. No crash
message appeared, and later attempts got no answer from the headset. A stalled
call setup could stay silent that long, because the long trials allowed 10,000
exchanges at 15 ms. The cause is not confirmed. Setup now ends after 1,600
exchanges and prints a `RAW stall` line. Five working calls needed 430 to 705.

### Sixth call: speech understood, with static

`mix`, then `freshtalk`, with a private synthetic speech clip. **The listener
heard every part and correctly repeated four random digits that they had not
been told. All parts had some static.** This is one short clip and one
listener, on the outgoing direction only. Nobody has listened to the headset's
microphone audio.

* 4,019 of 5,601 intervals arrived (72%), at power step 8 after 14 requests.
  Reception was mostly 40 to 62% between 6.6 and 10 s, and 51 to 95% during
  the clip.
* The channel choice before voice worked for the first time on a headset: it
  dropped 24 channels. Five more changes followed, as the bad band moved.
* No control poll and one late transmit slot fell inside a sound.
* The listener did not mention the dip from earlier calls. They were not asked
  about it separately, so it is still open.
* Wi-Fi stayed connected and returned 555 of 569 pings. One TCP echo again
  took 7 s.

The headset asks for more power in every call and the central is at its own
limit, step 8 of 17. The vendor table lists that step as -4 dBm. A weak
outgoing signal is the leading explanation for the static that remains.

The cap is now step 12, listed as +3 dBm. At the time, calls started at step 3 and went up
only when the headset asks. Inquiry, paging and the other trials are unchanged.
Output power has not been measured. Check the radio rules that apply to you
before using these steps.

### Seventh call: more power did not remove the static

`mix` again, with new digits. The first attempt ended as a stalled setup with
service control ready. Many payloads in it failed their CRC although their
headers were good. The second attempt completed at step 12, after 14 requests.
**The listener could not say that the static was better**, so weak power alone
does not explain it. No digits were reported.

Only 1,464 of 5,601 intervals arrived (26%). They fell from about 65% to 1 to
18% at 7 s and stayed there. The listener still heard sound. The first call
had such a fall too. Replies from the headset are therefore a poor guide to
what it hears. In five of the seven traced calls the headset's level or reply
rate fell between 6.5 and 7.5 s after voice began, with unchanged noise. That
is unexplained.

### A bench peer that counts wrong bits

A headset can't say which bits reached it. [`tools/air_peer.py`](../tools/air_peer.py)
turns a spare Linux Bluetooth adapter into a peer that can. The board pairs
with it, encrypts, and sends a known pattern in every HV3 frame. The key is
never stored, so a saved headset stays saved.

```
sudo python3 tools/air_peer.py 60 result.json 12     # on Linux, first
prepare                                              # on the board. Or wifiprepare
air <adapter address> 12                             # a fixed step, or 0 to alternate
```

Share of frames that arrived with every bit right. One 21 s call per column,
about 1,100 frames per cell, one adapter in one room:

| Step | Wi-Fi off | Wi-Fi with traffic |
| --- | --- | --- |
| 3 | 91.0% | 62.9% |
| 6 | 98.3% | 97.6% |
| 8 | 99.6% | 99.7% |
| 10 | 99.8% | 99.6% |
| 12 | 100% | 100% |

Two more calls at step 12 with Wi-Fi traffic delivered 11,195 of 11,198 frames.
The adapter's RSSI reading rose about 30 dB from step 3 to 12, close to the
28 dB in the vendor table. Absolute output is still unmeasured.

After `mix`, `air` sends the test sounds as CVSD and the peer records what the
adapter's own decoder makes of them (name a `.pcm` file). At step 12 the 1 kHz
tone was level, with 34 dB SNR and silence between sounds, with Wi-Fi off and
on. At step 3 with Wi-Fi the median was 18 dB and the worst 50 ms was 5 dB:
the crackle that listeners described. So:

- The encoder, whitening, encryption and hopping are right.
- The dip that listeners heard in steady tones is not in the signal sent.
- Weak signal at the receiver is enough to cause static.

Calls used to start at step 3 and go up one step per request from the headset.
During voice it can ask only in a control slot, about twice a second. **The
seventh call may therefore have spent much of its time at low steps**, so it
does not show that power makes no difference. Calls now start at the cap, and
`RAW POWER` lists each change. The next section has the first headset call.

The other direction is weaker. In those two calls 90% and 79% of the peer's
frames arrived, and 85% and 75% of those had no wrong bit.

The peer also exposed a setup fault: it asked for our features before it
accepted the connection, and the board hung up. The board now answers.
One Wi-Fi call failed while encryption started. That is unexplained.

A Realtek 8922A adapter needs its firmware loaded. Linux 6.8 does not know the
chip and leaves it nearly deaf.

### Eighth call: full power throughout, static differs per ear

`mix` with Wi-Fi traffic, at step 12 from the first frame. The listener still
heard static, **less in the left ear than in the right**. The board sends one
mono stream, so the difference arises after transmission. That points to
reception at the earbuds. The headset asked for more power seven times.

3,117 of 5,601 intervals arrived (56%). In the first 7 s, 20 to 31% of the
listening windows held a burst from another transmitter, at about twice the
headset's level. A window with a burst gave a voice frame 19% of the time, a
window without one 51%. The bursts then stopped and replies rose to about 90%.

Calls to the bench peer show the same bursts, in episodes of 3 to 5 s that
filled up to half of the windows, **also with the board's Wi-Fi off and the
headset not in use**. The source is unknown. A smaller, constant share repeats
about every 100 ms, which fits access point beacons. At step 12 the peer still
received every frame through such an episode, so bursts may only cause static
where the signal is weak. Whether they do so in the headset is untested.

### Ninth call: few bursts, no static

The same firmware and sounds, again at step 12 with Wi-Fi traffic. The one
intended change: the USB receiver of a 2.4 GHz wireless headset, plugged into
the computer beside the board, was removed and that headset was off. **The
listener reported no static.** The first attempt did not find the headset. The
second completed.

| | Eighth call | Ninth call |
| --- | --- | --- |
| Windows with a foreign burst, first 7 s | 20 to 31% | 3 to 7% |
| Voice frames from the headset | 3,117 of 5,601 | 4,003 of 5,601 |
| Listener | static, differs per ear | no static |

**The receiver is not shown to be the source.** A later call to the bench peer,
with it still unplugged, had bursts in 44 and 41% of the windows in its first
2 s. The bursts come in episodes, so this may have been a quiet moment. What
the two calls support is that static goes with bursts, from one call each way.
The headset still asked for more power eight times, so the margin is thin.
**Keep other 2.4 GHz transmitters away from the board while testing.** A
finished product has to cope with them. HV3 cannot resend a damaged frame.

### Choosing quiet channels before the audio

The channel map used to look at missing replies only. While a headset is still
starting, those mislead: the eighth call settled on channels 54 to 78, where
bursts filled about a quarter of the windows, and left 0 to 19, which had few.

The board now also measures each channel after the reply has ended, from the
first exchange of a `talk` or `air` run. It drops channels with clearly more
bursts than the quietest eighth, before the voice link opens and again during
the call. Bursts alone never leave fewer than 32 channels. `RAW SCAN` shows
what it heard while connecting.

Eight recorded headset calls, replayed through the old and the new rule. The
recordings only cover channels that were in use, so read this as a guide:

| Call log | Bursts on kept channels, old | New |
| --- | --- | --- |
| Second | 9% | 9% |
| Third | 7% | 5% |
| Fourth | 12% | 11% |
| Fifth | 7% | 4% |
| Sixth | 8% | 6% |
| Seventh | 17% | 8% |
| Eighth | 23% | 21% |
| Ninth | 4% | 5% |

It can't help when an episode covers every channel or starts after the map was
chosen. Two calls to the bench peer with Wi-Fi traffic still delivered 99.9%
and, at step 12, 100% of the frames. Few bursts occurred while connecting, so
the first map kept all 79 channels.

### Tenth call: quiet channels, receiver back in, sounded good

`mix` with Wi-Fi traffic at step 12, the USB receiver plugged in again. Seven
earlier attempts found no headset. It connected on the next try, after it was
placed closer. **The listener said it sounded good** and reported no static.
They were not asked for the digits.

This was a noisy call. Between the voice link opening and the first inbound
voice, 3 to 4% of the windows on channels 0 to 19 held a burst, and 18 to 29% on the
rest. The board left the upper half of the band before the sounds began. After
that 11 to 20% of the windows still held a burst, against 20 to 31% in the
eighth call. The scan while connecting covered 188 exchanges with 9 bursts and
kept all 79 channels, so the later check, on silent voice slots, did the work.

It is one call, and the headset was also placed again, so the gain is not
separated from position. The microphone direction stayed poor: 2,962 of 5,601
frames arrived (53%).

### Microphone direction: filter the channel, follow a delayed capture

Two causes of lost replies were found with the bench peer.

**The reply decoder had almost no channel filter.** It added 2 of the 16
samples in each symbol, so noise and transmitters several MHz away reached
every decision. `components/br_headset/src/filtered_rx.h` averages groups of four samples, then
applies a five-tap filter. In the host test, a signal 3 MHz away and three
times stronger leaves the plain decoder with 0 of 145 packets and the filtered
one with all 145, without a wrong bit.

On the robot, both decoders read the same captures in two calls with 11 to 34%
of the windows disturbed by other transmitters. Shares are of captured windows:

| Decoder | Header valid | Every bit right |
| --- | --- | --- |
| Plain | 84%, 90% | 63%, 73% |
| Filtered | 95%, 98% | 86%, 91% |

**Wi-Fi delays about a quarter to a third of the captures by over 4 us.** The reply then
starts earlier in the capture. The search now follows the measured delay, 20 us
either side, and every reply was within 2 us of the expected time. The short
search also keeps the decoder at 0.38 ms. An earlier version at 0.67 ms made
about 1% of the transmissions late.

Voice frames that arrived from the bench peer, final version, step 12:

| Call | Arrived | Transmissions late |
| --- | --- | --- |
| Wi-Fi traffic | 5,437 of 5,601 (97%) | 1 |
| Wi-Fi traffic | 5,432 of 5,601 (97%) | 0 |
| Wi-Fi off | 5,531 of 5,601 (99%) | 0 |

Two calls earlier the same day, with Wi-Fi traffic and the plain decoder,
brought 87 and 85%. About 1% of the replies are still lost because
Wi-Fi delayed the capture by more than 56 us. Frames with every bit right are
89% of those sent with Wi-Fi traffic and 95% without.

Only voice slots use the filter. Other slots leave too little time before the
next transmission, so connecting is unchanged.

### Eleventh call: filtered microphone direction, 82% arrived

`mix` with Wi-Fi traffic at step 12, the USB receiver plugged in. The listener
said it sounded good. **4,582 of 5,601 voice frames arrived (82%)**, against
2,962 (53%) in the tenth call. In the first 8 s, 17 to 35% of the windows held
a burst. Of the voice windows there, 88% brought a frame without a burst and
49% with one. The channel map left the upper half of the band during the call,
and later stretches reached 90%.

The received level rose and fell between about 7 and 1,670, as speech does. The
lab does not record it, so **intelligible microphone speech is not shown yet**.
Nine transmissions were late. The two calls also differ in signal strength, so
the gain is not all due to the filter.

One attempt just before dropped as encryption started. The cause is unknown.

### Echo test: is the microphone intelligible?

Levels cannot show whether speech can be understood. `echo` before a two-way
trial lets the wearer judge. One beep, 4 s to speak, two beeps, then those 4 s
come back, twice per call. `components/br_headset/src/echo.h` keeps the speech in RAM at one byte
per sample. It is never logged, stored or sent anywhere but the headset, and it
is wiped when the command returns. Playback is limited to about -12 dBFS.

The bench peer can speak: name a second .pcm file for `tools/air_peer.py`. Two
calls with Wi-Fi traffic at step 12, speaking a private clip:

| Call | Recorded frames that arrived, round 1 and 2 | Late transmissions |
| --- | --- | --- |
| First | 1,033 and 974 of 1,067 | 1 |
| Second | 1,033 and 1,023 of 1,067 | 8 |

Each second of the reply, as recorded by the peer, was matched against the
clip. The correlation was 0.64 to 0.98, at the same place in the clip within
8 ms. A first version decoded the CVSD bits again for playback and made 76
transmissions late.

### Twelfth call: first echo through a headset, heavy static

`echo` with Wi-Fi traffic at step 12, after one attempt that found no headset.
**The listener heard their own voice, full of static.** 4,216 of 5,601 frames
arrived (75%), and 736 and 759 of the 1,067 recorded ones (69 and 71%).

For 3 to 4 s of the first round, a signal 2.5 or more times stronger than the
headset covered the start of its reply in up to 87% of the odd frames, and in
about 7% of the even ones. It came every 7.5 ms, across the channels in use,
and accounts for 60% of the lost frames in the trace. The microphone level was
5 to 10 times higher in part of that time. HV3 has no error check, so a reply
damaged after its header is played as noise.

The first guess was the link between the two earbuds. The next call ruled that
out as the explanation. The tenth call had a similar strong signal every second
frame, later in the reply.

Changes since, none tried with a headset yet:

- The decoder counts uncertain bits: close to the threshold, or far too
  strong. In a bench peer call, frames with none had 1 wrong bit in 4,545
  frames. Those with 32 to 63 averaged 22 wrong bits of 240.
- The sound of a frame with 32 or more is dropped. In a simulation, CVSD speech
  with fewer errors than that was closer to the original than a filled gap.
- The echo test fills gaps by repeating the last pitch period (`components/br_headset/src/conceal.h`).
- The trace records when a strong burst starts and stops, and its offset from
  the tuned channel, to identify the source.

Six echo calls with the bench peer still had 1 to 34 late transmissions. The
peer lost up to 5% of the sound in its own recording, so those calls show that
the speech comes back, not how good it is.

### Thirteenth call: one earbud, still static, and a wide-open input filter

The same `echo` trial with the other earbud shut in its case. **Still full of
static**: 4,188 of 5,601 frames arrived (75%), and 584 of those were dropped as
damaged. The strong signal was there again, every 7.5 ms, about 64 us long. It
appeared in about 83% of the windows it could reach, whatever the tuned
channel, at an offset spread evenly over 16 MHz. That fits a strong
transmitter on far channels folding into the 16 MS/s capture.

Several bench peer calls without the headset show the same rhythm. Bluetooth
Low Energy uses 7.5 ms as its shortest interval, and a receiver for a wireless
mouse or keyboard is plugged in close by. It is the likely source, not a proven
one.

**The lab had set the analog receive filter to its widest.** `filters` before
`air` changes the setting every 64 voice frames within a call. Three calls with
Wi-Fi traffic, added up:

| Filter code | Windows with a burst | Voice frames with every bit right |
| --- | --- | --- |
| 0, widest, used until now | 15.2% | 85.3% |
| 8 | 11.4% | 90.4% |
| 16 | 9.8% | 92.5% |
| 24 | 9.3% | 93.4% |
| 32 | 6.9% | 96.3% |
| 48 | 5.9% | 95.2% |
| 63, narrowest, now the default | 4.8% | 96.0% |

Two pattern calls with the new default had 27 and 17 damaged frames, against 88
and 273 in two earlier ones. Two to five percent of the replies are still lost
because Wi-Fi delays the capture too long. The fourteenth call was the first
with the narrow filter.

### Finding and paging a headset beside Wi-Fi

The next headset trials never opened a voice link. Fifteen of the eighteen pages
did not lead to a connection. Searches found the headset 2 times in 16. In the three
links that did start, 3 to 11% of the exchanges were answered. The wide and
the narrow filter failed alike.

| Cause | Change |
| --- | --- |
| A pause for Wi-Fi every 80 ms divides 1.28 s and 2.56 s, the intervals at which peers listen. A pause over one 11.25 ms window covered them all. | A pause every 86.25 ms. |
| One ID per slot pair takes 20 ms for a train of 16 channels, longer than a window. | After a search, page the channel the peer's clock predicts, every 2.5 ms, and its two neighbours. |
| A trial gave up after one 10 s search. | Up to four searches, each with its own page. |
| Only voice slots used the channel filter. | Search, paging and setup use it too. |
| Setup gave up after 1.5 s without progress, or 1.2 s of waiting for the codec answer. | Up to 6 s without a reply, and 9 s for the codec. |

With `headset` as its last argument, `tools/air_peer.py` can be found by a
search and listens only for 11.25 ms at a time. `airfind` searches for it, then
calls. `answers` before `airfind` pages for 15 s without connecting and logs
each answer. All with the bench peer:

- Without Wi-Fi it answered 855 of 12,000 pages, on the predicted channel.
- With Wi-Fi and the 80 ms pauses it answered none of 9,008. With the new
  pauses it answered in each of three runs.
- Full calls with Wi-Fi: 5 of 11 aimed pages connected before the change of
  rhythm, and 1 of 5 sweeps. Afterwards 4 of 4 connected at the first page.
- `compare` runs both decoders on the same captures. In setup the filter read
  a reply in 209 of 271 exchanges, the plain
  decoder in 171, all of them among the 209.

Searching is still slow: 1 to 9 replies from all devices nearby in 10 s. This
peer is strong and close.

### Fourteenth call: connected at the first page, much less static

The `echo` trial with both earbuds and Wi-Fi, with the changes above and the
narrow receive filter. The third search found the headset and the first page
connected. The wearer heard their voice with a bit of reverb or echo and some static, "nowhere near as
much as it did". 4,955 of 5,601 frames arrived (88%), against 75% in both
earlier echo calls. 472 of them were dropped as damaged. In the first
recording 71% of the frames were kept.

### Keeping the intact part of a frame

A frame was used whole or not at all. The traces of the last two calls show what
was lost in the first recording of 1,067 frames each:

| | Thirteenth | Fourteenth |
| --- | --- | --- |
| Used | 589 | 753 |
| Access code read, header damaged | 278 | 33 |
| Access code not found | 135 | 145 |
| Too many uncertain bits | 65 | 136 |

In the thirteenth call the 64 us bursts mostly hit the header, and the sound
after it was intact. The lab now reads more of these frames:

- **No header.** Type, clock and key are known in a voice slot, so the payload
  is decoded anyway.
- **No access code.** Replies start within 0.25 us of the running average in 97%
  of the slots. The payload is read from there. The peer's known frequency
  offset sets the threshold.
- **Late capture.** Wi-Fi sometimes delays the capture past the access code. The
  sound starts 126 us later and is usually still there.
- **Damage.** Uncertain bits are counted for each of the 30 samples. Only
  damaged samples are replaced, by repeating the last pitch period through the
  CVSD state. Without a header or an access code, a frame with 8 or more damaged
  samples is not trusted: a fifth of its remaining bits were wrong.

On a speech clip with the loss patterns of the two calls, this replaced 16 and
17% of the samples, where 34 and 29% of the frames were lost before. The log spectral
distance to the clean decode fell from 3.7 and 2.4 dB to 1.9 dB.

Decoding took too long between two transmissions: 748 of them left late in one
call. It now runs on the other core, and 0 to 13 left late in the calls since.

Results with the bench peer, Wi-Fi on:

- Late captures: 454 of 470 read in the first three pattern calls.
- Before late captures were read, 277 to 517 of 5,601 frames were lost in a
  call. In the last eight calls it was 80 to 154.
- In frames without a header or an access code, 1.0% of the kept bits were wrong
  in the last two pattern calls.
- The last three echo calls returned the peer's speech with a match of 90 to 100%
  in most eighths of a second. Three calls just before, with the same firmware, were
  clearly worse. The reason is not known.

### Links that ended when encryption started

One headset call and one bench call stopped right after the peer accepted the
start of encryption. The baseband acknowledgement of our request had been lost.
The reply arrived while the request still counted as undelivered, and the lab
hung up. LMP_accepted for the pending request now counts as its acknowledgement.
Other early messages wait to be sent again. A host test
reproduces the drop with the old code. The eight bench calls since all
connected.

### Fifteenth call: better again, and clipped speech

The `echo` trial with both earbuds, Wi-Fi and the changes of the last two
sections. The first search found the headset and the first page connected. The
wearer: "sounds a lot better than before but it still has static and a slight
reverb".

- 5,227 whole frames were received and 5,187 of them used. With 182 partly read
  frames, 96% of the 5,601 were usable.
- In the first recording 970 of 1,067 frames were clean, against 753 before.
- 8 transmissions were late, 4 of them inside a sound.

A recording made with the same headset on the wearer's phone had no reverb.

The echo test cut every sample off at -12 dBFS before storing it. Speech in this
call reached a mean of 5,400 over 300 ms. At that level, a simulation with a
speech clip cut off 18% of the samples above the noise floor. The spectral
distance to the clean decode rose from 2.7 to 5.3 dB. Turning the clip down to
the same limit gave 2.2 dB.

The recording now keeps its full range and is turned down as a whole when it is
played, so its loudest 1% of frames sets the level. Nothing is played louder than
before. `RAW ECHO` prints the gain in 1/4096.

Two bench calls with speech at the wearer's level played at a gain of 0.29 to
0.33. One matched the spoken clip at 87% or more in most eighths of a second,
like the control call at the old level. The other had several windows between 43 and 75%.

### Sixteenth call: the reverb is gone, some static is left

The same `echo` trial with the recording turned down instead of clipped. The
wearer: "reverb is gone, still has some static". That was the only firmware change, so
clipping is the likely cause of the reverb.

- The first recording was played at a gain of 0.41. 950 of its 1,067 frames were clean.
- The radio was worse than in the call before: 4,528 of 5,601 frames arrived
  whole and 910 were lost, most of them in the second half when the signal faded.
  No speech was detected in the second recording.
- The headset's frames were only about 2.5 times as strong as the noise.

A simulation of the whole path with this call's loss pattern put most of the
added damage on replaced samples. CVSD, used twice in this trial, also adds
some noise on a perfect link.

### The receive gain was too low

Every headset call used gain index 40. With the bench peer, damage followed the
ratio of signal to noise, and at 40 the receiver's own noise still counted.
`gains` compares settings within one call. Six calls with Wi-Fi, 64 frames at a
time:

| Gain | Frames that arrived | With uncertain bits | Samples replaced |
| --- | --- | --- | --- |
| 40 | 94.4% | 16.2% | 2.2% |
| 44 | 95.5% | 15.9% | 2.1% |
| 48 | 96.7% | 5.3% | 0.5% |
| 52 | 96.4% | 5.1% | 0.7% |
| 56 | 96.5% | 5.7% | 0.5% |
| 60 | 96.5% | 5.2% | 0.7% |
| 64 | 96.0% | 8.6% | 0.9% |

In three earlier calls the receiver overloaded at 72.

The gain now follows the level of the peer's voice frames, from 40 up to 60
(`components/br_headset/src/rx_gain.h`). `fixgain` keeps the old behaviour. In three alternating pairs of
calls the bench peer settled at 52 each time, and 1,900 samples of whole frames were
replaced against 3,070 with `fixgain`. Unnoticed wrong bits in whole frames were higher
in each of the three calls with automatic gain, 1,881 to 2,529 against 1,411 to 1,790. The
comparison within calls does not show that: 48 to 60 had about as many as 44, or
fewer. Its count for 40 is not usable, because that group also holds the start of the call.

### Seventeenth call: a cleaner signal, still popping

The `echo` trial with automatic gain, which settled at 60. The wearer: "still has some
static, it's popping". 5,102 of 5,601 frames arrived whole. In the first
recording 851 of 1,067 frames had no uncertain bit, against 606 in the call before
and 714 in the one before that. Another 86 had no access code. 2 transmissions were late.

### Which direction pops?

A headset does not report what it misses. `echo,replay` plays the first recording
twice. Faults at the same places both times are in the recording. Those that move
arise on the way back. With the bench peer the two plays were bit-identical in
most 20 ms windows, and differed in 3 to about 14 places.

**The robot was almost out of time in every frame.** Of 3.75 ms, 2.9 ms were gone on
average before the next frame was ready, and up to 3.7 ms. Each late frame is a gap in the
playback. `RAW PACE` and `RAW LATE` show the timing.

- The cipher now takes four clocks at a time. It gives the same
  stream as the old one for 20,000 random packets and passes the specification's
  examples. Frames are ready 0.35 ms sooner.
- With that time, transmit setup starts 110 us earlier beside Wi-Fi.
- 3 to 63 frames per call left late in the ten bench calls before. In the five calls with both
  changes it was 0, 1, 1, 2 and 0, one of them inside a sound.
- Incoming losses varied as before, 29 to 168 frames per call. Two of the five calls lost more than any
  of the thirteen before them, 103 and 168. Wi-Fi traffic was slow in both. The cause is not known.

The headset calls had only 2 to 8 late frames, so this is not likely to be
all of the popping.

### Eighteenth call: the pops arise on the way to the headset

`echo,replay` with the faster frames. One attempt before it did not connect. The
wearer heard pops at different places in the two plays, and one in
the first beep, which the board makes itself. No transmission was late inside a sound.
The trace shows no skipped frame during that beep. So the headset missed or garbled frames that
were sent on time.

### Nineteenth call: how often does the headset hear us?

A headset sends its HV3 frames whether or not it heard ours, but answers a POLL only if it
did. `hear` sends one POLL after every two voice frames, at transmit steps 12, 10 and 8.
Nobody listened to this call.

| | Polls | Answered | Voice slots | Replied |
| --- | --- | --- | --- | --- |
| Headset, step 12 | 928 | 88.6% | 1,742 | 93.9% |
| Headset, step 10 | 942 | 87.3% | 1,770 | 94.1% |
| Headset, step 8 | 930 | 87.7% | 1,743 | 93.9% |
| Bench peer, all steps | 2,800 | 93.7% | 5,295 | 99.4% |

- **More transmit power would not help** at this distance. Four steps down changed nothing measurable.
- The bench peer also leaves about 6% of the polls unanswered, while 99.7% of the voice
  frames reach it. The reason is not known, so the rates are not a loss rate.
- Relative to its voice replies, the headset answered 93.5% and the bench peer 94.3%. Its
  extra loss is therefore small, in the order of 1%, and uncertain. 1% is already about
  three frames per second, and HV3 cannot repeat any of them. Damage to the payload alone does not show here.

An eSCO link repeats lost packets. The EV3 trials below ended within seconds,
before the headset opens its audio, so they do not show that it fails.

### eSCO with retransmission, bench peer

`esco` before `air`, `echo` or `freshtalk` uses 30-byte EV3 frames every 3.75 ms, with a
four-slot retransmission window. The board repeats a frame that was not acknowledged, once,
in the third even slot. `once` leaves the repeats out.

Frames of a known pattern that reached the bench peer undamaged, in calls of about 5,600 frames:

| Link | Wi-Fi off | Wi-Fi with traffic |
| --- | --- | --- |
| HV3 | 99.6%, 99.7% | 99.0%, 99.2% |
| EV3, no repeats | 99.9%, 99.8% | 99.1%, 99.2% |
| EV3 with repeats | 99.9%, 100.0% | 99.5%, 99.8% |

With Wi-Fi off the EV3 calls lost 3 and 1 frames and the HV3 calls had 18 and 15 missing.
The Wi-Fi figures for repeats come from a later build that sent more of them in time.
These are a few calls each at close range, so take the small differences as indicative.
A two-way speech call with Wi-Fi traffic played back correctly.

Three things had to be right:

- **The window is the peer's choice.** The board asked for four slots and the peer accepted, but its
  adapter reported two, and repeats in the third even slot were useless. Linux accepts such a call
  without asking for retransmission. `tools/air_peer.py` now defers the call and accepts it itself,
  which gives four. That holds only for the test pattern. With decoded audio the window stays at two.
- **A new channel map can take effect early.** The peer acknowledged a map that was due
  300 ms later and used it for eSCO frames at once, while its control packets waited. Between the
  two, only channels in both maps worked: about 40 of 64 frames were lost per change. The board now
  sends a repeat on the other map's channel, and follows the peer after three misses in a row.
- **A repeat leaves little time.** It ends 2.9 ms into a 3.75 ms period. The payload is prepared before
  the reply arrives, and the next frame before the repeat goes out if time allows. With Wi-Fi traffic
  72 to 82% of the repeats went out in time, against 16 to 18% before. Up to 11 frames per call were skipped.

The board does not yet listen for the peer's own repeats, so incoming voice gains nothing.

### Twentieth call: first two-way eSCO audio on the T10

`esco,echo,freshtalk` with Wi-Fi traffic. The headset opened its audio 2.4 s after the link and
4,816 of 5,601 incoming frames had a valid header. The wearer heard the echo with some
popping, and thought there was less of it than with HV3. That is one opinion about one call.

Two attempts were needed to get there:

- The headset answers a request for a four-slot window with a counter-offer of two. The board used to
  hang up. It now asks for four once more, and then takes the offer. The T10 refused both times.
  **With two slots there is no time for repeats**, so this call had none.
- Before its audio opened, the headset answered nothing at all when control polls came two slots after
  the audio slot, which is inside its window. The link timed out after 6 s. Four slots after it,
  129 of 218 were answered. This probably also explains the silent EV3 trials below, which were too short.

EV3 replies acknowledge each frame, so for the first time they show what the headset missed. It refused
203 of the 4,817 frames that we have an answer for, **4.2%, about eleven per second**. In the
first 9 s of audio the refusals sat on part of the band:

| Channels | Answers | Refused |
| --- | --- | --- |
| 0 to 39 | 1,412 | 3.0% |
| 40 to 63 | 231 | 26% |
| 64 to 71 | 133 | 11% |
| 72 to 78 | 267 | 0% |

Its own replies came back about equally well from all of these. Choosing channels by
replies, as the board did with HV3, cannot see this. The map did leave the bad part, but only
after several seconds.

Control polls were the other loss. With its audio open the headset answered about 4 of 44 at the later
slot. Each took two voice frames, and 28 of them fell inside sounds. Since that call the board:

- counts a refused frame against its channel at once, like a burst of interference
- no longer polls when a few replies are missing, and spaces out its attempts
- sends a control message in place of one voice frame, and moves to other slots if the headset
  does not answer there. The bench peer answered 82 of 86.

**No headset has tried these three changes.**

Before its audio opens, the headset answers about ten polls in a row and then
misses about six, every 60 ms. This happens on all channels, with Wi-Fi on or
off. It looks like the headset's own schedule and is not a measure of loss.

## Sharing the radio with Wi-Fi

**No headset took part in these runs.** The board joined a 2.4 GHz network
on channel 11. The radio task then sent one identity packet and listened for
one reply slot every 3.75 ms, on changing Bluetooth channels, which is the
HV3 schedule. Each cell comes from one 3 s run with default options.

| Load | Wi-Fi alone | Shared |
| --- | --- | --- |
| Ping replies, average | 61 of 61, 3 ms | 60 of 60, 2 ms |
| TCP download | 5.5 Mbit/s | 0.39 Mbit/s |
| TCP upload | 4.2 Mbit/s | 0.51 Mbit/s |
| 64 kbit/s each way, slowest echo | 63 kbit/s each way, 21 ms | 63 kbit/s each way, 41 ms |

Wi-Fi never disconnected. All 3,200 shared slots ran on time without a radio
error. A second configuration with 802.11b rates and frame aggregation
allowed did worse on the echo load in its single run, at 22 kbit/s down and a
221 ms slowest echo. Results vary between runs.

During a 10 s inquiry, which gives Wi-Fi 20 ms after every 60 ms, 87 of 95
pings returned and the slowest echo took 1.6 s. **Expect voice services to
stall while the board searches for a headset.**

Two ways of holding Wi-Fi off were compared without retuning the radio, for
1.13 ms in every 3.75 ms and 2 s per run.

| Method | Download | Upload | Samples captured while held |
| --- | --- | --- | --- |
| None | 13.0 Mbit/s | 11.2 Mbit/s | Valid |
| Forced busy channel | 11.1 Mbit/s | 10.8 Mbit/s | Valid |
| Coexistence arbiter, Bluetooth grant | 0.6 Mbit/s | 1.1 Mbit/s | Constant, unusable |

The driver uses the busy channel. Retuning costs far more throughput than
waiting does. Frames that the access point sends while the board is away are
lost, and it may respond by lowering its rate. That explanation is untested.

## Two-way HV3 audio on the T10

**The headset opens its audio path seconds after it accepts the link.**
Earlier trials stopped after 2.4 s or less and played their tones at 1.3
to 2.0 s, so they ended before the headset sent or played anything.
Wi-Fi was off in every run below. Distance was about one foot.

| Trial | Result |
| --- | --- |
| `freshlong`, first trace | 1,014 HV3 sent over 3.8 s. 515 NULL replies, no HV3. |
| `freshlong`, 2,560 frames | First inbound HV3 at 4.37 s, 518 in total, all in the agreed slot. None at the two other even slots. |
| `scotalk` | First inbound HV3 at 6.06 s. 4,417 of 5,601 intervals (79%) over 21 s. Orderly removal. |

Runs of four equal CVSD bits numbered 94 in the 518 frames. Wrongly
decrypted random bits would give about 15,000. In the 21 s trial the mean
decoded microphone level stayed between 1 and 25 for ten seconds and then
rose to between 89 and 151 for the last three. The listener reported
hearing two sets of two beeps through the headset, with crackle. The gateway sent
three high beeps and then two low ones, so one was missed. Nobody has
judged speech intelligibility yet.

Three faults in the central also ended connections early:

* `LMP_INCR_POWER_REQ` during the feature exchange was treated as an error.
* Twelve missed replies (45 ms) ended the link. The limit is now 1.5 s.
* One late transmit slot ended the call. It now costs one frame.

Before its audio opens, the headset answers only about half the windows
and can repeat a DH1 that the voice schedule has no room to acknowledge.
Some pages and inquiries still time out. `scolong` prints a private
per-window trace that includes hop channels. Publish only its tables.

## What worked before the long trials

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

## Short trials without voice

These results predate the finding above. Their zero voice counts do not
show a transport failure.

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
  [the earlier probe](https://github.com/fourtytwo42/esp32s3-bluetooth-headset-host/tree/21911ffa0fcdf10a5734376000abf76902bbfc2f)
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

### Range and volume

The SCO commands in these runs used RF step 3 within a 0–8 limit. Other
commands stay at step 0. A direct SCO reconnect uses RX gain index 40.
Discovery alternates gains and uses the matched FHS signal level to
avoid always dropping to index 20. These are radio settings only.

At about one foot the initial step-0 attempts missed the headset.
With the new settings a saved-key trial completed, with 347 NULLs,
one DH1 and no HV3 in 640 voice windows. Some attempts still timed out.
The listener heard the connect and disconnect prompts only. The central
requests detachment at the end of a successful diagnostic.

In a separate off-ear run the headset reported 14/15. The gateway queued
15, then 14 after both tone bursts. It also allowed two seconds after
service readiness before the simulated call. The 640 outbound frames
yielded 371 NULL, three DM1 and one DH1. None carried HV3. After both
bursts, 47 passive windows across the three possible response phases
yielded no access-code match. The listener heard only prompts.

### HV2 comparison

The optional `hv2` trial offers a four-slot interval and 20 CVSD bytes
with rate 2/3 forward error correction. Host tests injected and corrected
one bit error in each of 640 encrypted synthetic frames. The T10 advertised
HV2, authenticated and completed the simulated call setup twice. Both
requests used offset 0. Both returned LMP_NOT_ACCEPTED with
[status 0x20](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/architecture%2C-mixing%2C-and-conventions/controller-error-codes.html).
This indicates an unsupported parameter without identifying which one.
Neither attempt reached voice transmission. The `hv2 supported` field
reports the advertised feature, not the negotiation result.

For reproducible reports include the board, ESP-IDF revision, headset,
transport, control counts and voice counters. Omit addresses, private keys,
flash images, raw speech and unrelated serial logs.
