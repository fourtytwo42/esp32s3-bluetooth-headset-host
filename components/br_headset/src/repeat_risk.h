#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
// A repeat that is sent before the reply can be read costs radio time that Wi-Fi needs as well. Losses come back
// on the same channels and close together, so spend the repeats there: about one frame in RISK_SHARE.
enum { RISK_SHARE=5, RISK_LEAST=3000, RISK_UNKNOWN=300 };
struct repeat_risk {
    uint16_t channel[79],recent;        // share of frames lost, 65536 for all
    int32_t limit;                      // repeat at or above this
};
static inline void risk_init(struct repeat_risk *r){memset(r,0,sizeof *r);r->limit=RISK_LEAST;}
static inline bool risk_choose(struct repeat_risk *r,unsigned channel){
    if(channel>=79)return false;
    const bool yes=(int32_t)r->channel[channel]+r->recent>=r->limit;
    // The limit settles where the wanted share of the frames is above it.
    r->limit+=yes?512*(RISK_SHARE-1):-512;
    if(r->limit<RISK_LEAST)r->limit=RISK_LEAST;
    return yes;
}
// What the reply said about the first try. Without a readable reply we don't know, and drift to a middle value.
static inline void risk_learn(struct repeat_risk *r,unsigned channel,bool known,bool lost){
    if(channel>=79)return;
    int32_t c=r->channel[channel],a=r->recent;
    const int32_t v=lost?65535:0;
    if(known){c+=(v-c)/4;a+=(v-a)/4;}
    else c+=(65535*RISK_UNKNOWN/1000-c)/16;
    r->channel[channel]=(uint16_t)c;r->recent=(uint16_t)a;
}
