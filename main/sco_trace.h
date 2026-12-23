// SPDX-License-Identifier: AGPL-3.0-or-later
// Bounded record of one synchronous trial. No addresses, keys or payloads.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { SCO_TRACE_MAX=3300, SCO_LONG_FRAMES=2560 };
enum sco_kind { SCO_EV_POLL, SCO_EV_VOICE, SCO_EV_LISTEN };
enum { SCO_RX_SYNC=1, SCO_RX_VALID=2, SCO_RX_ARQN=4, SCO_RX_SEQN=8, SCO_RX_CRC=16 };
struct sco_event {
    uint32_t tick;              // 312.5 us units since the connection started
    uint16_t sample;            // access code position in the capture
    uint8_t channel,slot;       // return channel, central's slot modulo six
    uint8_t kind,flags,type,lt;
    uint8_t head,tail,noise;    // clipped average ADC magnitudes
};
struct sco_trace {
    unsigned count,dropped;
    struct sco_event event[SCO_TRACE_MAX];
};
static inline uint8_t sco_clip(unsigned v){return v>255?255:v;}
static inline void sco_trace_add(struct sco_trace *t,const struct sco_event *e){
    if(t->count<SCO_TRACE_MAX)t->event[t->count++]=*e;
    else t->dropped++;
}
// Extra slots added to the agreed offset. Six seconds in the negotiated
// slot separate a slow audio start from a phase error. Then move real HV3
// to both other even slots, and finish at the agreed one.
static inline unsigned sco_sweep(unsigned sent){
    return sent<1600?0:sent<2000?2:sent<2400?4:0;
}
// For each kind and slot: total, access codes, valid headers, voice types,
// NULLs, positive ACKs, and windows with energy where a payload would be.
// 'dark' has payload energy but no valid header in the same window.
struct sco_cell { unsigned n,sync,valid,voice,null,ack,lengthy,dark; };
static inline void sco_tabulate(const struct sco_trace *t,unsigned from,unsigned to,
                                struct sco_cell out[3][6]){
    memset(out,0,sizeof(struct sco_cell)*18);
    for(unsigned i=from;i<to && i<t->count;i++){
        const struct sco_event *e=&t->event[i];
        if(e->kind>2 || e->slot>5)continue;
        struct sco_cell *c=&out[e->kind][e->slot];
        bool valid=(e->flags&SCO_RX_VALID)!=0,lengthy=e->tail>2*e->noise+3;
        c->n++;c->sync+=(e->flags&SCO_RX_SYNC)!=0;c->valid+=valid;
        if(valid){
            c->voice+=e->type==7;c->null+=e->type==0;
            c->ack+=(e->flags&SCO_RX_ARQN)!=0;
        }
        c->lengthy+=lengthy;c->dark+=lengthy && !valid;
    }
}
