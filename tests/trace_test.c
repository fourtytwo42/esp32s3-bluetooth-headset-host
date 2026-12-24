// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include "sco_trace.h"
#include "talk_mix.h"
static struct sco_event events[SCO_TRACE_MAX];
static struct sco_trace t={.room=SCO_TRACE_MAX,.event=events};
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
    // The mixed sounds stay quiet, apart and inside the trial. A clip is played whole.
    static int16_t clip[MIX_CLIP_MAX];
    for(unsigned i=0;i<MIX_CLIP_MAX;i++)clip[i]=1000;
    unsigned loud[4]={0};
    for(uint32_t n=0;n<TALK_FRAMES*30u;n++){
        int x=mix_sample(n,clip,MIX_CLIP_MAX);
        assert(x>=-2048 && x<=2048);
        if(x)loud[n>=MIX_CLIP?3:n>=MIX_WARBLE?2:n>=MIX_BEEPS?1:0]++;
        if(n>=MIX_CLIP)assert(!mix_sample(n,NULL,0));
    }
    assert(loud[0]==12000 && loud[1]==6000 && loud[2]>12000 && loud[3]==MIX_CLIP_MAX);
    assert(MIX_CLIP+MIX_CLIP_MAX<TALK_FRAMES*30);
    assert(mix_quiet(0,clip,MIX_CLIP_MAX) && !mix_quiet(MIX_STEADY/30-4,clip,MIX_CLIP_MAX) && !mix_quiet(MIX_CLIP/30+5,clip,MIX_CLIP_MAX));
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
