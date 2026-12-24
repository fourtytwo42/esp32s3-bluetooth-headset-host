// SPDX-License-Identifier: AGPL-3.0-or-later
// A deterministic peer. It uses the peripheral hop functions, decodes the
// transmitted FHS and derives its own connection clock from that packet.
#include "central_trial.h"
#include <string.h>
#define CHECK(x) do { if(!(x)) return __LINE__; } while(0)
#define PASS(buf,n) CHECK(!loop || loop(buf,n))
// Synthetic address sequences 02:01:02:03:04:05 and 02:11:12:13:14:15.
static const struct bt_fhs self={.nap=0x0201,.uap=0x02,.lap=0x030405,.class_of_device=0x20010c};
static const struct bt_fhs peer={.nap=0x0211,.uap=0x12,.lap=0x131415,.sr=1,.class_of_device=0x240404};

int central_trial(uint32_t clk,unsigned index,unsigned drops,br_loop loop) {
    struct br_central c;
    struct br_round r;
    uint8_t b[400],id[72];
    struct br_rx rx={.bits=b};
    const uint32_t fx=index<<12;
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    struct bt_header h={.type=BT_TYPE_FHS,.flow=1};
    struct bt_fhs f=peer;
    f.clk27_2=fx>>2;
    // Clock the inquiry train so an inquiry response uses this peer's X.
    CHECK(br_inquiry(&c,fx,64));
    unsigned half=2;
    for(int i=0;i<8;i++) {
        CHECK(br_plan(&c,&r));
        bt_id_packet(BT_LAP_GIAC,id);
        CHECK(r.count==2 && r.length==68 && !memcmp(id,r.bits,68));
        for(unsigned j=0;j<2;j++) if(r.tx[j]==bt_hop_inquiry_scan(fx)) half=j;
        if(half<2) break;
        CHECK(!br_finish(&c,true,NULL));
    }
    CHECK(half<2 && r.rx[half]==bt_hop_inquiry_response(fx,0));
    PASS(r.bits,r.length);
    rx.tick=r.tick+2+half;
    rx.channel=r.rx[half];
    rx.length=bt_encode_packet(BT_LAP_GIAC,BT_DCI,32|index,&h,&f,0,NULL,0,b);
    PASS(b,rx.length);
    CHECK(br_finish(&c,true,&rx) && c.state==BR_FOUND);
    CHECK(c.peer.nap==peer.nap && c.peer.uap==peer.uap && c.peer.lap==peer.lap);
    CHECK(br_page(&c,&self,&c.peer,clk,fx,1024));
    half=2;
    for(int i=0;i<8;i++) {
        CHECK(br_plan(&c,&r) && r.count==2 && r.length==68);
        bt_id_packet(peer.lap,id);
        CHECK(!memcmp(r.bits,id,68));
        for(unsigned j=0;j<2;j++) if(r.tx[j]==bt_hop_page_scan(a,fx)) half=j;
        if(half<2) break;
        CHECK(!br_finish(&c,true,NULL));
    }
    CHECK(half<2 && r.rx[half]==bt_hop_page_response(a,fx,2,0));
    PASS(r.bits,r.length);
    rx.tick=r.tick+2+half;
    rx.channel=r.rx[half];
    rx.length=bt_id_packet(peer.lap,b);
    PASS(b,rx.length);
    CHECK(br_finish(&c,true,&rx) && c.state==BR_FHS);
    const bool silent=drops>=4;         // it got the FHS, but none of its answers arrived
    for(unsigned i=1;i<=drops+!silent;i++){
        CHECK(br_plan(&c,&r) && r.count==1 && r.length==366);
        CHECK(r.tx[0]==bt_hop_page_response(a,fx,0,i));
        CHECK(r.rx[0]==bt_hop_page_response(a,fx,2,i));
        PASS(r.bits,r.length);
        CHECK(bt_decode_page_fhs(r.bits+72,294,32|((index+i)&31),peer.uap,&f));
        CHECK(f.lap==self.lap && f.uap==self.uap && f.nap==self.nap && f.lt_addr==1);
        CHECK(f.clk27_2==(((clk+r.tick)&0xfffffff)>>2));
        if(i<=drops) CHECK(!br_finish(&c,true,NULL));
    }
    rx.tick=r.tick+2;
    rx.channel=r.rx[0];
    CHECK((silent || br_finish(&c,true,&rx)) && c.state==BR_POLL);
    uint32_t master=((f.uap&15u)<<24)|f.lap;
    uint32_t poll_clk=((f.clk27_2+1)<<2)&0xfffffff;
    for(unsigned i=0;i<4;i++){
        uint32_t tick=(poll_clk+i*4)&0xfffffff;
        CHECK(br_plan(&c,&r));
        CHECK(r.tx[0]==bt_hop_connection(master,tick) && r.rx[0]==bt_hop_connection(master,tick+2));
        PASS(r.bits,r.length);
        bool ok=false;
        bt_decode_header(r.bits+72,(tick>>1)&63,f.uap,&h,&ok,NULL);
        CHECK(ok && h.lt_addr==f.lt_addr);
        rx.tick=r.tick+2;
        rx.channel=r.rx[0];
        if(i==0) {
            CHECK(h.type==BT_TYPE_POLL);
            h.type=BT_TYPE_NULL;
            rx.length=bt_encode_packet(f.lap,f.uap,((tick+2)>>1)&63,&h,NULL,0,NULL,0,b);
        } else if(i<=2) {
            uint8_t llid,pdu[27];
            size_t len;
            CHECK(h.type==BT_TYPE_DM1 && h.seqn==1);
            CHECK(bt_decode_acl(r.bits+72,r.length-72,&h,f.uap,(tick>>1)&63,&llid,pdu,&len,&ok));
            CHECK(ok && llid==3 && len==9 && pdu[0]==(39<<1));
            if(i==1) { CHECK(!br_finish(&c,true,NULL)); continue; }
            h.arqn=1;
            uint8_t features[9]={40<<1,0x20,0x98};
            rx.length=bt_encode_packet(f.lap,f.uap,((tick+2)>>1)&63,&h,NULL,3,features,9,b);
        } else {
            CHECK(h.type==BT_TYPE_POLL && h.arqn==1);
            CHECK(!br_finish(&c,true,NULL));
            break;
        }
        PASS(b,rx.length);
        CHECK(br_finish(&c,true,&rx));
    }
    CHECK(c.state==BR_NEEDS_SECURITY && !br_plan(&c,&r));
    CHECK(c.remote_features[0]==0x20 && c.remote_features[1]==0x98);
    return 0;
}
