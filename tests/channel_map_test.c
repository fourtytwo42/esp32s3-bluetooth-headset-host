// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bt_br/bt_bb.h"
#include "channel_map.h"
#include "hop_samples.h"
static void published(void){
    unsigned sets=sizeof hop_samples/sizeof *hop_samples;
    assert(sets>=8);
    for(unsigned s=0;s<sets;s++)for(unsigned i=0;i<64;i++)for(unsigned half=0;half<2;half++)
        assert(bt_hop_adapted(hop_samples[s].address&0xfffffff,0x10+4*i+2*half,hop_samples[s].map)==hop_samples[s].channel[i]);
}
// One call window. Percent of replies on good and on weak channels.
static void window(struct channel_map *m,unsigned from,unsigned to,unsigned good,unsigned weak){
    static uint32_t clk,r=1;
    for(unsigned i=0;i<CHANNEL_WINDOW;i++,clk+=12){
        unsigned c=bt_hop_adapted(0xa96ef25,clk&0xffffffc,m->used);
        assert(channel_used(m->used,c));
        r=r*1103515245u+12345u;
        channel_seen(m,c,(r>>16)%100<(c>=from && c<=to?weak:good));
    }
}
static unsigned count(const struct channel_map *m){
    unsigned n=0;
    for(unsigned c=0;c<79;c++)n+=channel_used(m->used,c);
    return n;
}
int main(void){
    published();
    struct channel_map m;
    uint8_t next[10];
    // All channels in use follows the basic sequence in the central's slots.
    channel_start(&m);
    assert(count(&m)==79 && !(m.used[9]&128));
    for(uint32_t clk=0;clk<4000000;clk+=68)assert(bt_hop_adapted(0x7cba955,clk&~3u,m.used)==bt_hop_connection(0x7cba955,clk&~3u));
    // Too little data, a dead link and an even loss all keep every channel.
    for(unsigned c=0;c<79;c++)channel_seen(&m,c,c<40);
    assert(!channel_next(&m,next));
    // Chance drops are harmless one at a time, so bound the average per decision.
    unsigned chance[2]={0};
    for(unsigned t=0;t<400;t++){
        channel_start(&m);window(&m,1,0,t%2?93:60,0);channel_next(&m,next);
        for(unsigned c=0;c<79;c++)chance[t%2]+=!channel_used(next,c);
    }
    assert(chance[1]<=200/2 && chance[0]<=200*4);
    channel_start(&m);window(&m,1,0,5,0);assert(!channel_next(&m,next));
    // A weak band goes, its neighbours stay, and it is tried again later.
    channel_start(&m);window(&m,44,66,90,12);
    assert(channel_next(&m,next));channel_use(&m,next);
    for(unsigned c=46;c<=64;c++)assert(!channel_used(m.used,c));
    for(unsigned c=0;c<=40;c++)assert(channel_used(m.used,c));
    for(unsigned c=70;c<79;c++)assert(channel_used(m.used,c));
    unsigned rounds=0;
    while(!channel_used(m.used,55)){
        window(&m,44,66,90,12);
        if(channel_next(&m,next))channel_use(&m,next);
        assert(++rounds<=CHANNEL_REST+1);
    }
    assert(rounds>=CHANNEL_REST-1);
    // Before its audio opens, a headset may skip 6 of every 16 frames on all
    // channels. The weak band must still stand out, and nothing else may go.
    for(unsigned weak=0;weak<2;weak++){
        channel_start(&m);
        uint32_t r=7;
        for(unsigned i=0;i<CHANNEL_SETUP;i++){
            unsigned c=bt_hop_adapted(0xa96ef25,12*i&~3u,m.used);
            r=r*1103515245u+12345u;
            channel_seen(&m,c,i%16<10 && (r>>16)%100<(weak && c<32?15:90));
        }
        assert(channel_next(&m,next)==(weak==1));
        for(unsigned c=0;c<79;c++)if(c<28)assert(channel_used(next,c)==!weak);
        else if(c>36)assert(channel_used(next,c));
    }
    // Bursts on part of the band go before any reply arrives. The idle level may differ.
    for(unsigned idle=4;idle<=12;idle+=8){
        channel_start(&m);
        uint32_t r=idle;
        for(unsigned i=0;i<400;i++){
            unsigned c=bt_hop_connection(0xa96ef25,12*i&~3u);
            r=r*1103515245u+12345u;
            channel_seen(&m,c,false);
            assert(channel_heard(&m,c,(r>>16)%100<(c<40?3:35)?60:idle+(r>>25)%3)==((r>>16)%100<(c<40?3:35)) || i<8);
        }
        memcpy(next,m.used,10);
        assert(channel_quiet(&m,next)>=30);
        for(unsigned c=0;c<34;c++)assert(channel_used(next,c));
    }
    // Frames that the headset refuses count, even if every channel answers alike.
    for(unsigned share=0;share<=30;share+=30){
        channel_start(&m);
        uint32_t r=3;
        for(unsigned i=0;i<2*CHANNEL_WINDOW;i++){
            unsigned c=bt_hop_connection(0xa96ef25,12*i&~3u);
            r=r*1103515245u+12345u;
            const bool refused=(r>>16)%100<(c>=40 && c<=63?share:2);
            channel_seen(&m,c,!refused);channel_heard(&m,c,6);
            if(refused)channel_refused(&m,c);
        }
        memcpy(next,m.used,10);
        const unsigned dropped=channel_quiet(&m,next);
        assert(share?dropped>=16:dropped<=2);
        for(unsigned c=0;c<34;c++)assert(channel_used(next,c));
    }
    // The same share everywhere is no reason to hop over fewer channels.
    for(unsigned share=0;share<=45;share+=15){
        unsigned lost=0;
        uint32_t r=share+1;
        for(unsigned t=0;t<200;t++){
            channel_start(&m);
            for(unsigned i=0;i<400;i++){
                unsigned c=bt_hop_connection(0xa96ef25,12*(i+400*t)&~3u);
                r=r*1103515245u+12345u;
                channel_seen(&m,c,false);channel_heard(&m,c,(r>>16)%100<share?60:6);
            }
            memcpy(next,m.used,10);
            lost+=channel_quiet(&m,next);
        }
        assert(lost<=200*2);
    }
    // Never fewer than the specification's 20 channels, with some margin.
    channel_start(&m);
    for(unsigned t=0;t<6;t++){
        window(&m,10,78,95,20);
        if(channel_next(&m,next))channel_use(&m,next);
        assert(count(&m)>=CHANNEL_LEAST && CHANNEL_LEAST>=20 && !(m.used[9]&128));
    }
    // Half as many packets: decide after half as many, and add them up while nothing changes. A band where a
    // third is lost takes more than one window to show, and must not take the calm ones with it.
    channel_start(&m);m.every=CHANNEL_WINDOW/2;
    unsigned decisions=0,changed=0;
    for(unsigned t=0;t<800 && !changed;t++){
        const unsigned c=t*37%79,bad=c>=30 && c<50;
        channel_seen(&m,c,!(bad && t%3==0));
        if(!channel_ready(&m,true))continue;
        decisions++;
        assert(m.seen<=2*CHANNEL_WINDOW);
        changed=channel_next(&m,next);
    }
    assert(changed && decisions>=1 && decisions<=4 && !channel_used(next,40) && channel_used(next,10) && channel_used(next,70));
    assert(!m.seen && !m.judged);
    // The new map takes over on time once acknowledged. Until then, try both.
    struct channel_plan p={0};
    channel_start(&m);
    memcpy(next,m.used,10);next[3]=0;
    channel_plan(&p,next,1000);
    assert(!channel_due(&p,&m,999,0) && channel_used(m.used,24) && p.waiting);
    assert(channel_due(&p,&m,1000,1)==p.map);
    assert(!channel_due(&p,&m,1012,0) && p.waiting);
    p.acked=true;
    assert(!channel_due(&p,&m,1024,0) && !p.waiting && !channel_used(m.used,24));
    channel_plan(&p,next,3000);p.acked=true;
    assert(!channel_due(&p,&m,2999,1) && p.waiting);
    // An eSCO frame and its repeat use both maps until the switch. A peer that moves early is followed.
    assert(!channel_between(&p,3000) && channel_between(&p,2999));
    assert(channel_esco(&p,&m,2900,false)==m.used && channel_esco(&p,&m,2900,true)==p.map);
    assert(channel_esco(&p,&m,3000,false)==p.map && channel_esco(&p,&m,3000,true)==p.map);
    channel_esco_seen(&p,false);channel_esco_seen(&p,false);channel_esco_seen(&p,true);
    channel_esco_seen(&p,false);channel_esco_seen(&p,false);
    assert(!p.early);
    channel_esco_seen(&p,false);
    assert(p.early && channel_esco(&p,&m,2900,false)==p.map && channel_esco(&p,&m,2900,true)==m.used);
    p.acked=false;
    assert(channel_esco(&p,&m,2900,false)==m.used && channel_esco(&p,&m,2900,true)==m.used);
    channel_plan(&p,next,4000);p.acked=true;
    assert(p.early && channel_esco(&p,&m,3500,false)==p.map);
    p.waiting=false;
    assert(channel_esco(&p,&m,3500,false)==m.used && channel_esco(&p,&m,3500,true)==m.used);
    puts("Adapted hopping matches the published samples. Channel selection passed");
}
