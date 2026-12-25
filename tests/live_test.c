// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound between an application and a running call.
#include "live_audio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    static struct live_audio a;
    enum { MANY=3000 };
    static int16_t in[MANY],out[MANY];
    live_init(&a);
    assert(a.rate==8000 && a.play.room==LIVE_PLAY/2);
    live_rate(&a,16000);
    for(int i=0;i<MANY;i++)in[i]=(int16_t)(i*37+1);
    // Uneven pieces come out in order, also past the end of the ring and of the counters.
    atomic_store(&a.play.in,0xfffffe00u);atomic_store(&a.play.out,0xfffffe00u);
    unsigned put=0,got=0;
    for(unsigned step=1;got<200000;step=step*7%331+1){
        int16_t piece[400];
        for(unsigned i=0;i<step;i++)piece[i]=(int16_t)(put+i);
        put+=live_put(&a.play,piece,step);
        const unsigned n=live_get(&a.play,piece,(step*5)%397);
        for(unsigned i=0;i<n;i++)assert(piece[i]==(int16_t)(got+i));
        got+=n;
        assert(put-got==live_held(&a.play) && put-got<=LIVE_PLAY);
    }
    live_drop(&a.play);
    assert(!live_held(&a.play));
    // Never more than fits, and nothing taken stays in memory.
    assert(live_put(&a.play,in,MANY)==LIVE_PLAY && !live_put(&a.play,in,1));
    assert(live_get(&a.play,out,MANY)==LIVE_PLAY && !memcmp(in,out,2*LIVE_PLAY));
    for(int i=0;i<LIVE_PLAY;i++)assert(!a.play.pcm[i]);
    // Silence that waits is still silence. Sound after it counts only within reach.
    memset(in,0,sizeof in);in[300]=129;
    assert(live_quiet(&a.play,240));
    live_put(&a.play,in,400);
    assert(live_quiet(&a.play,240) && !live_quiet(&a.play,301));
    live_drop(&a.play);
    // A gap fades to silence without a jump, and is counted.
    for(int i=0;i<20;i++)in[i]=8000;
    live_put(&a.play,in,20);
    a.missed=0;
    live_play(&a,out,30);
    assert(out[19]==8000 && out[20]==7000 && a.missed==10);
    for(int i=21;i<30;i++)assert(out[i]<out[i-1] && out[i]>0);
    for(int k=0;k<4;k++)live_play(&a,out,30);
    assert(!out[29] && a.missed==130);
    // Forgetting drops what waits, once.
    live_put(&a.play,in,900);
    atomic_store(&a.forget,true);
    live_play(&a,out,30);
    assert(!live_held(&a.play) && !atomic_load(&a.forget) && !out[0]);
    // A reader that stays away loses new sound, not the order of the old.
    for(int i=0;i<40;i++)live_record(&a,in+30,30);
    assert(live_held(&a.record)==LIVE_RECORD && a.lost==40*30-LIVE_RECORD);
    // Signs come out in order. When nobody reads them, new ones are lost.
    struct br_headset_sign s;
    assert(!live_sign_get(&a,&s));
    for(unsigned round=0;round<3;round++){
        for(unsigned i=0;i<LIVE_SIGNS+5;i++)live_sign_put(&a,&(struct br_headset_sign){.kind=BR_HEADSET_SIGN_SPEAKER,.value=i});
        for(unsigned i=0;i<LIVE_SIGNS;i++)assert(live_sign_get(&a,&s) && s.kind==BR_HEADSET_SIGN_SPEAKER && s.value==i);
        assert(!live_sign_get(&a,&s));
    }
    // Only the first time counts for each step, and a step at once is still a step.
    live_reach(&a,BR_HEADSET_STEP_FOUND,0);live_reach(&a,BR_HEADSET_STEP_FOUND,900);live_reach(&a,BR_HEADSET_STEP_SOUND,2300);
    assert(a.step_ms[BR_HEADSET_STEP_FOUND]==1 && !a.step_ms[BR_HEADSET_STEP_SECURE] && a.step_ms[BR_HEADSET_STEP_SOUND]==2300);
    // A headset's calls: how many pages, the first and the last. It has given up after a while without one.
    assert(!live_calls_over(&a,9000,3000));
    live_called(&a,0);live_called(&a,4000);live_called(&a,6100);
    assert(a.calls==3 && a.call_first==1 && a.call_last==6100 && !live_calls_over(&a,9000,3000) && live_calls_over(&a,9200,3000));
    puts("Live sound: order, limits, gaps and clearing passed");
}
