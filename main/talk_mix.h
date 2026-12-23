// SPDX-License-Identifier: AGPL-3.0-or-later
// Sounds that tell a radio fault from the headset's own voice processing.
// Noise reduction may turn a steady tone down. It should pass speech.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum {
    MIX_STEADY=8000,        // samples at 8 kHz since the first inbound frame
    MIX_BEEPS=34400,
    MIX_WARBLE=60800,
    MIX_LENGTH=16000,       // each of the three
    MIX_CLIP=83200,
    MIX_CLIP_MAX=80000      // ends before the 21 s trial does
};
// Triangle of -24 dBFS peak. Periods of 8 and 10 samples are 1000 and 800 Hz.
static inline int16_t mix_triangle(uint32_t n,unsigned period){
    int x=(int)(n%period)*4*2048/(int)period;
    return x<2048?x:x<3*2048?2*2048-x:x-4*2048;
}
// One steady tone, eight short beeps, a warble, then the optional clip.
static inline int16_t mix_sample(uint32_t n,const int16_t *clip,size_t length){
    if(n-MIX_STEADY<MIX_LENGTH)return mix_triangle(n-MIX_STEADY,8);
    if(n-MIX_BEEPS<MIX_LENGTH){
        n-=MIX_BEEPS;
        return n%2000<1000?mix_triangle(n%2000,8):0;
    }
    if(n-MIX_WARBLE<MIX_LENGTH){
        n-=MIX_WARBLE;
        return mix_triangle(n%400,n/400%2?10:8);
    }
    if(clip && n>=MIX_CLIP && n-MIX_CLIP<length && n-MIX_CLIP<MIX_CLIP_MAX)return clip[n-MIX_CLIP];
    return 0;
}
// No sound above -48 dBFS in this frame or the seven after it.
static inline bool mix_quiet(unsigned frame,const int16_t *clip,size_t length){
    for(uint32_t n=frame*30u;n<(frame+8)*30u;n++){
        int x=mix_sample(n,clip,length);
        if(x>128 || x<-128)return false;
    }
    return true;
}
