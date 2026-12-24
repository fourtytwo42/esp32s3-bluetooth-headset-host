// SPDX-License-Identifier: AGPL-3.0-or-later
// Bounded record of one synchronous trial. No addresses, keys or payloads.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { SCO_TRACE_MAX=1600, SCO_LONG_FRAMES=2560 };
enum sco_kind { SCO_EV_POLL, SCO_EV_VOICE, SCO_EV_LISTEN };
enum { SCO_RX_SYNC=1, SCO_RX_VALID=2, SCO_RX_ARQN=4, SCO_RX_SEQN=8, SCO_RX_CRC=16 };
struct sco_event {
    uint32_t tick;              // 312.5 us units since the connection started
    uint16_t sample;            // access code position in the capture
    uint8_t channel,slot;       // return channel, central's slot modulo six
    uint8_t kind,flags,type,lt;
    uint8_t head,tail,noise;    // clipped average ADC magnitudes
    uint8_t begin,end;          // strongest burst, in 8 us bins. Equal if absent
    uint8_t weak;               // uncertain bits in the reply
    int8_t offset;              // carrier of that burst from the tuned channel, 100 kHz units
};
struct sco_trace {
    unsigned count,dropped;
    unsigned room;
    struct sco_event *event;    // space for `room` events. Without any, all are dropped.
};
static inline uint8_t sco_clip(unsigned v){return v>255?255:v;}
static inline void sco_trace_add(struct sco_trace *t,const struct sco_event *e){
    if(t->count<t->room)t->event[t->count++]=*e;
    else t->dropped++;
}
// Edges of the longest burst in per-bin magnitudes. One weak bin may be a
// phase artefact, so it doesn't split a burst. Bins are eight symbols long.
static inline void sco_edges(const uint16_t *bin,unsigned n,unsigned threshold,
                             uint8_t *begin,uint8_t *end){
    unsigned from=0,last=0,best=0;
    bool open=false;
    *begin=*end=0;
    for(unsigned i=0;i<n;i++){
        if(bin[i]<=threshold)continue;
        if(!open || i-last>2){from=i;open=true;}
        last=i;
        if(i+1-from>best){best=i+1-from;*begin=from;*end=i+1;}
    }
}
// Two-way check. Some headsets open audio seconds after accepting the link,
// so everything is timed in frames of 3.75 ms since their first HV3.
enum { TALK_WAIT=2700, TALK_FRAMES=5600, TALK_BLOCK=80, TALK_LIMIT=TALK_WAIT+TALK_FRAMES };
// 0 = silence, otherwise PCM samples per period: 8 is 1 kHz, 16 is 500 Hz.
// Three high beeps, then a gap to speak in, then two low ones and a gap.
static inline unsigned talk_tone(unsigned frame){
    if(frame>=267 && frame<1067)return (frame-267)%267<107?8:0;
    if(frame>=3200 && frame<3734)return (frame-3200)%267<107?16:0;
    return 0;
}
// A control poll replaces one outgoing HV3 frame, which is audible inside a
// sound. Wait for silence, but let the headset deliver commands eventually.
enum { POLL_GAP=128, POLL_LIMIT=1024 };
static inline bool sco_poll_due(unsigned since,bool quiet){
    return since>=(quiet?POLL_GAP:POLL_LIMIT);
}
// Silent now and for the next 30 ms.
static inline bool talk_quiet(unsigned frame){
    return !talk_tone(frame) && !talk_tone(frame+8);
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
