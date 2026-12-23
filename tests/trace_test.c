// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include "sco_trace.h"
static struct sco_trace t;
int main(void){
    struct sco_cell c[3][6];
    // Real HV3 must visit all three even phases and return to the first.
    unsigned seen[3]={0};
    for(unsigned i=0;i<SCO_LONG_FRAMES;i++){
        assert(sco_sweep(i)%2==0 && sco_sweep(i)<6);
        seen[sco_sweep(i)/2]++;
    }
    assert(seen[0]==1760 && seen[1]==400 && seen[2]==400 && !sco_sweep(0) && !sco_sweep(SCO_LONG_FRAMES-1));
    unsigned high=0,low=0;
    for(unsigned i=0;i<TALK_FRAMES;i++){high+=talk_tone(i)==8;low+=talk_tone(i)==16;}
    assert(high==321 && low==214 && !talk_tone(0) && !talk_tone(2000) && !talk_tone(TALK_FRAMES-1));
    // Control polls keep out of the tones, whatever frame the headset starts on.
    for(unsigned first=0;first<POLL_GAP;first++){
        unsigned last=0,polls=0;
        for(unsigned sent=0;sent<first+TALK_FRAMES;sent++){
            bool quiet=sent<first || talk_quiet(sent-first);
            assert(sent-last<=2*POLL_GAP);
            if(!sco_poll_due(sent-last,quiet))continue;
            last=sent;polls++;
            assert(sent<first || !talk_tone(sent-first));
        }
        assert(polls>=30);
    }
    // Sound without a pause still leaves a poll every few seconds.
    assert(!sco_poll_due(POLL_LIMIT-1,false) && sco_poll_due(POLL_LIMIT,false));
    // A long signal without a decodable header must not look like silence.
    sco_trace_add(&t,&(struct sco_event){.kind=SCO_EV_VOICE,.slot=2,.flags=3|SCO_RX_ARQN,.type=0,.head=40,.tail=4,.noise=4});
    sco_trace_add(&t,&(struct sco_event){.kind=SCO_EV_VOICE,.slot=2,.flags=0,.head=40,.tail=40,.noise=4});
    sco_trace_add(&t,&(struct sco_event){.kind=SCO_EV_VOICE,.slot=4,.flags=3,.type=7,.head=40,.tail=40,.noise=4});
    sco_tabulate(&t,0,t.count,c);
    assert(c[1][2].n==2 && c[1][2].null==1 && c[1][2].ack==1 && c[1][2].dark==1 && !c[1][2].voice);
    assert(c[1][4].voice==1 && !c[1][4].dark && c[1][4].lengthy==1);
    sco_tabulate(&t,1,2,c);
    assert(c[1][2].n==1 && !c[1][4].n);
    // A burst that starts late, with one weak bin, stays a single burst.
    uint16_t bins[40];
    uint8_t begin,end;
    for(unsigned i=0;i<40;i++)bins[i]=i>=22 && i<38 && i!=30?25:6;
    bins[3]=40;
    sco_edges(bins,40,18,&begin,&end);
    assert(begin==22 && end==38);
    memset(bins,0,sizeof bins);
    sco_edges(bins,40,18,&begin,&end);
    assert(begin==end);
    for(unsigned i=0;i<SCO_TRACE_MAX+5;i++)sco_trace_add(&t,&(struct sco_event){.kind=9});
    assert(t.count==SCO_TRACE_MAX && t.dropped==8);
    puts("SCO trace checks passed");
}
