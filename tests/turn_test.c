// SPDX-License-Identifier: AGPL-3.0-or-later
#include "wifi_turn.h"
#include <assert.h>
#include <stdio.h>
int main(void){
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
