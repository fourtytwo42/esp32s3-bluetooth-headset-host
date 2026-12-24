#pragma once
#include <stdbool.h>
// Does a headset use the second copy of a frame? It never says so. Play two groups of the same three beeps and
// listen. In the second group every first copy is damaged on purpose and holds silence, so whatever is heard of
// it came from the second copies.
enum { SECOND_START=400, SECOND_GROUP=1120, SECOND_STEP=240, SECOND_BEEP=107, SECOND_BEEPS=3, SECOND_BLOCK=100 };
enum second_mode { SECOND_GOOD, SECOND_ONLY, SECOND_NONE };     // the last, no good copy at all, only on the bench
static inline unsigned second_tone(unsigned frame){         // samples per period, as talk_tone
    if(frame<SECOND_START || frame>=SECOND_START+2*SECOND_GROUP)return 0;
    const unsigned at=(frame-SECOND_START)%SECOND_GROUP;
    return at<SECOND_BEEPS*SECOND_STEP && at%SECOND_STEP<SECOND_BEEP?8:0;
}
static inline bool second_quiet(unsigned frame){return !second_tone(frame) && !second_tone(frame+8);}
static inline enum second_mode second_mode(unsigned frame,bool pattern){
    if(pattern)return (enum second_mode)(frame/SECOND_BLOCK%3);     // a bench receiver can tell all frames apart
    return second_tone(frame) && frame>=SECOND_START+SECOND_GROUP?SECOND_ONLY:SECOND_GOOD;
}
