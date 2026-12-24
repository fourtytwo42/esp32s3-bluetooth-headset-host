// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "filtered_rx.h"
#include "bt_br/bt_edr.h"

#pragma GCC push_options
#pragma GCC optimize("O2")
// Reads the 2 Mbit/s part of a packet, after br_filtered_rx found its start. The samples are averages of 4, so 4 in
// a symbol. A matched filter gives one value per symbol, and the turn from the last one gives two bits.
enum { EDR_TAPS=17, EDR_ROOM=24, EDR_STEPS=4 };          // steps: positions between two samples
struct edr_filter { int16_t tap[EDR_STEPS][EDR_ROOM] __attribute__((aligned(16))); bool ready; };
// The same samples as 16-bit numbers. 8.5 KB, only needed while reading one packet.
struct edr_samples { int16_t i[BR_GROUPS+EDR_ROOM] __attribute__((aligned(16))),q[BR_GROUPS+EDR_ROOM] __attribute__((aligned(16))); };
struct edr_read { int offset,turn; unsigned weak; };    // timing in quarter samples from the header, tuning error in 1/256 turn
static inline void edr_init(struct edr_filter *f){
    memset(f,0,sizeof *f);
    for(int s=0;s<EDR_STEPS;s++)for(int t=0;t<EDR_TAPS;t++)
        f->tap[s][t]=(int16_t)lroundf(256*bt_edr_pulse((t-EDR_TAPS/2-s/4.f)/4.f));
    f->ready=true;
}
struct edr_point { int32_t i,q; };
// at: in quarter samples
static inline struct edr_point edr_symbol(const struct edr_filter *f,const struct edr_samples *d,int at){
    const int16_t *h=f->tap[at&3],*x=d->i+(at>>2)-EDR_TAPS/2,*y=d->q+(at>>2)-EDR_TAPS/2;
#ifdef __XTENSA__
    extern void edr_fir_pie(const int16_t *,const int16_t *,const int16_t *,struct edr_point *);
    struct edr_point sum;
    edr_fir_pie(x,y,h,&sum);
    return sum;
#else
    int32_t i=0,q=0;
    for(unsigned t=0;t<EDR_TAPS;t++){i+=x[t]*h[t];q+=y[t]*h[t];}
    return (struct edr_point){i>>8,q>>8};
#endif
}
// How well the ten known turns fit, and by how much more the signal turned each time.
static inline float edr_fit(const struct edr_filter *f,const struct edr_samples *d,int at,float *re,float *im){
    struct edr_point a=edr_symbol(f,d,at);
    float x=0,y=0;
    for(unsigned k=0;k<BT_EDR_SYNC;k++){
        const struct edr_point b=edr_symbol(f,d,at+16*(k+1));
        const float r=(float)b.i*a.i+(float)b.q*a.q,m=(float)b.q*a.i-(float)b.i*a.q;
        const float c=-0.70710678f,s=bt_edr_sync[k]==3?0.70710678f:-0.70710678f;
        x+=r*c+m*s;y+=m*c-r*s;
        a=b;
    }
    *re=x;*im=y;
    return x*x+y*y;
}
// doubt: per 8 bits, how many were close to a border or far too strong.
static inline bool edr_rx(const struct edr_filter *f,const struct br_iq *wide,struct edr_samples *d,int match,uint8_t *bits,unsigned nbits,
                          uint8_t *doubt,struct edr_read *read){
    enum {SEARCH=3*4};         // 0.75 us either way. The guard time may be off by a quarter.
    if(!f->ready || !wide || !d || !bits || !doubt || nbits%8 || nbits>BT_EDR_MAX_BITS)return false;
    // The middle of the reference symbol. A decision on symbol j of the header looks at match+4j and 3 later.
    const int due=4*(match+4*(BT_EDR_HEAD+BT_EDR_GUARD))+6;
    const int last=due+SEARCH+3+16*(int)(BT_EDR_SYNC+nbits/2);
    if((due-SEARCH-3)/4<EDR_TAPS/2+1 || last/4+EDR_TAPS/2+1>=(int)wide->groups)return false;
#ifdef __XTENSA__
    extern void edr_pack_pie(const int32_t *,int16_t *,unsigned);
    edr_pack_pie(wide->i,d->i,(last/4+EDR_ROOM)/8<BR_GROUPS/8?(last/4+EDR_ROOM)/8:BR_GROUPS/8);
    edr_pack_pie(wide->q,d->q,(last/4+EDR_ROOM)/8<BR_GROUPS/8?(last/4+EDR_ROOM)/8:BR_GROUPS/8);
#else
    for(unsigned g=0;g<wide->groups;g++){d->i[g]=(int16_t)wide->i[g];d->q[g]=(int16_t)wide->q[g];}
#endif
    float best=0,re=0,im=0;
    int at=due;
    for(int step=4;step;step=step==4?1:0){
        const int middle=at,reach=step==4?SEARCH:3;
        for(int o=-reach;o<=reach;o+=step){
            float x,y;
            const float v=edr_fit(f,d,middle+o,&x,&y);
            if(v>best){best=v;at=middle+o;re=x;im=y;}
        }
    }
    if(!(best>0))return false;
    const float size=sqrtf(best),c=re/size,s=im/size,usual=size/BT_EDR_SYNC*0.70710678f,low=usual/3,high=3*usual;
    memset(doubt,0,nbits/8);
    unsigned weak=0;
    struct edr_point a=edr_symbol(f,d,at+16*BT_EDR_SYNC);
    for(unsigned k=0;k<nbits/2;k++){
        const struct edr_point b=edr_symbol(f,d,at+16*(BT_EDR_SYNC+1+k));
        const float r=(float)b.i*a.i+(float)b.q*a.q,m=(float)b.q*a.i-(float)b.i*a.q;
        const float x=r*c+m*s,y=m*c-r*s;
        bits[2*k]=y<0;bits[2*k+1]=x<0;
        const unsigned unsure=(fabsf(x)<low || fabsf(x)>high)+(fabsf(y)<low || fabsf(y)>high);
        doubt[k/4]+=unsure;weak+=unsure;
        a=b;
    }
    if(read)*read=(struct edr_read){at-due,(int)lroundf(atan2f(im,re)*40.743665f),weak};
    return true;
}
#pragma GCC pop_options
