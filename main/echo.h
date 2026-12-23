// SPDX-License-Identifier: AGPL-3.0-or-later
// Lets the wearer hear their own microphone. One beep, 4 s to speak, two
// beeps, then the robot plays those 4 s back. Twice per trial. Speech stays in
// this buffer: never log it, store it or send it anywhere but the headset.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "cvsd.h"
#include "talk_mix.h"
enum {      // frames of 3.75 ms since the first inbound frame
    ECHO_CUE=133, ECHO_BEEP=80, ECHO_RECORD=240, ECHO_FRAMES=1067,
    ECHO_REPLY=1400, ECHO_SHORT=40, ECHO_PLAY=1560, ECHO_ROUND=2700, ECHO_ROUNDS=2,
    ECHO_BLOCK=128, ECHO_BLOCKS=(ECHO_FRAMES+ECHO_BLOCK-1)/ECHO_BLOCK,
    ECHO_PEAK=8192      // -12 dBFS. Bit errors must not turn into loud noise.
};
struct echo {
    bool ready;
    uint8_t (*block[ECHO_BLOCKS])[ECHO_BLOCK][30];      // frames as received
    uint8_t got[(ECHO_FRAMES+7)/8];
    struct cvsd play;
    unsigned stored[ECHO_ROUNDS],played[ECHO_ROUNDS];
};
static inline bool echo_beep(unsigned frame){
    const unsigned at=frame%ECHO_ROUND;
    return frame<ECHO_ROUND*ECHO_ROUNDS && (at-ECHO_CUE<ECHO_BEEP || at-ECHO_REPLY<ECHO_SHORT ||
           at-ECHO_REPLY-2*ECHO_SHORT<ECHO_SHORT);
}
// A control poll costs one frame each way, so keep polls out of speech in both directions.
static inline bool echo_quiet(unsigned frame){
    for(unsigned f=frame;f<frame+8;f++){
        const unsigned at=f%ECHO_ROUND;
        if(f<ECHO_ROUND*ECHO_ROUNDS && (echo_beep(f) || at-ECHO_RECORD<ECHO_FRAMES || at-ECHO_PLAY<ECHO_FRAMES))return false;
    }
    return true;
}
static inline void echo_store(struct echo *e,unsigned frame,const uint8_t *octets){
    const unsigned at=frame%ECHO_ROUND-ECHO_RECORD;
    if(!e->ready || frame>=ECHO_ROUND*ECHO_ROUNDS || at>=ECHO_FRAMES)return;
    memcpy((*e->block[at/ECHO_BLOCK])[at%ECHO_BLOCK],octets,30);
    e->got[at/8]|=1u<<at%8;
    e->stored[frame/ECHO_ROUND]++;
}
// Next outgoing frame. Call once per frame, in order. A skipped call is harmless.
static inline void echo_generate(struct echo *e,unsigned frame,int16_t *pcm){
    memset(pcm,0,30*sizeof *pcm);
    if(!e->ready || frame>=ECHO_ROUND*ECHO_ROUNDS)return;
    const unsigned round=frame%ECHO_ROUND,at=round-ECHO_PLAY;
    if(round<ECHO_CUE){memset(e->got,0,sizeof e->got);memset(&e->play,0,sizeof e->play);return;}
    if(echo_beep(frame)){for(unsigned i=0;i<30;i++)pcm[i]=mix_triangle(frame*30+i,8);return;}
    if(at>=ECHO_FRAMES)return;
    // A lost frame becomes the idle pattern, which lets the signal decay without a click.
    static const uint8_t idle[30]={0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,
                                   0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55};
    const bool got=e->got[at/8]>>at%8&1;
    cvsd_decode(&e->play,got?(*e->block[at/ECHO_BLOCK])[at%ECHO_BLOCK]:idle,pcm,30);
    for(unsigned i=0;i<30;i++)pcm[i]=pcm[i]>ECHO_PEAK?ECHO_PEAK:pcm[i]<-ECHO_PEAK?-ECHO_PEAK:pcm[i];
    e->played[frame/ECHO_ROUND]+=got;
}
