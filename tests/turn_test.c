// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../main/repeat_risk.h"
#include "wifi_turn.h"
#include <assert.h>
#include <stdio.h>
// Repeats go where the losses are, keep to their share, and stop when nothing is lost.
static void risk_test(void){
    struct repeat_risk r;risk_init(&r);
    unsigned seed=7,sent=0,lost=0,hit=0;
    for(unsigned i=0;i<20000;i++){
        seed=seed*1103515245u+12345u;
        const unsigned channel=(seed>>16)%79;
        seed=seed*1103515245u+12345u;
        const bool bad=(seed>>16)%100<(channel<8?50u:1u),yes=risk_choose(&r,channel);
        if(i>4000){sent+=yes;lost+=bad;hit+=yes && bad;}
        risk_learn(&r,channel,i%4!=0,bad);
    }
    assert(sent>16000/8 && sent<16000/4 && hit*10>lost*6);
    risk_init(&r);sent=0;
    for(unsigned i=0;i<4000;i++){sent+=risk_choose(&r,i%79);risk_learn(&r,i%79,true,false);}
    assert(!sent && !risk_choose(&r,79));
    risk_init(&r);sent=0;                       // everything lost: still no more than the share
    for(unsigned i=0;i<4000;i++){sent+=risk_choose(&r,i%79);risk_learn(&r,i%79,true,true);}
    assert(sent<4000/4);
}
int main(void){
    risk_test();
    struct wifi_turn off={0};
    for(unsigned i=0;i<1000;i++)assert(!turn_due(&off,i,0));
    struct wifi_turn even={.every=64};
    unsigned n=0;
    for(unsigned i=0;i<16000;i++)n+=turn_due(&even,i,-1);
    assert(n==249 && even.count==n && !even.aimed);
    // Aimed: whatever the starting phase and the drift between the clocks, most turns meet a beacon.
    unsigned worst=100,longest=0;
    for(int start=0;start<BEACON_US;start+=700)for(int ppm=-40;ppm<=40;ppm+=20){
        struct wifi_turn t={.every=200,.aim=true};
        unsigned last=0;
        for(unsigned i=0;i<16000;i++){
            const int64_t us=start+(int64_t)i*TURN_PERIOD+(int64_t)i*TURN_PERIOD*ppm/1000000;
            if(!turn_due(&t,i,(int)(us%BEACON_US)))continue;
            if(last && i-last>longest)longest=i-last;
            last=i;
        }
        assert(t.count>=16000/400-1 && t.count<=16000/200);
        if(100*t.aimed/t.count<worst)worst=100*t.aimed/t.count;
    }
    assert(worst>=90 && longest<=400);
    struct wifi_turn blind={.every=200,.aim=true};
    n=0;
    for(unsigned i=0;i<16000;i++)n+=turn_due(&blind,i,-1);
    assert(n==39 && !blind.aimed);
    struct wifi_turn fast={.every=32};
    for(unsigned i=0;i<16000;i++){fast.hurry=i>=8000 && i<8800;turn_due(&fast,i,-1);}
    assert(fast.hurried>=95 && fast.hurried<=100 && fast.count>=570 && fast.count<=580);
    printf("Synthetic Wi-Fi turns: at least %u%% aimed ones meet a beacon, at most %u frames apart\n",worst,longest);
}
