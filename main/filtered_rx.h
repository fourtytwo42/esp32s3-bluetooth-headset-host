// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_rx.h"
#include <string.h>

// Reply decoder with a channel filter. br_timed_rx adds two of the 16
// samples per symbol, so noise and neighbours several MHz away reach the
// decision. This one averages groups of 4, then applies a short symmetric
// FIR at 4 MS/s. It costs more time: use it where the slot allows.
#define BR_GROUPS 2080U
struct br_filter {uint8_t outer,middle,centre,lag;};    // taps outer,middle,centre,middle,outer
static const struct br_filter br_filters[]={{1,3,4,3},{0,1,2,4},{1,3,4,4}};
struct br_iq {
    _Alignas(16) int32_t i[BR_GROUPS+4],q[BR_GROUPS+4];     // two zero groups on each side
    unsigned groups;
};

static inline bool br_average(const uint32_t *iq,size_t words,unsigned groups,struct br_iq *d){
    groups=(groups+3)&~3U;
    if(!iq || !d || groups>BR_GROUPS || words<4*(size_t)groups)return false;
    d->groups=groups;
    unsigned g=0;
#ifdef __XTENSA__
    extern void bt_rx_decimate_pie(const uint32_t *,int,int32_t *,int32_t *);
    if(!((uintptr_t)iq&15)){bt_rx_decimate_pie(iq,groups/4,d->i,d->q);g=groups;}
#endif
    for(;g<groups;g++){
        d->i[g]=d->q[g]=0;
        for(unsigned k=0;k<4;k++){d->i[g]+=bt_rx_word_i(iq[4*g+k]);d->q[g]+=bt_rx_word_q(iq[4*g+k]);}
    }
    return true;
}
static inline int br_tap(const int32_t *x,unsigned g,const struct br_filter *f){
    int v=f->centre*x[g]+f->middle*x[g+1]+f->outer*x[g+2];
    if(g)v+=f->middle*x[g-1];
    if(g>1)v+=f->outer*x[g-2];
    return v>>3;
}
// Same contract as br_timed_rx, on averaged samples.
static inline bool br_filtered_rx(const struct br_iq *d,const struct br_filter *f,unsigned slack,
            const uint8_t *expected,unsigned n,uint8_t *out,size_t capacity,unsigned *sample){
    enum {SPAN=(68+144+1)*4+4};
    static int32_t fi[SPAN],fq[SPAN],cross[SPAN];
    if(!d || !f || !expected || !out || n<68 || n>400 || slack>144 || capacity<n ||
       d->groups<4*(slack+n)+4)return false;
    const unsigned span=(68+slack)*4;
    for(unsigned g=0;g<span+f->lag;g++){fi[g]=br_tap(d->i,g,f);fq[g]=br_tap(d->q,g,f);}
    for(unsigned g=0;g<span;g++)cross[g]=fi[g]*fq[g+f->lag]-fq[g]*fi[g+f->lag];
    uint64_t sync=0;
    unsigned ones=0;
    for(unsigned k=0;k<64;k++){sync|=(uint64_t)(expected[4+k]&1)<<k;ones+=expected[4+k]&1;}
    if(!ones || ones==64)return false;
    int64_t best=0;
    int mean=0,match=-1;
    for(unsigned ph=0;ph<4;ph++){
        uint64_t window=0;
        for(unsigned k=4;k<68+slack;k++){
            window=(window>>1)|((uint64_t)(cross[4*k+ph]>0)<<63);
            if(k<67)continue;
            uint64_t diff=window^sync;
            if(__builtin_popcount((uint32_t)diff)+__builtin_popcount((uint32_t)(diff>>32))>6)continue;
            const int32_t *p=cross+4*(k-67)+ph;
            int64_t high=0,low=0;
            for(unsigned j=4;j<68;j++){if(expected[j])high+=p[4*j];else low+=p[4*j];}
            if(high-low>best){
                best=high-low;match=4*(k-67)+ph;
                // Halfway between the two tones, whatever the balance of the sync word.
                mean=(int)((high/(int)ones+low/(int)(64-ones))/2);
            }
        }
    }
    if(match<0)return false;
    if(sample)*sample=4*match+2*f->lag-3;
    memcpy(out,expected,68);
    for(unsigned j=68;j<n;j++){
        const unsigned g=match+4*j;
        const int a=br_tap(d->i,g,f),b=br_tap(d->q,g,f);
        const int x=br_tap(d->i,g+f->lag,f),y=br_tap(d->q,g+f->lag,f);
        out[j]=a*y-b*x>mean;
    }
    return true;
}
