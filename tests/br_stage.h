// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "central.h"
#include <string.h>

// 240 MHz S3, 40 MS/s, BR only. Keep the upstream end padding and replace
// each 84-cycle bank transition with 14 zero samples. No DAC register access.
enum { BR_SPS=40, BR_GUARD=2*(256+14), BR_MAX_WORDS=16380,
       BR_TICKS_PER_SAMPLE=6, BR_HALF_SLOT_CYCLES=75000 };
struct br_burst {
    uint32_t offset_cycles;
    uint16_t words;
    uint8_t channel;
};
typedef void (*br_render_fn)(const uint8_t *bits,unsigned n,uint32_t *bank);

static inline size_t br_stage_packet(const uint8_t *bits,size_t n,
                                     uint32_t *bank,size_t capacity,br_render_fn render) {
    if(!bits || n<68 || n>400 || !bank || ((uintptr_t)bank&15) || !render) return 0;
    size_t words=n*BR_SPS+BR_GUARD;
    if(words>BR_MAX_WORDS || words>capacity) return 0;
    for(size_t i=0;i<n;i++) if(bits[i]>1) return 0;
    render(bits,(unsigned)n,bank);
    memset(bank+n*BR_SPS,0,BR_GUARD*sizeof(*bank));
    return words;
}

// The two ID transmissions reuse one waveform. The second starts exactly
// 312.5 us later. A missed reservation invalidates the complete round.
static inline bool br_stage_round(const struct br_round *r,uint32_t *bank,size_t capacity,
                                   br_render_fn render,struct br_burst bursts[2]) {
    if(!r || !bursts || (r->count!=1 && r->count!=2) || (r->tick&3) ||
       (r->count==2 && r->length!=68)) return false;
    for(unsigned i=0;i<r->count;i++) {
        if(r->tx[i]>=79 || r->rx[i]>=79) return false;
    }
    size_t n=br_stage_packet(r->bits,r->length,bank,capacity,render);
    if(!n) return false;
    for(unsigned i=0;i<r->count;i++) {
        bursts[i]=(struct br_burst){.offset_cycles=i*BR_HALF_SLOT_CYCLES,.words=n,.channel=r->tx[i]};
    }
    if(r->count==1) bursts[1]=(struct br_burst){0};
    return true;
}
