// SPDX-License-Identifier: AGPL-3.0-or-later
// Lets the wearer hear their own microphone. One beep, 4 s to speak, two
// beeps, then the robot plays those 4 s back. Twice per trial. Speech stays in
// this buffer: never log it, store it or send it anywhere but the headset.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "conceal.h"
#include "talk_mix.h"
enum {      // frames of 3.75 ms since the first inbound frame
    ECHO_CUE=133, ECHO_BEEP=80, ECHO_RECORD=240, ECHO_FRAMES=1067,
    ECHO_REPLY=1400, ECHO_SHORT=40, ECHO_PLAY=1560, ECHO_ROUND=2700, ECHO_ROUNDS=2,
    ECHO_BLOCK=128, ECHO_BLOCKS=(ECHO_FRAMES+ECHO_BLOCK-1)/ECHO_BLOCK,
    ECHO_FULL=32000,    // loudest sample kept
    ECHO_PEAK=8192      // -12 dBFS, loudest played. Bit errors must not turn into loud noise.
};
struct echo {
    bool ready,replay;      // replay: play the first recording twice instead of making a second
    uint8_t (*block[ECHO_BLOCKS])[ECHO_BLOCK][30];      // 8 kHz, one byte per sample
    uint8_t got[(ECHO_FRAMES+7)/8];
    struct conceal plc;
    unsigned stored[ECHO_ROUNDS],played[ECHO_ROUNDS];
    uint16_t peaks[128];                // frames by their loudest sample, as packed
    int gain[ECHO_ROUNDS];              // in 1/4096, 0 until a round is played
};
static inline bool echo_beep(unsigned frame){
    const unsigned at=frame%ECHO_ROUND;
    return frame<ECHO_ROUND*ECHO_ROUNDS && (at-ECHO_CUE<ECHO_BEEP || at-ECHO_REPLY<ECHO_SHORT ||
           at-ECHO_REPLY-2*ECHO_SHORT<ECHO_SHORT);
}
// With replay, the second round is another "two beeps, then play" of the first recording. Faults
// heard at the same places both times are in the recording. Those that move arise on the way back.
static inline unsigned echo_time(const struct echo *e,unsigned frame){
    if(!e->replay || frame<ECHO_ROUND)return frame;
    frame+=ECHO_REPLY-ECHO_ROUND;
    return frame<ECHO_ROUND?frame:ECHO_ROUND*ECHO_ROUNDS;
}
// A control poll costs one frame each way, so keep polls out of speech in both directions.
static inline bool echo_quiet(unsigned frame){
    for(unsigned f=frame;f<frame+8;f++){
        const unsigned at=f%ECHO_ROUND;
        if(f<ECHO_ROUND*ECHO_ROUNDS && (echo_beep(f) || at-ECHO_RECORD<ECHO_FRAMES || at-ECHO_PLAY<ECHO_FRAMES))return false;
    }
    return true;
}
// One byte per sample, mu-law style. Decoding CVSD twice would not fit the slot.
static inline uint8_t echo_pack(int x){
    const unsigned sign=x<0?128:0;
    unsigned v=(unsigned)(x<0?-x:x),top=7;
    if(v>ECHO_FULL)v=ECHO_FULL;
    v+=132;
    while(!(v>>(top+1)==0))top++;
    return sign|(top-7)<<4|((v>>(top-4))&15);
}
static inline int16_t echo_unpack(uint8_t b){
    const unsigned top=(b>>4&7)+7;
    const int v=(int)(((16u|(b&15u))<<(top-4))+(1u<<(top-5)))-132;
    return b&128?-v:v;
}
static inline void echo_store(struct echo *e,unsigned frame,const int16_t *pcm){
    frame=echo_time(e,frame);
    const unsigned at=frame%ECHO_ROUND-ECHO_RECORD;
    if(!e->ready || frame>=ECHO_ROUND*ECHO_ROUNDS || at>=ECHO_FRAMES)return;
    uint8_t *to=(*e->block[at/ECHO_BLOCK])[at%ECHO_BLOCK];
    unsigned peak=0;
    for(unsigned i=0;i<30;i++){
        to[i]=echo_pack(pcm[i]);
        if((to[i]&127u)>peak)peak=to[i]&127u;
    }
    e->peaks[peak]++;
    e->got[at/8]|=1u<<at%8;
    e->stored[frame/ECHO_ROUND]++;
}
// Speech close to the microphone is far louder than ECHO_PEAK. Cutting it off there distorts it,
// so turn the whole recording down. Ignore the loudest 1% of the frames: bit errors make spikes.
static inline int echo_gain(const struct echo *e,unsigned stored){
    unsigned over=0,peak=127;
    while(peak && (over+=e->peaks[peak])<=stored/100)peak--;
    const int loud=echo_unpack(peak);
    return loud>ECHO_PEAK?ECHO_PEAK*4096/loud:4096;
}
// Next outgoing frame. Call once per frame, in order. A skipped call is harmless.
static inline void echo_generate(struct echo *e,unsigned frame,int16_t *pcm){
    memset(pcm,0,30*sizeof *pcm);
    frame=echo_time(e,frame);
    if(!e->ready || frame>=ECHO_ROUND*ECHO_ROUNDS)return;
    const unsigned round=frame%ECHO_ROUND,at=round-ECHO_PLAY;
    if(round<ECHO_CUE){memset(e->got,0,sizeof e->got);memset(&e->plc,0,sizeof e->plc);memset(e->peaks,0,sizeof e->peaks);return;}
    if(echo_beep(frame)){for(unsigned i=0;i<30;i++)pcm[i]=mix_triangle(frame*30+i,8);return;}
    if(at>=ECHO_FRAMES)return;
    if(!at)memset(&e->plc,0,sizeof e->plc);
    int *gain=&e->gain[frame/ECHO_ROUND];
    if(!*gain)*gain=echo_gain(e,e->stored[frame/ECHO_ROUND]);
    const bool good=e->got[at/8]>>at%8&1;
    if(good){
        const uint8_t *from=(*e->block[at/ECHO_BLOCK])[at%ECHO_BLOCK];
        for(unsigned i=0;i<30;i++){
            const int x=echo_unpack(from[i])**gain/4096;
            pcm[i]=x>ECHO_PEAK?ECHO_PEAK:x<-ECHO_PEAK?-ECHO_PEAK:x;
        }
        e->played[frame/ECHO_ROUND]++;
    }
    conceal_frame(&e->plc,good,pcm);
}
