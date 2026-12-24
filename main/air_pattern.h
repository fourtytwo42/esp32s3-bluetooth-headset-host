// SPDX-License-Identifier: AGPL-3.0-or-later
// A known payload for every outgoing HV3 frame, so a bench peer that hands
// over raw SCO data can count each wrong bit. See tools/air_peer.py.
#pragma once
#include <stdint.h>
enum { AIR_BYTES=30, AIR_REPLY=0x5a, AIR_PERIOD=16384 };      // the peer sends this byte back all the time
static inline void air_frame(uint32_t index,uint8_t *out){
    uint32_t x=(index+1)*2654435761u;
    for(unsigned i=0;i<AIR_BYTES;i++){
        x^=x<<13;x^=x>>17;x^=x<<5;
        out[i]=x>>24;
    }
}
// Wrong bits in a received 30-byte reply.
static inline unsigned air_errors(const uint8_t *in){
    unsigned wrong=0;
    for(unsigned i=0;i<AIR_BYTES;i++)wrong+=__builtin_popcount(in[i]^AIR_REPLY);
    return wrong;
}
// Transmit steps to compare within one run, 64 frames at a time.
static inline unsigned air_step(uint32_t index){
    static const uint8_t steps[]={3,6,8,10,12};
    return steps[index/64%5];
}
