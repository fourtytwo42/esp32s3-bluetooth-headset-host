// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hfp_ag.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct counts {unsigned ok,error,status,features,indicators;};
static bool match(void *ctx,const char *s){return ctx && !strcmp(s,ctx);}
static bool any(void *ctx,const char *s){return ctx && s;}
static bool collect(void *ctx,const char *p){
    if(!ctx)return false;
    struct counts *c=ctx;
    if(!strcmp(p,"\r\nERROR\r\n"))c->error++;
    else{
        assert(strstr(p,"\r\nOK\r\n"));
        c->ok++;
        if(strstr(p,"+CIND: ("))c->indicators++;
        if(strstr(p,"+CIND: 0,"))c->status++;
        if(strstr(p,"+BRSF: 0"))c->features++;
    }
    return true;
}
static const uint8_t init[]="AT+BRSF=191\r\nAT+CIND=?\rAT+CIND?\rAT+CMER=3,0,0,1\r";
int main(void){
    struct hfp_ag a;
    for(unsigned i=0;i<7;i++){
        assert(!ag_open(&a,i&1,i&2,i&4));
        assert(!ag_feed(&a,init,sizeof(init)-1,collect,NULL));
    }
    for(unsigned split=0;split<sizeof(init);split++){
        struct counts c={0};
        assert(ag_open(&a,true,true,true));
        assert(ag_feed(&a,init,split,collect,&c));
        assert(ag_feed(&a,init+split,sizeof(init)-1-split,collect,&c));
        assert(a.stage==AG_READY && a.events && a.hf_features==191);
        assert(c.ok==4 && !c.error && c.status==1 && c.indicators==1 && c.features==1);
        const uint8_t extra[]="at+vgs=13\rat+vgm=6\rAT+VGS=16\rAT+VGM=-1\rATD123;\r";
        assert(ag_feed(&a,extra,sizeof(extra)-1,collect,&c));
        assert(a.speaker==13 && a.mic==6 && c.error==3);
        uint8_t overflow[250];
        memset(overflow,'A',sizeof overflow);
        overflow[249]='\r';
        assert(ag_feed(&a,overflow,sizeof overflow,collect,&c) && c.error==4);
        assert(!ag_feed(&a,extra,sizeof(extra)-1,collect,NULL) && a.stage==AG_LOCKED);
    }
    struct counts c={0};
    assert(ag_open(&a,true,true,true));
    a.assistant=true;
    assert(ag_feed(&a,init,sizeof init-1,collect,&c));
    assert(a.negotiate && !a.selected && !a.cvsd);
    const uint8_t reject[]="AT+BAC=2\rAT+BAC=1,\rAT+BAC=1,256\rAT+BCS=1\r";
    assert(ag_feed(&a,reject,sizeof reject-1,collect,&c) && c.error==4 && !a.cvsd && !a.codecs);
    const uint8_t list[]="AT+BAC=1,2\rAT+BCS=1\r";
    assert(ag_feed(&a,list,sizeof list-1,collect,&c) && c.error==5 && a.cvsd && !a.selected && a.codecs==3);
    a.selecting=true;
    const uint8_t reply[]="AT+BCS=2\rAT+BCS=1\r";
    assert(ag_feed(&a,reply,sizeof reply-1,collect,&c) && c.error==6 && a.selected && !a.selecting);
    // Wideband if both can, and back to CVSD after a link that came to nothing. Only the codec asked for is confirmed.
    assert(!strcmp(ag_choose(&a,true),"\r\n+BCS: 2\r\n") && a.selecting && !a.selected);
    const uint8_t wrong[]="AT+BCS=1\r",right[]="AT+BCS=2\r";
    assert(ag_feed(&a,wrong,sizeof wrong-1,collect,&c) && c.error==7 && !a.selected);
    assert(ag_feed(&a,right,sizeof right-1,collect,&c) && c.error==7 && a.selected && a.codec==2);
    assert(!strcmp(ag_choose(&a,false),"\r\n+BCS: 1\r\n") && !a.selected);
    assert(ag_feed(&a,right,sizeof right-1,collect,&c) && c.error==8 && !a.selected);
    assert(ag_feed(&a,wrong,sizeof wrong-1,collect,&c) && c.error==8 && a.selected && a.codec==1);
    a.requests=0;
    const uint8_t gain[]="AT+VGS=4\rAT+VGM=3\r";
    assert(ag_feed(&a,gain,sizeof gain-1,collect,&c) && a.requests==3);
    const uint8_t more[]="AT+BAC=1,3,200\r",again[]="AT+BRSF=191\r";
    assert(ag_feed(&a,more,sizeof more-1,collect,&c) && a.codecs==5);
    assert(ag_feed(&a,again,sizeof again-1,collect,&c) && !a.codecs);
    ag_close(&a);
    assert(!a.negotiate && !a.cvsd && !a.selected && !a.requests && !a.codecs);
    assert(ag_open(&a,true,true,true));
    a.local_call=true;
    assert(!ag_local_event(&a,false,match,NULL));
    assert(ag_feed(&a,init,sizeof init-1,collect,&c));
    assert(!ag_local_event(&a,false,match,NULL) && a.call_step==0);
    assert(ag_local_event(&a,false,match,"\r\n+CIEV: 3,2\r\n"));
    assert(ag_local_event(&a,false,match,"\r\n+CIEV: 3,3\r\n"));
    assert(ag_local_event(&a,false,match,"\r\n+CIEV: 2,1\r\n"));
    assert(ag_local_event(&a,false,match,"\r\n+CIEV: 3,0\r\n"));
    assert(!ag_set_speaker(&a,15,match,"\r\n+VGS: 15\r\n"));
    assert(ag_feed(&a,(const uint8_t *)"AT+VGS=7\r",9,match,"\r\nOK\r\n"));
    assert(!ag_set_speaker(&a,16,match,NULL));
    for(unsigned v=0;v<16;v++){
        char want[20];
        snprintf(want,sizeof want,"\r\n+VGS: %u\r\n",v);
        assert(ag_set_speaker(&a,v,match,want) && a.speaker==7);
    }
    a.hf_features&=~16u;
    assert(!ag_set_speaker(&a,15,match,"\r\n+VGS: 15\r\n"));
    assert(ag_feed(&a,(const uint8_t *)"AT+CLCC\r",8,match,"\r\n+CLCC: 1,0,0,0,0\r\n\r\nOK\r\n"));
    assert(ag_feed(&a,(const uint8_t *)"AT+CHUP\r",8,match,"\r\nOK\r\n") && a.hangup);
    assert(ag_local_event(&a,true,match,"\r\n+CIEV: 2,0\r\n"));
    assert(!ag_local_event(&a,false,match,NULL) && !a.call_step);
    // What the wearer does is noted, without numbers that were dialled, and only once the headset is ready.
    ag_close(&a);
    assert(ag_open(&a,true,true,true));
    a.local_call=true;a.stay=true;
    const uint8_t slc[]="AT+BRSF=191\r";
    assert(ag_feed(&a,slc,sizeof slc-1,match,"\r\n+BRSF: 516\r\n\r\nOK\r\n"));      // it may ask for the assistant
    assert(ag_feed(&a,init+12,sizeof init-13,any,&a) && a.stage==AG_READY && !a.noted);
    a.call_step=4;
    const uint8_t taps[]="AT+CHUP\rAT+BVRA=1\rAT+BVRA=0\rAT+BLDN\rATD5551234;\rAT+CKPD=200\rAT+VGS=11\r";
    assert(ag_feed(&a,taps,sizeof taps-1,any,&a) && !a.hangup && a.noted==7);
    static const struct { uint8_t kind,value; } want[]={{BR_HEADSET_SIGN_HANGUP,0},{BR_HEADSET_SIGN_ASSISTANT,1},
        {BR_HEADSET_SIGN_ASSISTANT,0},{BR_HEADSET_SIGN_REDIAL,0},{BR_HEADSET_SIGN_REDIAL,0},{BR_HEADSET_SIGN_BUTTON,0},
        {BR_HEADSET_SIGN_SPEAKER,11}};
    for(unsigned i=0;i<7;i++)assert(a.notes[i].kind==want[i].kind && a.notes[i].value==want[i].value && !a.notes[i].name[0]);
    a.noted=0;
    const uint8_t rest[]="AT+VGM=3\rATA\rAT+XAPL=05AC-1234,7\rAT+CLCC\rAT+VGS=99\rAT\r";
    assert(ag_feed(&a,rest,sizeof rest-1,any,&a) && a.noted==5);
    assert(a.notes[0].kind==BR_HEADSET_SIGN_MIC && a.notes[0].value==3 && a.notes[1].kind==BR_HEADSET_SIGN_ANSWER);
    assert(a.notes[2].kind==BR_HEADSET_SIGN_OTHER && !strcmp(a.notes[2].name,"+XAPL"));
    assert(!strcmp(a.notes[3].name,"+CLCC") && !strcmp(a.notes[4].name,"+VGS"));
    // A hang-up ends that call for the headset too, and the next one begins. Another tap meanwhile changes nothing.
    a.noted=0;a.call_step=4;a.again=false;
    assert(ag_feed(&a,taps,8,match,"\r\nOK\r\n\r\n+CIEV: 2,0\r\n") && a.again && !a.call_step && !a.hangup);
    assert(ag_feed(&a,taps,8,match,"\r\nOK\r\n") && a.again && !a.call_step);
    static const char *const begin[]={"\r\n+CIEV: 3,2\r\n","\r\n+CIEV: 3,3\r\n","\r\n+CIEV: 2,1\r\n","\r\n+CIEV: 3,0\r\n"};
    for(unsigned i=0;i<4;i++)assert(a.again && ag_local_event(&a,false,match,(void *)begin[i]));
    assert(!a.again && a.call_step==4);
    for(unsigned i=0;i<20;i++)assert(ag_feed(&a,taps,8,any,&a));
    assert(a.noted==AG_NOTES && !a.hangup);
    a.call_step=4;a.again=false;
    a.stay=false;
    assert(ag_feed(&a,taps,8,any,&a) && a.hangup);
    // As an assistant: no call is announced, and a press that ends the session begins the next one.
    a.stay=true;a.hangup=a.again=false;a.call_step=0;a.noted=0;a.as=BR_HEADSET_AS_ASSISTANT;
    const uint8_t off[]="AT+BVRA=0\r",on[]="AT+BVRA=1\r";
    assert(ag_local_event(&a,false,match,"\r\n+BVRA: 1\r\n") && !a.again && !a.call_step);
    assert(ag_feed(&a,off,sizeof off-1,match,"\r\nOK\r\n") && a.again);
    assert(ag_local_event(&a,false,match,"\r\n+BVRA: 1\r\n") && !a.again);
    assert(ag_feed(&a,on,sizeof on-1,match,"\r\nOK\r\n") && !a.again);
    assert(ag_feed(&a,taps,8,match,"\r\nOK\r\n") && a.again && !a.hangup && a.noted==3);
    // Only as sound: nothing is announced, ever.
    a.as=BR_HEADSET_AS_SOUND;a.again=false;
    assert(ag_feed(&a,taps,8,match,"\r\nOK\r\n") && !a.again && !a.hangup && !ag_local_event(&a,false,match,""));
    a.stay=false;
    assert(ag_feed(&a,taps,8,any,&a) && a.hangup);
    printf("HFP narrowband SLC: %u split positions, security, codec, volume and framing tests passed\n",(unsigned)sizeof init);
}
