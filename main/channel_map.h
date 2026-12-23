// SPDX-License-Identifier: AGPL-3.0-or-later
// Which of the 79 channels a call should use, from the replies it gets.
// Hopping over a busy or faded band loses voice that HV3 cannot repair.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
    CHANNEL_WINDOW=200,     // voice frames per decision, 0.75 s of HV3
    CHANNEL_SETUP=800,      // before voice, when many headsets answer part of the time
    CHANNEL_LEAST=24,       // the specification's minimum is 20
    CHANNEL_REST=12,        // decisions before a dropped channel is tried again
    CHANNEL_SPAN=4          // neighbours on each side share their counts
};
struct channel_map {
    uint8_t used[10],rest[79];
    uint16_t n[79],ok[79];
    unsigned seen;
    unsigned percent;       // replies in the last complete window
};
static inline bool channel_used(const uint8_t *map,unsigned c){return map[c/8]>>(c%8)&1;}
static inline void channel_clear(struct channel_map *m){
    memset(m->n,0,sizeof m->n);memset(m->ok,0,sizeof m->ok);m->seen=0;
}
static inline void channel_start(struct channel_map *m){
    memset(m,0,sizeof *m);
    memset(m->used,255,10);
    m->used[9]=127;
}
static inline void channel_seen(struct channel_map *m,unsigned c,bool ok){
    if(c>78)return;
    m->n[c]++;m->ok[c]+=ok;m->seen++;
}
static inline void channel_use(struct channel_map *m,const uint8_t *map){
    memcpy(m->used,map,10);
    channel_clear(m);
}
// True if 'next' differs enough from the current map to be worth a switch.
// Call it after CHANNEL_WINDOW results, or CHANNEL_SETUP before voice arrives.
// Channels are compared with the better ones in the same window, so a loss
// that hits every channel alike changes nothing.
static inline bool channel_next(struct channel_map *m,uint8_t *next){
    memcpy(next,m->used,10);
    if(m->seen<CHANNEL_WINDOW)return false;
    unsigned rate[79],size[79],order[79],known=0,total=0,used=0,changed=0;
    for(unsigned c=0;c<79;c++){
        unsigned n=0,ok=0;
        for(unsigned x=c<CHANNEL_SPAN?0:c-CHANNEL_SPAN;x<79 && x<=c+CHANNEL_SPAN;x++){n+=m->n[x];ok+=m->ok[x];}
        total+=m->ok[c];
        used+=channel_used(m->used,c);
        size[c]=n;rate[c]=n?256*ok/n:0;
        if(!channel_used(m->used,c) || n<8)continue;
        unsigned i=known++;
        for(;i && rate[order[i-1]]>rate[c];i--)order[i]=order[i-1];
        order[i]=c;
    }
    m->percent=100*total/m->seen;
    unsigned good=known?rate[order[known*3/4]]:0;
    if(known<CHANNEL_LEAST || good<77){channel_clear(m);return false;}
    for(unsigned c=0;c<79;c++){
        if(channel_used(m->used,c) || !m->rest[c] || --m->rest[c])continue;
        next[c/8]|=1u<<(c%8);used++;changed++;
    }
    // Worst first. Ignore a gap that chance could explain.
    for(unsigned i=0;i<known && used>CHANNEL_LEAST;i++){
        unsigned c=order[i],gap=good-rate[c];
        if(10*rate[c]>=7*good || gap*gap*size[c]<=9*good*(256-good))continue;
        next[c/8]&=~(1u<<(c%8));
        m->rest[c]=CHANNEL_REST;
        used--;changed++;
    }
    channel_clear(m);
    if(changed<3){
        // Too small to announce. Undo the bookkeeping as well.
        for(unsigned c=0;c<79;c++)if(channel_used(next,c)!=channel_used(m->used,c))
            m->rest[c]=channel_used(m->used,c)?0:1;
        return false;
    }
    return true;
}
// A map announced to the headset and the clock tick at which both switch.
struct channel_plan { uint8_t map[10]; unsigned at; bool waiting,acked; };
static inline void channel_plan(struct channel_plan *p,const uint8_t *map,unsigned at){
    memcpy(p->map,map,10);
    p->at=at;p->waiting=true;p->acked=false;
}
// Call before each exchange. NULL means use m->used. Past the switch without
// an acknowledgement we can't know which map the headset has, so alternate.
static inline const uint8_t *channel_due(struct channel_plan *p,struct channel_map *m,
                                         unsigned tick,unsigned turn){
    if(!p->waiting || tick<p->at)return NULL;
    if(!p->acked)return turn&1?p->map:NULL;
    channel_use(m,p->map);
    p->waiting=false;
    return NULL;
}
