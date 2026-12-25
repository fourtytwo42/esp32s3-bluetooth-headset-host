# Connect it to your app

This guide joins an application that already plays and records sound to a headset. A voice assistant is the example: it
has a microphone, a speaker, a wake word and a cloud service. Run the [starter](../examples/starter) first. It shows that
your board and headset work, and its `main.c` has pairing, calling and calling again.

There are two places to change: where your app sends sound to the speaker, and where it reads the microphone.

## Sending sound

`br_headset_play()` takes 16-bit mono samples and returns at once with the number it took. It holds 128 ms. Send the rest
a little later:

```c
#include "br_headset.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// False when the headset is not there: play the rest on your speaker.
bool headset_play(const int16_t *pcm,size_t count){
    while(count){
        struct br_headset_status s;
        br_headset_status(&s);
        if(s.state!=BR_HEADSET_TALKING)return false;
        const size_t took=br_headset_play(pcm,count);
        pcm+=took;
        count-=took;
        if(count)vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
}
```

- **Match the rate.** `br_headset_status.rate` is 16000 or 8000 and is known once the state is `BR_HEADSET_TALKING`. It can
  differ from call to call. When you reduce the rate, use a filter that removes what the lower rate can't carry.
  Leaving samples out without one sounds harsh.
- **Start each reply with about 60 ms of silence.** It is a reserve for moments when your task runs late. Without it
  each delay is a gap. `play_missed` counts the samples the headset had to do without.
- **Turn the level down.** A headset is much closer to the ear than a speaker. We play at half of full scale at most.
- **To stop a reply at once**, call `br_headset_play_clear()`. Otherwise up to 128 ms are still played.

## Reading the microphone

`br_headset_record()` returns at once with what has arrived. Ask every 10 to 20 ms. It keeps at least 64 ms and
throws away what you don't fetch in time, which `record_lost` counts.

```c
size_t microphone(int16_t *pcm,size_t count){
    struct br_headset_status s;
    br_headset_status(&s);
    if(s.state==BR_HEADSET_TALKING)return br_headset_record(pcm,count);
    return 0;   // read your built-in microphone here
}
```

- **Empty it first** when you start to listen after a pause, or you get old sound.
- **People can interrupt a reply.** The microphone stays live while the headset plays, and in a headset it hardly hears the
  reply. With a built-in speaker you may have to stop listening during replies. With a headset you don't.
- **A wake word may need help at 8000.** Such a call carries nothing above 4 kHz, and a detector trained on full speech
  can miss words. Headsets with wideband speech don't have this problem.

## When the headset goes away

The state only changes once the link is given up, which can take 6 s. For a quicker answer watch `heard`: it counts the
packets that arrive, even in silence. If it stands still for 0.4 s, go over to the built-in speaker and microphone.
Go back after about a second of steady packets.

Whether to call again depends on `end`:

| `end` | Meaning | What to do |
| --- | --- | --- |
| `BR_HEADSET_END_PEER` | The wearer pressed the button. Not with [`br_headset_stay(true)`](buttons.md) | Nothing, until they ask |
| `BR_HEADSET_END_GONE` | Switched off, or back in its case | Try again |
| `BR_HEADSET_END_LOST`, `SILENT`, `REFUSED` | Out of range, or busy with a phone | Try again, with growing pauses |
| `BR_HEADSET_END_WIFI` | Wi-Fi went away or moved to another channel | Wait for Wi-Fi. If it is back, restart the board |

Use `br_headset_connect_within(20)` for these attempts. Searching for the headset takes radio time from Wi-Fi.

## Keep the rest of the app out of the way

- **Core 0 for everything of yours.** A task of the component holds core 1 without a pause from connecting to hanging up.
  Audio libraries often pin tasks to core 1, so check them.
- **Large buffers belong in external memory.** A call and an encrypted connection to a cloud service both need internal
  memory. Look at `heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)` after a call with your service connected.
- **Expect slower Wi-Fi.** Speech and short requests are fine. Do downloads and updates when no call is open.
- **No Wi-Fi scans or channel changes** while a headset is searched for or connected, and keep its power saving off.
- **Flash writes** stop both cores for 20 ms or more and cost some sound. Save settings between calls.

## Check it

1. Play a steady tone for a minute and listen for gaps. Then compare `play_missed` before and after.
2. Do the same while your app does its busiest work: a display that changes, a request to the cloud, the wake word.
3. Compare `heard` with `due` and `confirmed` with `sent`. In our voice assistant 94 to 99% arrived the first time, and
   84 to 97% under heavy load.
4. Walk out of range and back, switch the headset off and on, and hang up with its button.
5. Read `heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)` again after an hour.
