// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "sco_trace.h"
#include "echo.h"
static uint8_t store[ECHO_BLOCKS][ECHO_BLOCK][30];
// Speak a different tone in each round and return how well the reply matches it.
static double round_trip(unsigned lose,int level,unsigned *beeps){
    struct echo e={.ready=true};
    for(unsigned i=0;i<ECHO_BLOCKS;i++)e.block[i]=&store[i];
    double worst=1;
    static int16_t heard[ECHO_FRAMES*30];
    *beeps=0;
    for(unsigned f=0;f<TALK_FRAMES;f++){
        int16_t out[30],in[30];
        echo_generate(&e,f,out);
        const unsigned at=f%ECHO_ROUND,round=f/ECHO_ROUND;
        for(int i=0;i<30;i++)assert(abs(out[i])<=ECHO_PEAK+ECHO_PEAK/28);
        if(echo_beep(f))(*beeps)++;
        else if(round>=ECHO_ROUNDS || at-ECHO_PLAY>=ECHO_FRAMES)for(int i=0;i<30;i++)assert(!out[i]);
        if(round<ECHO_ROUNDS && at-ECHO_PLAY<ECHO_FRAMES)memcpy(heard+(at-ECHO_PLAY)*30,out,sizeof out);
        // The microphone hears silence outside the time to speak.
        for(int i=0;i<30;i++)in[i]=at-ECHO_RECORD<ECHO_FRAMES?(int16_t)(level*sin((round+2)*0.2*((at-ECHO_RECORD)*30+i))):0;
        if(!lose || f*7919%100>=lose)echo_store(&e,f,in);
        if(round<ECHO_ROUNDS && at==ECHO_PLAY+ECHO_FRAMES-1){
            double xx=0,yy=0,c=0,s=0;
            for(unsigned n=900;n<ECHO_FRAMES*30;n++){
                const double w=(round+2)*0.2*n;
                yy+=(double)heard[n]*heard[n];c+=heard[n]*cos(w);s+=heard[n]*sin(w);xx+=.5;
            }
            const double match=sqrt((c*c+s*s)/(xx*yy));
            if(match<worst)worst=match;
        }
    }
    assert(e.stored[0]==e.played[0] && e.stored[1]==e.played[1] && (lose || e.stored[1]==ECHO_FRAMES));
    return worst;
}
int main(void){
    assert(ECHO_ROUND*ECHO_ROUNDS<=TALK_FRAMES && ECHO_RECORD+ECHO_FRAMES<ECHO_REPLY && ECHO_PLAY+ECHO_FRAMES<ECHO_ROUND);
    for(int x=-32768;x<32768;x++){
        const int want=x>ECHO_PEAK?ECHO_PEAK:x<-ECHO_PEAK?-ECHO_PEAK:x,got=echo_unpack(echo_pack(x));
        assert(abs(got-want)<=4+abs(want)/28 && abs(got)<=ECHO_PEAK+ECHO_PEAK/28);
    }
    unsigned beeps;
    double clean=round_trip(0,3000,&beeps),lossy=round_trip(18,3000,&beeps);
    assert(beeps==2*(ECHO_BEEP+2*ECHO_SHORT) && clean>.99 && lossy>.85);
    round_trip(0,32000,&beeps);         // a shout is limited
    // Polls find room in every gap and stay out of speech, whatever frame the headset starts on.
    for(unsigned first=0;first<POLL_GAP;first++){
        unsigned last=0,forced=0,polls=0;
        for(unsigned sent=0;sent<first+TALK_FRAMES;sent++){
            const bool quiet=sent<first || echo_quiet(sent-first);
            if(!sco_poll_due(sent-last,quiet))continue;
            last=sent;polls++;forced+=!quiet;
        }
        assert(polls>=6 && forced<=4);
    }
    struct echo none={0};
    int16_t pcm[30];
    memset(pcm,0,sizeof pcm);
    echo_store(&none,ECHO_RECORD,pcm);echo_generate(&none,ECHO_CUE,pcm);
    assert(!pcm[3] && !none.stored[0]);
    printf("Echo checks passed, match %.3f, with 18%% of the frames lost %.3f\n",clean,lossy);
}
