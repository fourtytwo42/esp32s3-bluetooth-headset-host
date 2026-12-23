// SPDX-License-Identifier: AGPL-3.0-or-later
// Bluetooth Core Vol 2 Part B §9.2, equations 14–19, table 9.2.
#include "cvsd.h"
enum { Q=16384 };

static int32_t limit(int32_t x,int32_t lo,int32_t hi){
    return x<lo?lo:x>hi?hi:x;
}

static int16_t advance(struct cvsd *s,unsigned bit){
    s->history=((s->history<<1)|bit)&15;
    if(s->count<4) s->count++;
    if(s->count==4 && (s->history==0 || s->history==15)){
        s->step=limit(s->step+10*Q,10*Q,1280*Q);
    } else {
        s->step=limit(s->step-s->step/1024,10*Q,1280*Q);
    }
    int32_t y=limit(s->estimate+(bit?-s->step:s->step),-32768*Q,32767*Q);
    s->estimate=y-y/32;
    return s->estimate/Q;
}

void cvsd_encode(struct cvsd *s,const int16_t *pcm,uint8_t *bytes,size_t n){
    for(size_t i=0;i<n;i++){
        unsigned out=0;
        int32_t x=s->previous*Q;
        int32_t dx=(pcm[i]-s->previous)*(Q/8);
        for(unsigned j=0;j<8;j++){
            x+=dx;
            unsigned bit=x<s->estimate;
            out |= bit<<j;
            advance(s,bit);
        }
        s->previous=pcm[i];
        bytes[i]=out;
    }
}

// 64 kHz to 8 kHz. Hamming-windowed 3400 Hz low-pass, Q15 unity DC gain.
// Symmetric coefficients, center tap last. Delay = six output samples.
static const int16_t fir[49]={
    -5,0,7,13,19,25,28,29,26,18,
    6,-12,-32,-54,-75,-90,-96,-90,-70,-36,
    12,70,130,187,231,254,248,207,131,22,
    -112,-260,-405,-528,-609,-629,-571,-424,-184,146,
    554,1021,1520,2021,2490,2896,3209,3407,3478,
};

void cvsd_decode(struct cvsd *s,const uint8_t *bytes,int16_t *pcm,size_t n){
    for(size_t i=0;i<n;i++){
        for(unsigned j=0;j<8;j++){
            s->ring[s->pos]=advance(s,(bytes[i]>>j)&1);
            if(++s->pos==97) s->pos=0;
        }
        unsigned a=s->pos,b=a?a-1:96;
        int32_t sum=0;
        for(unsigned j=0;j<48;j++){
            sum+=fir[j]*(s->ring[a]+s->ring[b]);
            if(++a==97) a=0;
            b=b?b-1:96;
        }
        sum+=fir[48]*s->ring[a];
        pcm[i]=limit(sum/32768,-32768,32767);
    }
}
