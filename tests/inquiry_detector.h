// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_bb.h"
#include "bt_br/bt_rx.h"

// Correlate only the public General Inquiry Access Code. No packet extraction.
// Offset is in MHz relative to the existing Wi-Fi receiver's center frequency.
// A 16-entry oscillator removes integer MHz offsets at 16 MS/s.
static const int16_t osc16[16]={128,118,91,49,0,-49,-91,-118,-128,-118,-91,-49,0,49,91,118};

static unsigned giac_errors(const uint32_t *samples,unsigned count,int offset) {
    int prev_i=0,prev_q=0,old_i[2]={0},old_q[2]={0};
    uint64_t shift[4]={0};
    uint64_t sync=bt_sync_word(BT_LAP_GIAC);
    unsigned best=64,phase=0;
    for(unsigned k=0;k+4<=count;k+=4) {
        int i=0,q=0;
        for(unsigned j=0;j<4;j++) {
            int a=bt_rx_word_i(samples[k+j]),b=bt_rx_word_q(samples[k+j]);
            int cs=osc16[phase],sn=osc16[(phase+12)&15];
            i+=a*cs+b*sn;
            q+=b*cs-a*sn;
            phase=(phase+(unsigned)offset)&15;
        }
        // Eight-sample moving sum at 4 MS/s. Bound cross products to int32.
        unsigned p=(k>>2)&3;
        int x=(prev_i+i)/32,y=(prev_q+q)/32;
        prev_i=i; prev_q=q;
        int cross=old_i[p&1]*y-old_q[p&1]*x;
        old_i[p&1]=x; old_q[p&1]=y;
        shift[p]=(shift[p]>>1)|((uint64_t)(cross>0)<<63);
        if(k<64*16) continue;
        uint64_t diff=shift[p]^sync;
        unsigned err=__builtin_popcount((uint32_t)diff);
        if(err<=7 || err>=25) {
            err+=__builtin_popcount((uint32_t)(diff>>32));
            if(err>32) err=64-err; // Either IQ convention
            if(err<best) best=err;
        }
    }
    return best;
}
