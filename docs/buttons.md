# Buttons and taps

A headset's button, or a tap on an earbud, can control your application. What the headset sends depends on the headset
**and on what it believes the sound is for**. A tap that does nothing during a phone call may send "play" otherwise.

```c
#include "br_headset.h"

// Once, after br_headset_start(). Each applies from the next call on.
br_headset_as(BR_HEADSET_AS_ASSISTANT);
br_headset_music(BR_HEADSET_MUSIC_OPEN);    // most play buttons need this
br_headset_stay(true);                      // a press must not end the connection

// A few times a second, from one task:
for(struct br_headset_sign sign; br_headset_sign(&sign);){
    if(is_press(&sign))start_listening();   // yours
}
```

```c
static bool is_press(const struct br_headset_sign *sign){
    switch(sign->kind){
    case BR_HEADSET_SIGN_HANGUP:
    case BR_HEADSET_SIGN_ANSWER:
    case BR_HEADSET_SIGN_REDIAL:
    case BR_HEADSET_SIGN_ASSISTANT:
    case BR_HEADSET_SIGN_BUTTON:return true;
    case BR_HEADSET_SIGN_KEY:return sign->value==0x44 || sign->value==0x46;    // play or pause
    default:return false;                                                       // volume, tracks and the like
    }
}
```

- **Ignore the first 1.5 s of a call.** Some headsets send play by themselves when they connect.
- **Ignore a second sign within a second.** One press can send more than one.
- **Take play and pause alike.** The headset does not know whether anything plays.

## Which kind of session

| `br_headset_as()` | The headset believes | With a T10 |
| --- | --- | --- |
| `BR_HEADSET_AS_CALL`, the default | A phone call is on | One tap sends nothing. Two send a hang-up, and it then plays nothing for some seconds, even if a new call begins at once. |
| `BR_HEADSET_AS_ASSISTANT` | A voice assistant is speaking with the wearer | One tap sends play, two send next. The sound goes on. |
| `BR_HEADSET_AS_SOUND` | Nothing in particular | Not tried yet |

That is one headset, in one session as an assistant. Another may open its sound only for a call. So count attempts
that end with `BR_HEADSET_END_REFUSED`, and go over to `BR_HEADSET_AS_CALL` after two in a row.

`BR_HEADSET_SIGN_SPEAKER` and `BR_HEADSET_SIGN_MIC` report the headset's levels, 0 to 15, also at the start of a call.
`BR_HEADSET_SIGN_OTHER` names a command the component has no meaning for. Numbers that were dialled are not passed on.

Please open an issue with what your headset sends. It helps the next person who has the same one.
