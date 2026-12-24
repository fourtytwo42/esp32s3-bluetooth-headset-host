// SPDX-License-Identifier: AGPL-3.0-or-later
// BR link setup after an acknowledged features response, before pairing.
#pragma once
#include "bt_br/bt_bb.h"
#include <string.h>
#ifdef BRLAB_SSP_TRIAL
#include "ssp.h"
#include "bond_store.h"
#include "secure_acl.h"
// Double-size voice frames, 2-EV3. The peer offers them only to those that claim EDR eSCO, bit 45.
static bool lm_wide;
static inline void lm_trial_features(uint8_t *data,unsigned page){
    data[3]=1;
    if(!page){data[4]=4;data[5]=0x38;data[6]=1;data[7]=128;data[9]=lm_wide?0x28:8;data[10]=8;data[11]=128;}
    if(page==1)data[4]=1;
}
#endif

enum lm_step { LM_EXT1=1, LM_EXT2, LM_CONNECT, LM_ACCEPTED, LM_STOP };
struct lm_setup {
    enum lm_step step;
    uint8_t seq,last,ack,issue,reason;
    uint16_t wait;
    uint8_t host[8],controller[8],pages;
    bool delivered,peer_complete,local_complete;
    uint8_t queued[17],length;
    unsigned names,ext_requests,tables,power_requests;
    uint8_t max_slots;
    uint8_t power,power_min,power_max;  // transmit steps. Equal limits mean fixed power.
    uint8_t user_llid;
    uint8_t ext_issue,declined_last;
    bool clock_asked,clock_known;
    uint16_t clock_offset;      // bits 16 to 2 of the peer's clock, less ours
    unsigned declined;
#ifdef BRLAB_SSP_TRIAL
    uint8_t last_ssp,io_mode,auth,failed_at;
    bool final_ack,raw_voice;      // raw_voice: offer transparent SCO data
    bool sco_pending,sco_active,extended_voice,removing,removed;
    uint8_t voice_offer,voice_window,voice_counters;
    uint8_t voice_refused,voice_reason;
    uint8_t voice_request[16];      // our latest eSCO request
    struct acl_security security;
#endif
};
#ifdef BRLAB_SSP_TRIAL
static inline void lm_queue(struct lm_setup *l,const struct lmp_packet *out){
    if(!out->n)return;
    memcpy(l->queued,out->p,out->n);
    if(out->n==16 && out->p[0]==254 && out->p[1]==12)memcpy(l->voice_request,out->p,16);
    l->length=out->n;
    l->delivered=false;
}
// Complete the baseband link before requesting security on the ACL.
// This enables no local L2CAP services. Security remains mandatory.
static inline bool lm_post_setup(struct lm_setup *l) {
    if(l->step!=LM_ACCEPTED || !l->peer_complete || !l->delivered || l->length)return false;
    if(l->local_complete)return true;
    const struct lmp_packet complete={1,{49<<1}};
    lm_queue(l,&complete);
    return false;
}
#endif
// Core Vol 2 Part C 4.3.1. With the peer's clock the next call knows which channel it listens on.
static inline void lm_ask_clock(struct lm_setup *l){
    if(l->clock_asked || !l->delivered || l->length)return;
    l->clock_asked=true;
    l->queued[0]=5<<1;l->length=1;
    l->delivered=false;
}
static inline void lm_start(struct lm_setup *l,bool extended,unsigned last) {
    *l=(struct lm_setup){.step=extended?LM_EXT1:LM_CONNECT,.ack=1,.last=last&1};
}
// Core Vol 2 Part B 7.6. An empty return slot or failed header is a
// NAK. A valid header for a different LT_ADDR leaves our ACK unchanged.
static inline void lm_missed(struct lm_setup *l,bool valid_other_header) {
    if(!valid_other_header)l->ack=0;
}
// seq is the next data sequence once a payload has been acknowledged.
// A POLL must not imply an ACL flush by toggling the last data SEQN.
static inline uint8_t lm_tx_seq(const struct lm_setup *l,bool data) {
    return l->seq ^ (!data && l->delivered);
}
static inline size_t lm_request(const struct lm_setup *l,uint8_t *data) {
    if(l->length){memcpy(data,l->queued,l->length);return l->length;}
    if(l->delivered || l->step>=LM_ACCEPTED)return 0;
    if(l->step==LM_CONNECT){data[0]=51<<1;return 1;}
    memset(data,0,12);
    data[0]=127<<1;data[1]=3;data[2]=l->step;
#ifdef BRLAB_SSP_TRIAL
    lm_trial_features(data,l->step);            // extended pages only, never page 0
#endif
    return 12;
}
#ifdef BRLAB_SSP_TRIAL
// A packet that decrypts with a valid CRC proves the peer has our start of encryption, even if its
// acknowledgement was lost. Its first one need not be the answer: it may ask for our name before that,
// and would wait for us as we wait for it.
static inline void lm_encrypted(struct lm_setup *l,struct bt_header *h){
    if(l->security.phase!=ENC_START)return;
    if(!l->delivered && !l->user_llid && l->length && l->queued[0]==34)h->arqn=1;
    l->security.phase=ENC_ACTIVE;
}
// A headset may turn a voice link down because it is busy, or because it wants the other kind.
// Ask for eSCO twice, then for SCO twice. An unsupported setting won't change, so skip ahead.
enum {VOICE_REFUSALS=4};
static inline void voice_refuse(struct lm_setup *l,uint8_t reason){
    l->sco_pending=false;
    l->voice_reason=reason;
    l->voice_counters=0;
    l->voice_refused++;
    if(l->extended_voice && l->voice_refused<2 && (reason==0x11 || reason==0x1a || reason==0x20))l->voice_refused=2;
    if(l->voice_refused>=VOICE_REFUSALS)l->step=LM_STOP;
}
#endif
// Requests this link has no use for: 1 needs an answer, 2 only an acknowledgement, 0 is neither.
// Security messages are never among them.
static inline unsigned lm_optional(const uint8_t *p,size_t n){
    if(p[0]>=254){
        if(n<2)return 0;
        if(p[1]==17)return 2;                               // channel classification
        return p[1]==12 || p[1]==21 || p[1]==33;            // eSCO, sniff subrating, power control
    }
    switch(p[0]>>1){
    case 35:case 36:case 52:return 2;                       // rate preferences, slot offset
    case 19:case 21:case 23:case 25:case 42:case 43:case 46:case 47:case 53:case 54:return 1;
    default:return 0;
    }
}
static inline void lm_rx(struct lm_setup *l,const struct bt_header *h,
                         const uint8_t *p,size_t n) {
    if(l->step>=LM_STOP || h->lt_addr!=1)return;
    // LMP_accepted for our pending request proves that it arrived, even if its acknowledgement
    // was lost. After the start of encryption nothing else could: the peer can no longer read
    // our request, so sending it again never gets an answer.
    const bool implied=!l->delivered && !l->user_llid && l->length && n==2 && p && p[0]==6 &&
                       h->type==BT_TYPE_DM1 && l->last!=h->seqn && p[1]==l->queued[0]>>1;
    if((h->arqn || implied) && !l->delivered){
        if(!l->user_llid && l->length==1 && l->queued[0]==(49<<1))l->local_complete=true;
#ifdef BRLAB_SSP_TRIAL
        if(!l->user_llid && l->length==2 && l->queued[0]==6 && l->queued[1]==65)l->final_ack=true;
        if(!l->user_llid && l->length==5 && (l->queued[0]>>1)==12 && auth_session()->phase==AUTH_REPLY)
            auth_session()->phase=AUTH_FINISHED;
#endif
        l->delivered=true;
        l->seq^=1;
        l->length=0;
        l->user_llid=0;
    }
    if(h->type==BT_TYPE_NULL)return;
    if((h->type==BT_TYPE_DM1 || h->type==BT_TYPE_DH1) && l->last==h->seqn){l->ack=1;return;}
    if(!n || !p){l->ack=0;return;}
    l->ack=0;
    bool silent=false;      // handled, with nothing to send back
    // Before host setup, hold the peer's next PDU until ours is acknowledged.
    if(l->step<LM_ACCEPTED && !l->delivered)return;
    // A peer may ask for features, version or name before it accepts the connection.
    if(l->delivered && (l->step==LM_EXT1 || l->step==LM_EXT2) &&
       n==12 && p[0]==254 && p[1]==4 && p[2]==l->step){
        memcpy(l->step==LM_EXT1?l->host:l->controller,p+4,8);
        l->pages|=1u<<(l->step-1);
        l->step=(l->step==LM_EXT1 && p[3]>=2)?LM_EXT2:LM_CONNECT;
    }else if(l->delivered && l->step==LM_CONNECT && n==2 && p[0]==6 && p[1]==51){
        l->step=LM_ACCEPTED;
    }else if(l->delivered && l->clock_asked && !l->clock_known && n==3 && p[0]==6<<1){
        l->clock_offset=(p[1]|p[2]<<8)&0x7fff;
        l->clock_known=silent=true;
    }else if(l->delivered && l->clock_asked && !l->clock_known && n==3 && p[0]==4<<1 && p[1]==5){
        silent=true;                                    // it would rather not say
    }else if(l->delivered && n==2 && (p[0]>>1)==45 &&
             (p[1]==1 || p[1]==3 || p[1]==5)){
        // Remain single-slot even when the peer allows longer traffic.
        l->max_slots=p[1];
    }else if(((l->step==LM_ACCEPTED && n==2) || (l->step<LM_ACCEPTED && n<=2)) &&
             ((p[0]>>1)==31 || (p[0]>>1)==32)){
        if(!l->delivered)return;
        // One step per request, within the limits the caller set. Only a
        // request past a limit needs a reply: LMP_max_power or LMP_min_power.
        bool up=(p[0]>>1)==31;
        if(up && l->power<l->power_max){l->power++;silent=true;}
        else if(!up && l->power>l->power_min){l->power--;silent=true;}
        else{l->queued[0]=p[0]+4;l->length=1;}
        l->power_requests++;
    }else if(l->delivered && n==3 && p[0]==255 && p[1]==11){
        // The modem can only send Basic Rate GFSK packets. Acknowledge
        // table zero and report Unsupported Remote Feature for EDR.
        l->queued[0]=255;l->queued[1]=p[2]?2:1;
        l->queued[2]=127;l->queued[3]=11;l->queued[4]=0x1a;
        l->length=p[2]?5:4;
        l->tables++;
    }else if(l->delivered && n==12 && p[0]==255 && p[1]==3){
        memset(l->queued,0,sizeof(l->queued));
        l->queued[0]=255;l->queued[1]=4;l->queued[2]=p[2];
#ifdef BRLAB_SSP_TRIAL
        lm_trial_features(l->queued,p[2]);
        if(!p[2] && l->raw_voice)l->queued[6]|=8;
#else
        if(!p[2])l->queued[11]=128;
#endif
        l->length=12;
        l->ext_requests++;
    }else if(l->delivered && n==9 && p[0]==79){
        memset(l->queued,0,sizeof(l->queued));
        l->queued[0]=81;l->queued[8]=128;l->length=9;
#ifdef BRLAB_SSP_TRIAL
        l->queued[1]=4;l->queued[2]=0x38;l->queued[3]=1;l->queued[4]=128;l->queued[6]=lm_wide?0x28:8;l->queued[7]=8;
        if(l->raw_voice)l->queued[3]|=8;
#endif
    }else if(l->delivered && n==6 && p[0]==75){
        // Experimental host, no assigned manufacturer number.
        const uint8_t version[]={77,4,255,255,1,0};
        memcpy(l->queued,version,sizeof(version));
        l->length=sizeof(version);
    }else if(l->delivered && n==2 && p[0]==3){
        static const char name[]="BR Lab S3";
        if(p[1]>=sizeof(name)-1){l->issue=1;l->step=LM_STOP;return;}
        memset(l->queued,0,sizeof(l->queued));
        l->queued[0]=5;
        l->queued[1]=p[1];
        l->queued[2]=sizeof(name)-1;
        memcpy(l->queued+3,name+p[1],sizeof(name)-1-p[1]);
        l->length=17;
        l->names++;
    }else if(l->step==LM_ACCEPTED && n==1 && (p[0]>>1)==49){
        // Peer is done with its setup. This is independent of security.
        l->peer_complete=true;
#ifdef BRLAB_SSP_TRIAL
    }else if(l->step==LM_ACCEPTED && l->delivered && h->type==BT_TYPE_DM1 &&
             l->security.phase==ENC_VERIFIED && l->sco_pending &&
             ((!l->extended_voice && n==2 && p[0]==6 && p[1]==43) ||
              (l->extended_voice && n==4 && p[0]==254 && p[1]==1 && p[2]==127 && p[3]==12))){
        l->sco_pending=false;
        l->sco_active=true;
    }else if(l->sco_pending && l->delivered &&
             (l->extended_voice?n==5 && p[0]==254 && p[1]==2 && p[2]==127 && p[3]==12:
                                n==3 && p[0]==8 && p[1]==43)){
        voice_refuse(l,p[n-1]);
        if(l->step==LM_STOP){l->issue=p[0]>>1;l->reason=p[n-1];return;}
    }else if(l->sco_active && l->removing && l->delivered && l->security.phase==ENC_VERIFIED &&
             ((l->extended_voice && n==4 && p[0]==254 && p[1]==1 && p[2]==127 && p[3]==13) ||
              (!l->extended_voice && n==2 && p[0]==6 && p[1]==44))){
        l->removed=true;
    }else if(l->sco_pending && l->extended_voice && n==16 && p[0]==254 && p[1]==12){
        // The peer would rather have other settings. Only the retransmission window is ours to give.
        // It may still allow our choice, so ask once more before taking its own.
        if(!l->delivered)return;        // it will say so again once it has acknowledged ours
        const uint8_t *ours=l->voice_request;
        l->voice_offer=p[15];l->voice_window=p[7];
        if(++l->voice_counters>3 || p[6]!=ours[6] || p[7]>=ours[7] || memcmp(p+10,ours+10,5)){
            voice_refuse(l,0x20);
            if(l->step==LM_STOP)return;
            lm_queue(l,&(struct lmp_packet){5,{254,2,127,12,0x20}});
        }else{
            struct lmp_packet out={.n=16};
            memcpy(out.p,ours,16);
            if(l->voice_counters>1)out.p[7]=p[7];
            out.p[15]=1;
            lm_queue(l,&out);
        }
    }else if(l->step==LM_ACCEPTED && l->delivered && h->type==BT_TYPE_DM1 &&
             l->security.phase!=ENC_IDLE && (p[0]==6 || p[0]==76)){
        struct lmp_packet out;
        if(!enc_accept(&l->security,pairing_session(),auth_session(),p,n,&out)){
            l->issue=p[0]>>1;l->step=LM_STOP;return;
        }
        lm_queue(l,&out);
    }else if(l->step==LM_ACCEPTED && l->delivered && h->type==BT_TYPE_DM1 &&
             (l->security.phase<=ENC_MODE || (l->security.phase==ENC_VERIFIED && (p[0]>>1)==11)) &&
             pairing_session()->phase==SSP_KEY_READY && ((p[0]>>1)==11 || (p[0]>>1)==12)){
        struct lmp_packet out;
        if(!auth_rx(auth_session(),pairing_session(),p,n,&out)){
            l->issue=p[0]>>1;l->step=LM_STOP;return;
        }
        lm_queue(l,&out);
    }else if(l->step==LM_ACCEPTED && l->delivered && h->type==BT_TYPE_DM1 &&
             pairing_session()->phase>SSP_IDLE && pairing_session()->phase<SSP_KEY_READY &&
             (p[0]==6 || (p[0]==254 && n>=2 && p[1]==26) ||
              ((p[0]>>1)>=61 && (p[0]>>1)<=65))){
        struct ssp *s=pairing_session();
        struct lmp_packet out;
        l->last_ssp=p[0]>>1;
        if(p[0]==254 && n==5){l->io_mode=p[2];l->auth=p[4];}
        unsigned before=s->phase;
        if(!ssp_process(s,p,n,&out)){l->failed_at=before;l->step=LM_STOP;return;}
        if(s->phase==SSP_CONFIRM)pairing_start_dh();
        lm_queue(l,&out);
#endif
    }else if(l->step==LM_ACCEPTED && l->delivered && lm_optional(p,n)){
        // Role switch, hold, sniff, park, quality of service and the like. The peer may ask, and
        // carries on without. Only say no, or just acknowledge what needs no answer.
        l->declined++;
        l->declined_last=p[0]>=254?128|p[1]:p[0]>>1;
        if(lm_optional(p,n)==1){
            if(p[0]>=254){
                const uint8_t no[5]={254|(p[0]&1),2,127,p[1],0x1a};
                memcpy(l->queued,no,5);l->length=5;
            }else{
                l->queued[0]=8|(p[0]&1);l->queued[1]=p[0]>>1;l->queued[2]=0x1a;l->length=3;
            }
        }else silent=true;
    }else{
        // Most messages wait until ours is acknowledged. Without an answer the peer sends them again.
        if(!l->delivered && (p[0]>>1)!=7)return;
        l->issue=p[0]>>1;
        if(l->issue==127 && n>=2)l->ext_issue=p[1];
        if(l->issue==127 && n==5 && p[1]==2)l->reason=p[4];
        if(l->issue==4 && n==3)l->reason=p[2];
        if(l->issue==7 && n==2)l->reason=p[1];
        l->step=LM_STOP;
        return;
    }
    l->last=h->seqn;
    l->ack=1;
    l->wait=0;
    l->delivered=silent || (l->step==LM_ACCEPTED && !l->length);
}
