// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_rx.h"
#include <string.h>

// For an expected, already tuned Basic Rate response. Input is 16 MS/s.
// The caller supplies the expected access code and the number of possible
// whole-symbol start offsets (0..144). Only match our own access code.
static inline int br_cross(const uint32_t *p) {
    int i0=bt_rx_word_i(p[0])+bt_rx_word_i(p[1]);
    int q0=bt_rx_word_q(p[0])+bt_rx_word_q(p[1]);
    int i1=bt_rx_word_i(p[8])+bt_rx_word_i(p[9]);
    int q1=bt_rx_word_q(p[8])+bt_rx_word_q(p[9]);
    return i0*q1-q0*i1;
}

static inline bool br_timed_rx(const uint32_t *iq,size_t words,unsigned slack,
            const uint8_t *expected,unsigned n,uint8_t *out,size_t capacity,unsigned *sample) {
    if(!iq || !expected || !out || n<68 || n>400 || slack>144 || capacity<n ||
       words<16*(slack+n)+6) return false;
    uint64_t sync=0;
    for(unsigned k=0;k<64;k++) sync|=(uint64_t)(expected[4+k]&1)<<k;
    int best=0,mean=0;
    const uint32_t *match=NULL;
    // Screen candidates using the last 64 bits of the ID. Score near hits
    // against analog amplitudes for symbol-center selection and DC correction.
    for(unsigned ph=0;ph<16;ph+=4) {
        uint64_t window=0;
        for(unsigned k=4;k<68+slack;k++) {
            int v=br_cross(iq+16*k+ph);
            window=(window>>1)|((uint64_t)(v>0)<<63);
            if(k<67) continue;
            uint64_t diff=window^sync;
            if(__builtin_popcount((uint32_t)diff)+__builtin_popcount((uint32_t)(diff>>32))>4) continue;
            const uint32_t *p=iq+16*(k-67)+ph;
            int score=0,sum=0;
            for(unsigned j=4;j<68;j++) {
                int z=br_cross(p+16*j);
                sum+=z;
                score+=expected[j]?z:-z;
            }
            if(score>best) {best=score; match=p; mean=sum/64;}
        }
    }
    if(!match || best<10000) return false;
    if(sample)*sample=(unsigned)(match-iq);
    // The known access code is regenerated after correlation. Decode actual
    // header and payload bits. Header/CRC validation belongs to br_finish.
    memcpy(out,expected,68);
    if(n>68) {
#ifdef ESP_PLATFORM
        extern void bt_timed_slice(const uint32_t *,uint8_t *,int,int);
        bt_timed_slice(match+16*68,out+68,n-68,mean);
#else
        for(unsigned j=68;j<n;j++) out[j]=br_cross(match+16*j)>mean;
#endif
    }
    return true;
}
static inline bool br_scheduled_rx(const uint32_t *iq,size_t words,unsigned slack,
            const uint8_t *expected,unsigned n,uint8_t *out,size_t capacity) {
    return br_timed_rx(iq,words,slack,expected,n,out,capacity,NULL);
}

// Compare the first 80 us of a reply with a quiet interval after even
// the longest EV3. Retain only aggregate ADC magnitudes and counts.
struct br_window {
    unsigned total,head,tail,noise,strong,long_signal,sync,early,late,valid;
    unsigned first,last;
};
static inline unsigned br_magnitude(const uint32_t *iq,unsigned start){
    unsigned sum=0;
    for(unsigned i=0;i<80;i++){
        uint32_t v=iq[(start+i)*16+5];
        int x=bt_rx_word_i(v),y=bt_rx_word_q(v);
        sum+=(x<0?-x:x)+(y<0?-y:y);
    }
    return sum/80;
}
static inline void br_measure(struct br_window *m,const uint32_t *iq,size_t count,
                              bool found,unsigned sample,bool valid){
    if(!m || !iq || count<560*16)return;
    unsigned head=br_magnitude(iq,72),tail=br_magnitude(iq,260),noise=br_magnitude(iq,480);
    m->total++;m->head+=head;m->tail+=tail;m->noise+=noise;
    m->strong+=head>2*noise+3;m->long_signal+=tail>2*noise+3;
    if(found){
        if(!m->sync || sample<m->first)m->first=sample;
        if(!m->sync || sample>m->last)m->last=sample;
        m->sync++;m->early+=sample<46*16;m->late+=sample>=67*16;
        m->valid+=valid;
    }
}
