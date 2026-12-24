// SPDX-License-Identifier: AGPL-3.0-or-later
// Decode an HV3 frame whose bits are only partly known. One sample takes eight
// CVSD bits, and another transmitter often hits a few milliseconds' worth, so
// keep the rest. The missing samples repeat the last pitch period. They pass
// through the CVSD state as bits, so the decoder joins the parts smoothly.
#pragma once
#include "conceal.h"
#include "cvsd.h"

#pragma GCC push_options
#pragma GCC optimize("O2")
enum { REPAIR_ALL=0x3fffffff, REPAIR_DELAY=6 };     // the decoder's filter delays the output 6 samples
struct repair {
    struct conceal c;       // past and period. Its frame counters are not used here.
    unsigned run;           // samples missing so far
    int16_t last;           // last sample put in their place
};
// Samples to replace, from the uncertain bits in each. Lone uncertain bits are noise, and
// CVSD hardly hears those.
static inline uint32_t repair_mask(const uint8_t doubt[30]){
    uint32_t bad=0;
    for(unsigned i=0;i<30;i++){
        const bool near=(i && doubt[i-1]>=3) || (i<29 && doubt[i+1]>=3);
        if(doubt[i]>=3 || (doubt[i] && near))bad|=1u<<i;
    }
    // Too little left to trust: noise that happens to look clean here and there.
    return __builtin_popcount(bad)>=20?REPAIR_ALL:bad;
}
static inline void repair_frame(struct repair *r,struct cvsd *rx,const uint8_t octets[30],uint32_t bad,int16_t pcm[30]){
    bool searched=false;
    int16_t *past=r->c.past;
    for(unsigned i=0;i<30;){
        const bool lost=bad>>i&1;
        unsigned n=1;
        while(i+n<30 && (bad>>(i+n)&1)==lost)n++;
        if(!lost){
            cvsd_decode(rx,octets+i,pcm+i,n);
            r->run=0;
        }else{
            if(!r->run && !searched){conceal_search(&r->c);searched=true;}
            enum { FULL=PLC_FADE*PLC_FRAME };
            int16_t want[30];
            uint8_t code[30];
            for(unsigned k=0;k<n;k++){
                const int at=(int)(r->run+k);
                const int v=r->c.period[(at+REPAIR_DELAY)%(int)r->c.lag];
                want[k]=at>=FULL?0:(int16_t)(v*(FULL-at)/FULL);
            }
            struct cvsd encoder=*rx;
            encoder.previous=r->run?r->last:want[0];
            cvsd_encode(&encoder,want,code,n);
            r->last=want[n-1];
            cvsd_decode(rx,code,pcm+i,n);
            r->run+=n;
        }
        memmove(past,past+n,(PLC_HISTORY-n)*sizeof *past);
        memcpy(past+PLC_HISTORY-n,pcm+i,n*sizeof *pcm);
        i+=n;
    }
}
#pragma GCC pop_options
