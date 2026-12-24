// SPDX-License-Identifier: AGPL-3.0-or-later
// Bluetooth Core Vol 2, Part B §§2.6.4, 7.2, 8.3–8.5 and Appendix B.
// Pure controller logic. No direct access to the antenna or private keys.
#include "central.h"
#include <string.h>

enum { CLOCK_MASK=0xfffffff, TRAIN_TICKS=32, PAGE_RESPONSE_ROUNDS=4,
       NEW_CONNECTION_ROUNDS=16, FEATURE_ROUNDS=400, FEATURES_REQ=39, FEATURES_RES=40 };

static uint32_t addr(const struct bt_fhs *a) { return ((a->uap&15u)<<24)|a->lap; }
static bool valid(const struct bt_fhs *a) {
    return a && a->lap<=0xffffff && a->class_of_device<=0xffffff && a->sr<=2 &&
           (a->lap || a->uap || a->nap);
}
static bool same(const struct bt_fhs *a,const struct bt_fhs *b) {
    return a->lap==b->lap && a->uap==b->uap && a->nap==b->nap;
}
static bool init(struct br_central *c,uint32_t clk,uint32_t slots) {
    if(!c || clk>CLOCK_MASK || (clk&3) || slots<2 || slots>65535) return false;
    *c=(struct br_central){.start=clk,.timeout=slots*2};
    return true;
}
bool br_inquiry(struct br_central *c,uint32_t clock,uint32_t timeout_slots) {
    if(!init(c,clock,timeout_slots)) return false;
    c->state=BR_INQUIRY;
    return true;
}
bool br_page(struct br_central *c,const struct bt_fhs *local,const struct bt_fhs *peer,
             uint32_t clock,uint32_t estimated_peer_clock,uint32_t timeout_slots) {
    if(!valid(local)||!valid(peer)||same(local,peer)||estimated_peer_clock>CLOCK_MASK) return false;
    // Permit calling with &c->peer from a completed inquiry.
    struct bt_fhs self=*local, target=*peer;
    if(!init(c,clock,timeout_slots)) return false;
    c->state=BR_PAGE;
    c->offset=(estimated_peer_clock-clock)&0xffffffc;
    c->peer=target;
    c->local=self;
    c->local.lt_addr=1;
    c->local.eir=0;
    return true;
}
void br_cancel(struct br_central *c) {
    if(c) *c=(struct br_central){.state=BR_STOPPED};
}
static uint32_t now(const struct br_central *c) { return (c->start+c->elapsed)&CLOCK_MASK; }
static unsigned x_input(const struct br_central *c,unsigned half) {
    const uint32_t clk=(now(c)+c->offset)&CLOCK_MASK;
    const unsigned k=(clk>>12)&31, phase=((clk>>1)&14)|half;
    // A train of 16 frequencies takes 20 ms here with one ID per slot pair, longer than the
    // 11.25 ms a peer listens. With its clock known, page the frequency it listens on every
    // 2.5 ms and the two next to it.
    if(c->focus && c->state==BR_PAGE && (!c->blind || br_recall_turn(c->elapsed,c->aimed_at))){
        const unsigned turn=(c->elapsed>>(c->blind?3:2))&3;
        return (k+(turn==1?1:turn==3?31:0))&31;
    }
    if(c->focus && c->blind && c->state==BR_PAGE && c->elapsed-c->aimed_at<BR_RECALL_FOR)return ((c->elapsed>>3)+(c->elapsed>>12)*BR_PAGE_STEP)&31;
    if(c->blind && c->state==BR_PAGE)return br_page_step(c->elapsed);
    unsigned repetitions=c->state==BR_INQUIRY || c->peer.sr==1 ? 128 : 256;
    unsigned b=(c->elapsed/(TRAIN_TICKS*repetitions))&1;
    return (k+(b?8:24)+((phase+32-k)&15))&31;
}
static uint8_t hop(const struct br_central *c,unsigned half,bool rx) {
    if(c->state==BR_PAGE || c->state==BR_INQUIRY || c->state==BR_FHS) {
        uint32_t a=c->state==BR_INQUIRY?BT_LAP_GIAC:addr(&c->peer);
        unsigned x=c->state==BR_FHS?c->frozen:x_input(c,half);
        return bt_hop_kernel(a,x,rx,0,0,0,0);
    }
    return bt_hop_connection(addr(&c->local),(now(c)+(rx?2:0))&CLOCK_MASK);
}
static bool active(enum br_state s) {
    return s==BR_INQUIRY || s==BR_PAGE || s==BR_FHS || s==BR_POLL ||
           s==BR_FEATURES || s==BR_FEATURE_ACK;
}
bool br_plan(const struct br_central *c,struct br_round *r) {
    if(!c || !r || !active(c->state)) return false;
    r->tick=c->elapsed;
    r->count=(c->state==BR_PAGE || c->state==BR_INQUIRY)?2:1;
    for(unsigned i=0;i<r->count;i++) {
        r->tx[i]=hop(c,i,false);
        r->rx[i]=hop(c,i,true);
    }
    if(r->count==2) {
        r->length=bt_id_packet(c->state==BR_PAGE?c->peer.lap:BT_LAP_GIAC,r->bits);
        return true;
    }
    struct bt_header h={.flow=1};
    if(c->state==BR_FHS) {
        struct bt_fhs f=c->local;
        f.clk27_2=now(c)>>2;
        h.type=BT_TYPE_FHS;
        r->length=bt_encode_packet(c->peer.lap,c->peer.uap,32|c->frozen,&h,&f,0,NULL,0,r->bits);
        return true;
    }
    h.lt_addr=c->local.lt_addr;
    h.type=BT_TYPE_POLL;
    h.arqn=c->response_ok;
    // No unsupported capabilities advertised in this lab build.
    uint8_t pdu[9]={FEATURES_REQ<<1,
#ifdef BRLAB_SSP_TRIAL
        [1]=4,[2]=0x38,[3]=1,[4]=128,[6]=8,[7]=8,
#endif
        [8]=0x80};
#ifdef BRLAB_SSP_TRIAL
    if(c->raw_voice)pdu[3]|=8;
    if(c->wide_voice)pdu[6]|=0x20;
#endif
    if(c->state==BR_FEATURES && !c->request_acked) {
        h.type=BT_TYPE_DM1;
        h.seqn=1;
    }
    r->length=bt_encode_packet(c->local.lap,c->local.uap,(now(c)>>1)&63,&h,NULL,3,
                               h.type==BT_TYPE_DM1?pdu:NULL,sizeof(pdu),r->bits);
    return true;
}
bool br_predict_fhs(const struct br_central *c,unsigned half,struct br_round *r) {
    if(!c || !r || c->state!=BR_PAGE || half>1 || c->elapsed+8>c->timeout) return false;
    struct br_central next=*c;
    next.frozen=(x_input(c,half)+1)&31;
    next.state=BR_FHS;
    next.elapsed+=4;
    return br_plan(&next,r);
}
static bool access(const struct br_rx *rx,uint32_t lap,bool id) {
    uint8_t ac[72];
    bt_access_code(lap,ac);
    return (id?rx->length==68:rx->length>=126) && memcmp(rx->bits,ac,id?68:72)==0;
}
static bool inquiry_result(struct br_central *c,const struct br_rx *rx,unsigned half) {
    struct bt_header h;
    struct bt_fhs f;
    uint8_t uap,seed;
    if(rx->length!=366 || !access(rx,BT_LAP_GIAC,false) ||
       !bt_decode_fhs(rx->bits+72,294,&h,&f,&uap,&seed) || h.lt_addr || f.lt_addr ||
       uap!=BT_DCI || seed!=(32|x_input(c,half)) || !valid(&f)) return false;
    c->peer=f;
    c->state=BR_FOUND;
    return true;
}
static bool link_response(struct br_central *c,const struct br_rx *rx) {
    if(!access(rx,c->local.lap,false)) return false;
    struct bt_header h;
    bool ok=false;
    uint8_t seed=((now(c)+2)>>1)&63;
    bt_decode_header(rx->bits+72,seed,c->local.uap,&h,&ok,NULL);
    if(!ok || h.lt_addr!=c->local.lt_addr) return false;
    if(h.type==BT_TYPE_NULL) {
        if(rx->length!=126) return false;
        if(c->state==BR_FEATURES && h.arqn) c->request_acked=true;
        return true;
    }
    if(h.type!=BT_TYPE_DM1 && h.type!=BT_TYPE_DH1) return false;
    uint8_t llid,pdu[27];
    size_t n=0;
    if(!bt_decode_acl(rx->bits+72,rx->length-72,&h,c->local.uap,seed,&llid,pdu,&n,&ok) || !ok)
        return false;
    if(c->state==BR_POLL) {
        // The peer may initiate LMP. Never ACK and discard an unhandled command.
        return true;
    }
    if(h.arqn) c->request_acked=true;
    if(!c->request_acked || llid!=3 || h.type!=BT_TYPE_DM1 || n!=9 ||
       pdu[0]!=(FEATURES_RES<<1)) return false;
    memcpy(c->remote_features,pdu+1,8);
    c->remote_seq=h.seqn;
    c->response_ok=true;
    c->state=BR_FEATURE_ACK;
    return true;
}
static void resume_page(struct br_central *c) {
    c->state=BR_PAGE;
    c->attempts=0;
    c->request_acked=c->response_ok=false;
}
bool br_finish(struct br_central *c,bool sent,const struct br_rx *rx) {
    if(!c || !active(c->state)) return false;
    enum br_state before=c->state;
    bool two=before==BR_INQUIRY || before==BR_PAGE;
    unsigned half=rx?rx->tick-c->elapsed-2:2;
    bool accepted=false;
    if(sent && rx && rx->bits && rx->length<=400 && half<(two?2u:1u) &&
       rx->channel==hop(c,half,true)) {
        if(before==BR_INQUIRY) accepted=inquiry_result(c,rx,half);
        else if(before==BR_PAGE || before==BR_FHS) accepted=access(rx,c->peer.lap,true);
        else if(before!=BR_FEATURE_ACK) accepted=link_response(c,rx);
    }
    c->attempts++;
    if(before==BR_PAGE && accepted) {
        const unsigned x=x_input(c,half);
        c->frozen=(x+1)&31;
        // If this comes to nothing, the next page knows where the peer listens.
        c->offset=(br_clock_heard(now(c)+c->offset,c->focus,x)-now(c))&0xffffffc;
        c->focus=true;
        c->aimed_at=c->elapsed;
        c->attempts=0;
        c->state=BR_FHS;
    } else if(before==BR_FHS) {
        // Without an answer the peer may still have our FHS, and only its short ID was lost. It then
        // counts itself connected and ignores pages, some for 20 s. Poll it before paging again.
        if(accepted || c->attempts>=PAGE_RESPONSE_ROUNDS) {
            c->state=BR_POLL;
            c->attempts=0;
        }
        else c->frozen=(c->frozen+1)&31;
    } else if(before==BR_POLL) {
        if(accepted) {
            c->state=BR_FEATURES;
            c->attempts=0;
        } else if(c->attempts>=NEW_CONNECTION_ROUNDS) resume_page(c);
    } else if(before==BR_FEATURE_ACK && sent) {
        c->state=BR_NEEDS_SECURITY;
    } else if(before==BR_FEATURES && !c->response_ok && c->attempts>=FEATURE_ROUNDS) {
        c->state=BR_TIMEOUT;
    }
    c->elapsed+=4;
    if(active(c->state) && c->elapsed+4>c->timeout) c->state=BR_TIMEOUT;
    return accepted;
}
