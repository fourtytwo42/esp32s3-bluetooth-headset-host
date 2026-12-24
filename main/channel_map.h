// SPDX-License-Identifier: AGPL-3.0-or-later
// Which of the 79 channels a call should use, from the replies it gets and
// from bursts of other transmitters heard after each reply.
// Hopping over a busy or faded band loses voice that HV3 cannot repair.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
    CHANNEL_WINDOW=200,     // voice frames per decision, 0.75 s of HV3
    CHANNEL_SETUP=800,      // before voice, when many headsets answer part of the time
    CHANNEL_LEAST=24,       // the specification's minimum is 20
    CHANNEL_CLEAR=32,       // bursts alone never leave fewer than this
    CHANNEL_REST=12,        // decisions before a dropped channel is tried again
    CHANNEL_SPAN=4          // neighbours on each side share their counts
};
struct channel_map {
    uint8_t used[10],rest[79];
    uint16_t n[79],ok[79],busy[79];
    unsigned level;         // typical level of an idle channel, times 16
    unsigned seen;
    unsigned every,judged;  // results between decisions if fewer than CHANNEL_WINDOW, and how many the last one saw
    unsigned percent;       // replies in the last complete window
};
static inline bool channel_used(const uint8_t *map,unsigned c){return map[c/8]>>(c%8)&1;}
static inline void channel_clear(struct channel_map *m){
    memset(m->n,0,sizeof m->n);memset(m->ok,0,sizeof m->ok);
    memset(m->busy,0,sizeof m->busy);m->seen=m->judged=0;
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
// Level in the part of a slot where neither side of this link sends. A slow
// median follows the receiver's own noise, so rare strong bursts don't move it.
static inline bool channel_heard(struct channel_map *m,unsigned c,unsigned level){
    if(c>78)return false;
    if(!m->level)m->level=16*(level<16?level:16);
    else if(16*level>m->level)m->level++;
    else if(16*level<m->level)m->level--;
    bool busy=16*level>2*m->level+16*6;
    m->busy[c]+=busy;
    return busy;
}
// The headset answered, but had not received our frame. Its own surroundings are to blame, so this
// counts like a burst: no other channel's replies can hide it.
static inline void channel_refused(struct channel_map *m,unsigned c){ if(c<79)m->busy[c]++; }
static inline void channel_use(struct channel_map *m,const uint8_t *map){
    memcpy(m->used,map,10);
    channel_clear(m);
}
// Drop the channels with clearly more bursts than the quietest eighth. This
// needs no replies, so it also works before a headset opens its audio.
static inline unsigned channel_quiet(struct channel_map *m,uint8_t *next){
    unsigned rate[79],size[79],order[79],known=0,used=0,dropped=0;
    for(unsigned c=0;c<79;c++){
        unsigned n=0,busy=0;
        for(unsigned x=c<CHANNEL_SPAN?0:c-CHANNEL_SPAN;x<79 && x<=c+CHANNEL_SPAN;x++){n+=m->n[x];busy+=m->busy[x];}
        used+=channel_used(next,c);
        size[c]=n;rate[c]=n?256*busy/n:0;
        if(!channel_used(next,c) || n<8)continue;
        unsigned i=known++;
        for(;i && rate[order[i-1]]<rate[c];i--)order[i]=order[i-1];
        order[i]=c;
    }
    if(known<CHANNEL_LEAST)return 0;
    unsigned quiet=rate[order[known-1-known/8]];
    if(quiet<10)quiet=10;       // 4%: beacons and chance
    for(unsigned i=0;i<known && used>CHANNEL_CLEAR;i++){
        unsigned c=order[i];
        if(rate[c]<=2*quiet+26)break;       // twice as bad and 10 points more
        unsigned gap=rate[c]-quiet;
        if(gap*gap*size[c]<=9*quiet*(256-quiet))continue;
        next[c/8]&=~(1u<<(c%8));
        m->rest[c]=CHANNEL_REST;
        used--;dropped++;
    }
    return dropped;
}
// Packets of double size are half as many, so decide after fewer, and keep counting while nothing changes.
static inline bool channel_ready(const struct channel_map *m,bool voice){
    if(!m->every)return m->seen>=(voice?CHANNEL_WINDOW:CHANNEL_SETUP);
    return m->seen-m->judged>=(voice?m->every:4*m->every);
}
// True if 'next' differs enough from the current map to be worth a switch.
// Call it after CHANNEL_WINDOW results, or CHANNEL_SETUP before voice arrives.
// Channels are compared with the better ones in the same window, so a loss
// that hits every channel alike changes nothing.
static inline bool channel_next(struct channel_map *m,uint8_t *next){
    memcpy(next,m->used,10);
    if(m->seen<(m->every?m->every:CHANNEL_WINDOW))return false;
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
    if(known<CHANNEL_LEAST){channel_clear(m);return false;}
    bool answered=good>=77;
    for(unsigned c=0;c<79;c++){
        if(channel_used(m->used,c) || !m->rest[c] || --m->rest[c])continue;
        next[c/8]|=1u<<(c%8);used++;changed++;
    }
    // Bursts first: they say why replies are missing, and replies alone can mislead
    // while the headset is still starting. Then the worst replies. Ignore a gap
    // that chance could explain.
    unsigned bursts=channel_quiet(m,next);
    used-=bursts;changed+=bursts;
    for(unsigned i=0;answered && i<known && used>CHANNEL_LEAST;i++){
        unsigned c=order[i],gap=good-rate[c];
        if(!channel_used(next,c) || 10*rate[c]>=7*good || gap*gap*size[c]<=9*good*(256-good))continue;
        next[c/8]&=~(1u<<(c%8));
        m->rest[c]=CHANNEL_REST;
        used--;changed++;
    }
    if(m->every && changed<3 && m->seen<2*CHANNEL_WINDOW)m->judged=m->seen;
    else channel_clear(m);
    if(changed<3){
        // Too small to announce. Undo the bookkeeping as well.
        for(unsigned c=0;c<79;c++)if(channel_used(next,c)!=channel_used(m->used,c))
            m->rest[c]=channel_used(m->used,c)?0:1;
        return false;
    }
    return true;
}
// A map announced to the headset and the clock tick at which both switch.
struct channel_plan {
    uint8_t map[10]; unsigned at; bool waiting,acked;
    bool early;             // this peer moves its eSCO frames as soon as it hears of a map
    uint8_t strikes;
};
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
// Between the acknowledgement and the switch, some controllers already use the new map for
// eSCO while their other packets still wait. Follow whichever this peer turns out to do.
static inline bool channel_between(const struct channel_plan *p,unsigned tick){
    return p->waiting && p->acked && tick<p->at;
}
// The map for an eSCO frame at this tick, or for its repeat, which gets the other one.
static inline const uint8_t *channel_esco(const struct channel_plan *p,const struct channel_map *m,
                                          unsigned tick,bool repeat){
    if(p->waiting && p->acked && tick>=p->at)return p->map;
    return channel_between(p,tick) && p->early!=repeat?p->map:m->used;
}
// Report first tries whose channel depends on the map. Three misses in a row change our mind.
static inline void channel_esco_seen(struct channel_plan *p,bool answered){
    if(answered)p->strikes=0;
    else if(++p->strikes>=3){p->early=!p->early;p->strikes=0;}
}
