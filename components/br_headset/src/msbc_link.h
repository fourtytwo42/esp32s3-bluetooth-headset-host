// SPDX-License-Identifier: AGPL-3.0-or-later
// Wideband frames on a voice link: two bytes of header, 57 of sound and one of padding, every 7.5 ms. The link only
// carries bytes, so a headset may start its frames anywhere in a packet. Lost packets leave a hole of known length.
#pragma once
#include "msbc.h"
#include <stddef.h>
#include <string.h>

#pragma GCC push_options
#pragma GCC optimize("O2")
enum { MSBC_FRAME=60, MSBC_PIECE=30, MSBC_PAST=480, MSBC_MATCH=160, MSBC_SHORT=40, MSBC_LONG=320, MSBC_BLEND=64, MSBC_FADE=480 };
static const uint8_t msbc_count[4]={0x08,0x38,0xc8,0xf8};      // the second byte counts frames
static inline void msbc_pack(struct msbc_encoder *s,unsigned frame,const int16_t pcm[MSBC_SAMPLES],uint8_t out[MSBC_FRAME]){
    out[0]=1;out[1]=msbc_count[frame%4];out[MSBC_FRAME-1]=0;
    msbc_encode(s,pcm,out+2);
}
struct msbc_input {
    struct msbc_decoder codec;
    uint8_t held[2*MSBC_FRAME];     // the last two frame lengths of the link
    uint8_t good;                   // which quarters of it arrived, oldest in bit 0
    uint8_t at;                     // where in it a frame starts, 1 to 60. 0 until one was found.
    int16_t past[MSBC_PAST];        // what was played, newest last, without the fade
    unsigned lag,lost;              // samples between repeats, and filled in so far
    unsigned frames,holes,moved;    // for the log
};
static inline float msbc_match(const int16_t *past,unsigned lag,unsigned step){
    const int16_t *end=past+MSBC_PAST-MSBC_MATCH,*old=end-lag;
    int32_t dot=0,energy=1;
    for(unsigned i=0;i<MSBC_MATCH;i+=step){
        const int x=end[i]>>3,y=old[i]>>3;      // 40 products of 13-bit samples fit
        dot+=x*y;energy+=y*y;
    }
    return dot>0?(float)dot*(float)dot/(float)energy:0;
}
static inline unsigned msbc_pitch(const int16_t *past){
    float best=-1;
    unsigned found=MSBC_LONG,lag=MSBC_LONG;
    for(unsigned l=MSBC_SHORT;l<=MSBC_LONG;l+=4){
        const float score=msbc_match(past,l,8);
        if(score>best){best=score;found=l;}
    }
    best=-1;
    for(unsigned l=found-3;l<=found+3;l++){
        const float score=l>=MSBC_SHORT && l<=MSBC_LONG?msbc_match(past,l,4):-1;
        if(score>best){best=score;lag=l;}
    }
    return lag;
}
// The frame at this place. False if part of it is missing, or there is none.
static inline bool msbc_try(struct msbc_input *s,unsigned at,int16_t pcm[MSBC_SAMPLES]){
    const uint8_t *p=s->held+at;
    for(unsigned q=at/MSBC_PIECE;q<=(at+1+MSBC_BYTES)/MSBC_PIECE;q++)if(!(s->good>>q&1))return false;
    return p[0]==1 && memchr(msbc_count,p[1],4) && msbc_decode(&s->codec,p+2,pcm);
}
// One frame length of the link, in two halves that may each be missing. Always gives one frame of sound.
static inline void msbc_receive(struct msbc_input *s,const uint8_t in[MSBC_FRAME],bool first,bool second,int16_t pcm[MSBC_SAMPLES]){
    memmove(s->held,s->held+MSBC_FRAME,MSBC_FRAME);
    memcpy(s->held+MSBC_FRAME,in,MSBC_FRAME);
    s->good=(uint8_t)(s->good>>2|first<<2|second<<3);
    bool ok=s->at && msbc_try(s,s->at,pcm);
    if(!ok && s->good>>2==3)for(unsigned at=MSBC_FRAME;at && !ok;at--)     // it may have moved
        if(at!=s->at && msbc_try(s,at,pcm)){s->moved+=s->at!=0;s->at=(uint8_t)at;ok=true;}
    int16_t *past=s->past;
    s->frames++;s->holes+=!ok;
    if(ok && !s->lost){
        memmove(past,past+MSBC_SAMPLES,(MSBC_PAST-MSBC_SAMPLES)*sizeof *past);
        memcpy(past+MSBC_PAST-MSBC_SAMPLES,pcm,MSBC_SAMPLES*sizeof *pcm);
        return;
    }
    // Repeat the last pitch period and fade it out. The next good frame takes over gradually, which also covers
    // the start of its filter.
    if(!s->lost)s->lag=msbc_pitch(past);
    memmove(past,past+MSBC_SAMPLES,(MSBC_PAST-MSBC_SAMPLES)*sizeof *past);
    int16_t *to=past+MSBC_PAST-MSBC_SAMPLES;
    for(unsigned i=0;i<MSBC_SAMPLES;i++){
        const unsigned gone=s->lost+i;
        to[i]=to[(int)i-(int)s->lag];
        const int fill=gone>=MSBC_FADE?0:to[i]*(int)(MSBC_FADE-gone)/MSBC_FADE;
        if(!ok)pcm[i]=(int16_t)fill;
        else{
            if(i<MSBC_BLEND)pcm[i]=(int16_t)((pcm[i]*(int)(i+1)+fill*(int)(MSBC_BLEND-i))/(MSBC_BLEND+1));
            to[i]=pcm[i];
        }
    }
    s->lost=ok?0:s->lost+MSBC_SAMPLES<MSBC_FADE?s->lost+MSBC_SAMPLES:MSBC_FADE;
}
#pragma GCC pop_options
