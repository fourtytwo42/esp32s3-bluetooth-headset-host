// SPDX-License-Identifier: AGPL-3.0-or-later
// Fill lost 3.75 ms voice frames. HV3 is never resent, and a hole of silence
// is heard as a click. Repeat the last pitch period instead, fade it when the
// loss goes on, and blend back into the next good frame.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#pragma GCC push_options
#pragma GCC optimize("O2")
enum { PLC_FRAME=30, PLC_HISTORY=280, PLC_MATCH=80, PLC_SHORT=20, PLC_LONG=160, PLC_BLEND=16, PLC_FADE=8 };
struct conceal {
    int16_t past[PLC_HISTORY];      // what was played, newest last
    int16_t period[PLC_LONG];       // repeated while frames are missing
    unsigned lag,lost;
};
static inline int conceal_next(const struct conceal *c,unsigned i){
    // Fade to nothing over PLC_FADE frames.
    const int full=PLC_FADE*PLC_FRAME,at=(int)((c->lost-1)*PLC_FRAME+i);
    const int v=c->period[at%(int)c->lag];
    return at>=full?0:v*(full-at)/full;
}
static inline float conceal_score(const struct conceal *c,unsigned lag,unsigned step){
    const int16_t *end=c->past+PLC_HISTORY-PLC_MATCH,*old=end-lag;
    int32_t dot=0,energy=1;
    for(unsigned i=0;i<PLC_MATCH;i+=step){
        const int x=end[i]>>3,y=old[i]>>3;      // 40 products of 12-bit samples fit
        dot+=x*y;energy+=y*y;
    }
    return dot>0?(float)dot*(float)dot/(float)energy:0;
}
// Keep the pitch period to repeat, from what was played last.
static inline void conceal_search(struct conceal *c){
    // Lag whose waveform best matches the newest 10 ms: every second lag, then its neighbours.
    float best=-1;
    unsigned found=PLC_LONG;
    for(unsigned lag=PLC_SHORT;lag<=PLC_LONG;lag+=2){
        const float score=conceal_score(c,lag,4);
        if(score>best){best=score;found=lag;}
    }
    best=-1;
    for(unsigned lag=found-1;lag<=found+1;lag++){
        const float score=lag<=PLC_LONG?conceal_score(c,lag,2):-1;
        if(score>best){best=score;c->lag=lag;}
    }
    memcpy(c->period,c->past+PLC_HISTORY-c->lag,c->lag*sizeof *c->period);
}
// pcm holds a good frame, or is filled in when !good.
static inline void conceal_frame(struct conceal *c,bool good,int16_t *pcm){
    if(!good){
        if(!c->lost){
            conceal_search(c);
        }
        c->lost++;
        for(unsigned i=0;i<PLC_FRAME;i++)pcm[i]=(int16_t)conceal_next(c,i);
    }else if(c->lost){
        c->lost++;
        for(unsigned i=0;i<PLC_BLEND;i++)
            pcm[i]=(int16_t)((pcm[i]*(int)(i+1)+conceal_next(c,i)*(int)(PLC_BLEND-i))/(PLC_BLEND+1));
        c->lost=0;
    }
    memmove(c->past,c->past+PLC_FRAME,(PLC_HISTORY-PLC_FRAME)*sizeof *c->past);
    memcpy(c->past+PLC_HISTORY-PLC_FRAME,pcm,PLC_FRAME*sizeof *pcm);
}
#pragma GCC pop_options
