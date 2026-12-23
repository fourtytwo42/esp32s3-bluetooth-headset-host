// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_rx.h"
#include <string.h>

#pragma GCC push_options
#pragma GCC optimize("O2")

// Reply decoder with a channel filter. br_timed_rx adds two of the 16
// samples per symbol, so noise and neighbours several MHz away reach the
// decision. This one averages groups of 4, then applies the symmetric FIR
// 1 3 4 3 1 at 4 MS/s. It costs more time: use it where the slot allows.
#define BR_GROUPS 2112U
enum {BR_LAG=3};        // groups between the two samples of a decision, 0.75 us
struct br_iq {
    _Alignas(16) int32_t i[BR_GROUPS+4],q[BR_GROUPS+4];     // zero groups follow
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
static inline int br_tap(const int32_t *x,unsigned g){
    int v=4*x[g]+3*x[g+1]+x[g+2];
    if(g)v+=3*x[g-1];
    if(g>1)v+=x[g-2];
    return v>>3;
}
static inline void br_filter(const int32_t *x,int32_t *y,unsigned n){
    y[0]=br_tap(x,0);y[1]=br_tap(x,1);
    int a=x[0],b=x[1],c=x[2],d=x[3];
    for(unsigned g=2;g<n;g++){
        const int e=x[g+2];
        y[g]=(a+e+3*(b+d)+4*c)>>3;
        a=b;b=c;c=d;d=e;
    }
}
// HV3 has no error check, so count the bits after the access code that were close to the
// threshold, or far too strong because another transmitter came on during the reply.
struct br_read {
    unsigned weak;
    int match,mean,swing;       // start in groups, middle of the two tones, and half their distance
    uint8_t doubt[30];          // the same count for every 8 payload bits of an HV3 frame
};
static inline bool br_unsure(int v,int low,int high){
    const int size=v<0?-v:v;
    return size<low || size>high;
}
static inline int br_decide(const struct br_iq *d,unsigned g){      // g>=2
    const int32_t *i=d->i+g-2,*q=d->q+g-2;
    const int a=(i[0]+i[4]+3*(i[1]+i[3])+4*i[2])>>3,b=(q[0]+q[4]+3*(q[1]+q[3])+4*q[2])>>3;
    i+=BR_LAG;q+=BR_LAG;
    const int x=(i[0]+i[4]+3*(i[1]+i[3])+4*i[2])>>3,y=(q[0]+q[4]+3*(q[1]+q[3])+4*q[2])>>3;
    return a*y-b*x;
}
// Same contract as br_timed_rx, on averaged samples.
static inline bool br_filtered_rx(const struct br_iq *d,unsigned slack,
            const uint8_t *expected,unsigned n,uint8_t *out,size_t capacity,unsigned *sample,struct br_read *read){
    enum {SPAN=(68+144+1)*4+4};
    static int32_t fi[SPAN],fq[SPAN],cross[SPAN];
    if(!d || !expected || !out || n<68 || n>400 || slack>144 || capacity<n ||
       d->groups<4*(slack+n)+4)return false;
    const unsigned span=(68+slack)*4;
    br_filter(d->i,fi,span+BR_LAG);br_filter(d->q,fq,span+BR_LAG);
    for(unsigned g=0;g<span;g++)cross[g]=fi[g]*fq[g+BR_LAG]-fq[g]*fi[g+BR_LAG];
    uint64_t sync=0;
    unsigned ones=0;
    for(unsigned k=0;k<64;k++){sync|=(uint64_t)(expected[4+k]&1)<<k;ones+=expected[4+k]&1;}
    if(!ones || ones==64)return false;
    int64_t best=0;
    int mean=0,match=-1,swing=0;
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
                swing=(int)((high/(int)ones-low/(int)(64-ones))/2);
            }
        }
    }
    if(match<0)return false;
    if(sample)*sample=4*match+2*BR_LAG-3;
    memcpy(out,expected,68);
    if(read)*read=(struct br_read){.match=match,.mean=mean,.swing=swing};
    unsigned near=0;
    const int low=swing/3,high=3*swing;
    for(unsigned j=68;j<n;j++){
        const int v=br_decide(d,match+4*j)-mean;
        out[j]=v>0;
        const bool unsure=br_unsure(v,low,high);
        near+=unsure;
        if(read && j>=126 && j<366)read->doubt[(j-126)/8]+=unsure;
    }
    if(read)read->weak=near;
    return true;
}
// Read the 240 payload bits of a reply whose access code was hidden, given where it should start.
// match is negative if the capture began during the access code or the header.
// The peer's frequency offset fixes mean/swing (in 1/256), and the payload itself shows the swing.
static inline bool br_blind_rx(const struct br_iq *d,int match,int ratio,uint8_t *out,struct br_read *read){
    static int32_t v[240];
    int size[15];
    if(!d || !out || !read || match<2-4*126 || match+4*366+4>(int)d->groups)return false;
    *read=(struct br_read){.match=match};
    for(unsigned k=0;k<15;k++){
        int sum=0;
        for(unsigned j=0;j<16;j++){
            const int x=v[16*k+j]=br_decide(d,match+4*(126+16*k+j));
            sum+=(x<0?-x:x)/16;
        }
        unsigned at=k;                  // sorted, for the median
        while(at && size[at-1]>sum){size[at]=size[at-1];at--;}
        size[at]=sum;
    }
    const int swing=size[7],mean=(int)((int64_t)swing*ratio/256);
    if(!swing)return false;
    const int low=swing/3,high=3*swing;
    for(unsigned j=0;j<240;j++){
        const bool unsure=br_unsure(v[j]-mean,low,high);
        out[j]=v[j]>mean;read->weak+=unsure;read->doubt[j/8]+=unsure;
    }
    read->mean=mean;read->swing=swing;
    return true;
}
// Average and decode in one call. Needs a capture of 22 symbols beyond the reply for a slack of 20.
static inline bool br_channel_rx(const uint32_t *iq,size_t words,unsigned slack,const uint8_t *expected,
            unsigned n,uint8_t *out,size_t capacity,unsigned *sample,struct br_iq *d){
    return n<=400 && slack<=144 && br_average(iq,words,4*(slack+n)+8,d) &&
           br_filtered_rx(d,slack,expected,n,out,capacity,sample,NULL);
}
#pragma GCC pop_options
