#pragma once
#include <stdbool.h>
// Does a headset use the second copy of a frame? It never says so. Play beeps whose first copies are damaged on
// purpose, and listen. High beeps are left alone. Low ones depend on the second copy. The last low one has no
// good copy at all, so it must be missing. A damaged copy holds silence, in case a headset plays it anyway.
enum { SECOND_START=400, SECOND_STEP=240, SECOND_BEEP=107, SECOND_BEEPS=10, SECOND_BLOCK=100 };
enum second_mode { SECOND_GOOD, SECOND_ONLY, SECOND_NONE };
static inline unsigned second_tone(unsigned frame){         // samples per period, as talk_tone
    if(frame<SECOND_START || frame>=SECOND_START+SECOND_BEEPS*SECOND_STEP || (frame-SECOND_START)%SECOND_STEP>=SECOND_BEEP)return 0;
    return (frame-SECOND_START)/SECOND_STEP%2?16:8;
}
static inline bool second_quiet(unsigned frame){return !second_tone(frame) && !second_tone(frame+8);}
static inline enum second_mode second_mode(unsigned frame,bool pattern){
    if(pattern)return (enum second_mode)(frame/SECOND_BLOCK%3);     // a bench receiver can tell all frames apart
    if(second_tone(frame)!=16)return SECOND_GOOD;
    return (frame-SECOND_START)/SECOND_STEP==SECOND_BEEPS-1?SECOND_NONE:SECOND_ONLY;
}
