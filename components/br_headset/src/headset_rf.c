// SPDX-License-Identifier: AGPL-3.0-or-later
// Initiator, one Hands-Free DLC, basic rate, credit-based flow control.
#include "headset_sdp.h"
#include <string.h>
enum { SABM=0x3f,UA=0x73,UIH=0xef,UIHP=0xff,PN=0x83,MSC=0xe3 };
static uint8_t fcs(const uint8_t *p,unsigned n){
    uint8_t sum=255;
    while(n--){
        sum^=*p++;
        for(unsigned k=0;k<8;k++)sum=(sum>>1)^((sum&1)?0xe0:0);
    }
    return 255-sum;
}
static bool frame(struct sdp_client *c,unsigned dlci,unsigned control,const uint8_t *p,unsigned n,unsigned grant){
    uint8_t b[101]={(dlci<<2)|3,control,(n<<1)|1};
    if(n>96)return false;
    unsigned pos=3;
    if(grant)b[pos++]=grant;
    if(n)memcpy(b+pos,p,n);
    b[pos+n]=fcs(b,control==SABM?3:2);
    if(!rf_send(c,b,pos+n+1))return false;
    c->rf.tx_frames++;
    return true;
}
bool rf_open(struct sdp_client *c){
    if(!c->verified_resume || !c->service || c->service>30 || c->rf.step)return false;
    c->rf.step=RF_MUX;c->rf.dlci=c->service*2;
    return frame(c,0,SABM,NULL,0,0);
}
static bool mcc(struct sdp_client *c,const uint8_t *p,unsigned n){
    struct rf_link *r=&c->rf;
    if(n<2 || p[1]!=((n-2)*2+1))return false;
    r->last_mcc=p[0];
    if(p[0]==(PN&~2) && n==10 && r->step==RF_PN){
        if(p[2]!=r->dlci || p[3]!=0xe0 || p[7] || !p[6] || p[6]>96 || p[9]>7)return false;
        r->mtu=p[6];r->credits=p[9];r->step=RF_DLC;
        return frame(c,r->dlci,SABM,NULL,0,0);
    }
    if((p[0]|2)==MSC && (n==4 || n==5) && (p[2]>>2)==r->dlci && r->step>=RF_MSC){
        if(p[0]==MSC){
            uint8_t reply[5];
            memcpy(reply,p,n);reply[0]&=~2;
            return frame(c,0,UIH,reply,n,0);
        }
        r->step=RF_DATA;
        return true;
    }
    if(p[0]&2)return frame(c,0,UIH,(uint8_t[]){0x11,3,p[0]},3,0);
    return false;
}
static bool output(void *ctx,const char *s){
    struct rf_link *r=ctx;
    size_t len=strlen(s);
    if(len>sizeof(r->buffer)-r->used)return false;
    memcpy(r->buffer+r->used,s,len);r->used+=len;r->lines++;
    return true;
}
bool rf_local_event(struct sdp_client *c,bool end){
    return c->verified_resume && c->rf.step==RF_DATA && !c->rf.used && !c->pending &&
           ag_local_event(&c->rf.ag,end,output,&c->rf);
}
bool rf_speaker(struct sdp_client *c,unsigned value){
    return c->verified_resume && c->rf.step==RF_DATA && c->rf.credits &&
           !c->rf.used && !c->pending && ag_set_speaker(&c->rf.ag,value,output,&c->rf);
}
bool rf_drain(struct sdp_client *c){
    struct rf_link *r=&c->rf;
    if(r->step<RF_MSC)return true;
    unsigned grant=r->granted<4?7-r->granted:0;
    unsigned size=r->credits?(r->used>r->mtu?r->mtu:r->used):0;
    if(!size && !grant)return true;
    if(!frame(c,r->dlci,grant?UIHP:UIH,r->buffer,size,grant))return false;
    r->granted+=grant;
    if(size){
        r->credits--;r->used-=size;
        memmove(r->buffer,r->buffer+size,r->used);
    }
    return true;
}
bool rf_input(struct sdp_client *c,const uint8_t *p,unsigned n){
    struct rf_link *r=&c->rf;
    if(!c->verified_resume || n<4 || !(p[0]&1) || !(p[2]&1))return false;
    unsigned d=p[0]>>2,control=p[1],len=p[2]>>1;
    bool grant=control==UIHP;
    if(n!=4+len+grant || fcs(p,control==UA?3:2)!=p[n-1])return false;
    r->last_control=control;r->rx_frames++;
    if(control==UA && (p[0]&2) && !len){
        if(!d && r->step==RF_MUX){
            r->step=RF_PN;r->granted=7;
            return frame(c,0,UIH,(uint8_t[]){PN,17,r->dlci,0xf0,7,0,96,0,0,7},10,0);
        }
        if(d==r->dlci && r->step==RF_DLC){
            r->step=RF_MSC;
            if(!ag_open(&r->ag,c->verified_resume,c->verified_resume,c->verified_resume))return false;
            r->ag.assistant=c->assistant;
            r->ag.local_call=c->local_call;
            r->ag.stay=c->stay;
            r->ag.as=c->as;
            return frame(c,0,UIH,(uint8_t[]){MSC,5,(d<<2)|3,0x8d},4,0);
        }
        return false;
    }
    if((control!=UIH && !grant) || (p[0]&2))return false;
    if(!d)return !grant && mcc(c,p+3,len);
    if(d!=r->dlci || r->step<RF_MSC || len>r->mtu)return false;
    if(grant){
        if(p[3]>255-r->credits)return false;
        r->credits+=p[3];
    }
    if(!len)return true;
    if(!r->granted)return false;
    r->granted--;
    return ag_feed(&r->ag,p+3+grant,len,output,r);
}
