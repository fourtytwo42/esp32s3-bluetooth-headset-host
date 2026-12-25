// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ssp.h"
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "tinycrypt/hmac.h"
#include "link_setup.h"
#include "pair_stats.h"
#include "headset_sdp.h"
#include "headset_sco.h"
static void sco_trial(void){
    for(unsigned i=0;i<256;i++){
        uint32_t req=((i&1?0x8000000u:0u)+4*i-256)&0xfffffff;
        uint8_t map[10]={255,255,255,255,255,255,255,255,(uint8_t)i,127};
        struct lmp_packet sw=sco_afh(req,map);
        uint32_t instant=sw.p[1]|(sw.p[2]<<8)|(sw.p[3]<<16)|(sw.p[4]<<24);
        assert(sw.n==16 && sw.p[0]==120 && sw.p[5]==1 && !(instant&1));
        assert(((instant*2-req)&0xfffffff)==2*AFH_DELAY);
        assert(!memcmp(sw.p+6,map,10));
        assert(reply_hop_clock(req,true)==req);
        assert(reply_hop_clock(req,false)==((req+2)&0xfffffff));
        unsigned init=req>>27?2:0;
        unsigned anchor=sco_slot(req+2*SCO_TURN,init);
        for(unsigned retry=0;retry<4;retry++){
            unsigned ticks=retry*SCO_PERIOD;
            for(unsigned pos=0;pos<=640;pos++){
                ticks+=sco_start_delay(pos);
                unsigned slot=sco_slot(req+ticks,init);
                assert(sco_align(slot,pos?anchor:(anchor+2)%6)==0);
                assert(ticks==retry*SCO_PERIOD+(pos?16+12*(pos-1):8));
            }
        }
    }
    puts("SCO startup ACK, first slot and 640 consecutive frame positions passed");
    struct sco_stats hv={.hv2=true};
    struct acl_security test_sec={.phase=ENC_VERIFIED};
    struct bt_header hv_h={.lt_addr=1,.flow=1};
    uint8_t encoded[366];
    for(unsigned i=0;i<640;i++){
        uint32_t previous=(0xffff800+4*i)&0xfffffff;
        struct lmp_packet setup=hv2_setup(previous);
        assert(setup.p[4]==4 && setup.p[5]==1 && setup.p[6]==2);
        unsigned anchor=setup.p[3];
        uint32_t poll=(previous+hv2_delay(previous,anchor,true))&0xfffffff;
        uint32_t voice=(poll+hv2_delay(poll,anchor,false))&0xfffffff;
        assert(((poll>>1)&3)==(anchor+2)%4 && ((voice>>1)&3)==anchor);
        assert(hv2_delay(voice,anchor,false)==8);
        assert(sco_generate(&hv,&test_sec,0x123456,42,voice,&hv_h,encoded)==366 && hv_h.type==6);
        encoded[126+i%240]^=1;
        assert(sco_level(&hv,&test_sec,voice,42,encoded+126));
    }
    assert(hv.received==640 && hv.fec_fixed==640 && !hv.fec_bad && hv.sum[2]>hv.sum[0]*5);
    puts("HV2 timing and 640 encrypted single-bit corrections passed");
    struct sco_stats a={0};
    struct acl_security sec={0};
    struct bt_header h={.lt_addr=1,.flow=1};
    uint8_t bits[400];
    assert(!sco_generate(&a,&sec,0x123456,42,0,&h,bits));
    sec.phase=ENC_VERIFIED;
    for(unsigned i=0;i<640;i++){
        uint32_t clk=(0xfffff00+i*12)&0xfffffff;
        struct lmp_packet m=sco_setup(clk);
        assert(m.p[2]==2*(clk>>27) && m.p[3]==((clk&0x7ffffff)>>1)%6);
        assert(sco_generate(&a,&sec,0x123456,42,clk,&h,bits)==366);
        assert(sco_level(&a,&sec,clk,42,bits+126));
    }
    assert(a.received==640 && a.peak>350 && a.peak<1200 && a.sum[2]>a.sum[0]*5);
    a=(struct sco_stats){.ev=true};
    for(unsigned i=0;i<128;i++){
        uint32_t clk=i*12;
        assert(sco_generate(&a,&sec,0x123456,42,clk,&h,bits)==382 && h.lt_addr==VOICE_ADDR);
        if(i&1)bits[178]^=1;
        assert(sco_level(&a,&sec,clk,42,bits+126) && a.ack==!(i&1));
    }
    assert(a.received==64 && a.crc_errors==64);
    // A repeated frame carries the same sound and sequence bit under another clock.
    a=(struct sco_stats){.ev=true};
    for(unsigned i=0;i<64;i++){
        const uint32_t clk=(0xfffff80+i*12)&0xfffffff,again=(clk+ESCO_AGAIN)&0xfffffff;
        uint8_t first[400],second[400];
        struct bt_header h2;
        bool good=false;
        a.sequence=i;
        assert(sco_generate(&a,&sec,0x123456,42,clk,&h,first)==382);
        assert(esco_repeat(&a,&sec,0x123456,42,again,!(i&2),second)==382);
        assert(esco_repeat_ack(&a,0x123456,42,again,i&2,second)==382 && memcmp(first+72,second+72,310));
        bt_decode_header(second+72,(again>>1)&63,42,&h2,&good,NULL);
        assert(good && h2.lt_addr==VOICE_ADDR && h2.type==7 && h2.seqn==(i&1) && h2.arqn==!!(i&2));
        acl_whiten(first+126,256,clk);acl_whiten(second+126,256,again);
        assert(br_crypt_payload(sec.key,sec.addr,clk,first+126,256) && br_crypt_payload(sec.key,sec.addr,again,second+126,256));
        assert(!memcmp(first+126,second+126,256) && bt_crc16_check(second+126,240,second+366,42));
    }
    // Prepared ahead or not, the same bits. Another frame in its place drops what was prepared.
    {
        struct sco_stats now={.ev=true,.talk=true,.edges=true,.received=1},ahead=now;
        for(unsigned i=0;i<1000;i++){
            const uint32_t clk=(i*12+(i%2?0:4))&0xfffffff;
            uint8_t x[400],y[400];
            now.sequence=ahead.sequence=i;now.late=ahead.late=!(i%2);now.ack=ahead.ack=true;
            if(i%3)sco_prepare(&ahead,&sec,42,clk);
            assert(sco_generate(&now,&sec,0x123456,42,clk,&h,x)==382 && h.arqn==i%2);
            assert(sco_generate(&ahead,&sec,0x123456,42,clk,&h,y)==382 && !memcmp(x,y,382));
        }
        sco_prepare(&ahead,&sec,42,4);
        assert(sco_generate(&ahead,&sec,0x123456,42,8,&h,bits)==382 && !ahead.ahead_width);
    }
    // Two frames in one packet: every byte in its place, and damage costs only its own part.
    {
        struct lmp_packet setup=esco_setup(100);
        wide_setup(&setup,100);
        assert(setup.n==16 && setup.p[5]==2 && setup.p[6]==12 && setup.p[8]==0x26 && setup.p[9]==0x26 && setup.p[10]==60 && setup.p[12]==60);
        bool control=true;
        assert(wide_wait(0,&control,false)==0 && !control);             // voice goes first
        control=true;assert(wide_wait(4,&control,false)==2 && control);
        control=true;assert(wide_wait(6,&control,false)==0 && control);
        control=false;assert(wide_wait(6,&control,false)==6 && !control);
        control=true;assert(wide_wait(10,&control,false)==2 && !control);
        control=false;assert(wide_wait(7,&control,true)==11 && control);
        struct sco_stats out={.ev=true,.talk=true,.air=true,.ack=true},in={.ev=true,.talk=true,.air=true,.sent=2};
        uint8_t mask[WIDE_BITS],head[126],wide[WIDE_BITS],doubt[WIDE_BYTES+2]={0},octets[30];
        assert(wide_generate(&out,&sec,0x123456,42,24,&h,head,wide) && out.sent==2 && !out.ack && h.type==6 && h.arqn);
        acl_whiten(wide,WIDE_BITS,24);
        assert(br_crypt_payload(sec.key,sec.addr,24,wide,WIDE_BITS) && bt_crc16_check(wide,480,wide+480,42));
        for(unsigned frame=0;frame<2;frame++){
            air_frame(frame,octets);
            for(unsigned i=0;i<240;i++)assert(wide[240*frame+i]==((octets[i/8]>>(i%8))&1));
        }
        for(unsigned pass=0;pass<3;pass++){
            for(unsigned i=0;i<480;i++)wide[i]=(AIR_REPLY>>(i%8))&1;
            bt_crc16(wide,480,42,wide+480);
            assert(br_crypt_payload(sec.key,sec.addr,26,wide,WIDE_BITS));
            acl_whiten(wide,WIDE_BITS,26);
            if(pass==1){wide[250]^=1;doubt[31]=4;}
            in.ack=false;
            const bool good=pass<2 && wide_mask(&sec,26,mask) && wide_open(mask,42,wide);
            assert(good==!pass);
            wide_deliver(&in,pass<2?wide:NULL,doubt,good,pass<2);
            assert(in.ack==!pass);
            in.sent+=2;
        }
        // The second exchange carries the same sound and sequence bit under another clock.
        uint8_t again[WIDE_BITS],plain[WIDE_BITS];
        assert(wide_repeat(&out,&sec,42,32,again) && wide_repeat_head(&out,0x123456,42,32,false,&h,head));
        assert(h.type==6 && !h.arqn && h.seqn==(out.sequence&1) && out.sent==2);
        memcpy(plain,again,sizeof plain);
        assert(wide_mask(&sec,32,mask) && wide_open(mask,42,plain) && wide_mask(&sec,24,mask) && !wide_open(mask,42,again));
        for(unsigned frame=0;frame<2;frame++){
            air_frame(frame,octets);
            for(unsigned i=0;i<240;i++)assert(plain[240*frame+i]==((octets[i/8]>>(i%8))&1));
        }
        assert(in.received==4 && in.first_rx==1 && in.crc_errors==1 && in.air_clean==3 && in.air_bits==1);
        assert(in.kept_samples[0]==119 && in.kept_wrong[0]==0 && in.lost_frames==2);
    }
    // `second`: a damaged first copy fails its check and holds silence. The second copy is whole.
    a=(struct sco_stats){.ev=true,.talk=true,.second=true,.received=1};
    unsigned seen[3]={0};
    for(unsigned i=0;i<3000;i++){
        const uint32_t clk=(i*12)&0xfffffff,again=(clk+ESCO_AGAIN_FAST)&0xfffffff;
        uint8_t first[400],second[400];
        a.sequence=i;
        assert(sco_generate(&a,&sec,0x123456,42,clk,&h,first)==382 && esco_repeat(&a,&sec,0x123456,42,again,true,second)==382);
        acl_whiten(first+126,256,clk);acl_whiten(second+126,256,again);
        assert(br_crypt_payload(sec.key,sec.addr,clk,first+126,256) && br_crypt_payload(sec.key,sec.addr,again,second+126,256));
        assert(bt_crc16_check(first+126,240,first+366,42)==(a.copy==SECOND_GOOD) && bt_crc16_check(second+126,240,second+366,42));
        for(unsigned j=0;a.copy!=SECOND_GOOD && j<240;j++)assert(first[126+j]==!(j&1));
        assert(a.copy==SECOND_GOOD || second_tone(i)==8);
        seen[a.copy]++;
    }
    assert(seen[SECOND_ONLY]==SECOND_BEEPS*SECOND_BEEP && !seen[SECOND_NONE]);
    // Beeps fade in and out within their own frames. The first group of `edges` does not.
    a=(struct sco_stats){.ev=true,.talk=true,.edges=true};
    const unsigned abrupt=SECOND_START,faded=SECOND_START+SECOND_GROUP;
    assert(fade_sample(&a,abrupt,2048,0,30)==2048 && !fade_sample(&a,faded,2048,0,30));
    assert(!fade_sample(&a,faded+SECOND_BEEP-1,2048,29,30) && fade_sample(&a,faded+4,-2048,0,30)==-2048);
    assert(fade_sample(&a,faded+2,2048,0,30)==1024);
    for(unsigned i=1,last=0;i<120;i++){const unsigned v=fade_sample(&a,faded+i/30,2048,i%30,30);assert(v>=last && v-last<40);last=v;}
    // Control polls settle where the peer answers. A good first place is kept without trying others.
    for(unsigned good=0;good<ESCO_PLACES;good++){
        struct esco_polls polls={0};
        for(unsigned i=0;i<40;i++){const unsigned at=esco_poll_place(&polls);esco_polled(&polls,at,at==good || i%9==8);}
        assert(esco_poll_place(&polls)==good && polls.tries[good]>=28);
        if(!good)assert(polls.tries[0]==40);
    }
    a=(struct sco_stats){.ev=true,.short_ev=true};
    for(unsigned i=0;i<640;i++){
        uint32_t clk=i*8;
        assert(sco_generate(&a,&sec,0x123456,42,clk,&h,bits)==302);
        assert(sco_level(&a,&sec,clk,42,bits+126) && a.ack);
    }
    assert(a.received==640 && !a.crc_errors && a.peak>350 && a.peak<1200);
    puts("Encrypted HV3 tone loopback, clock boundaries and gating passed");
    // Frames read without a header, partly damaged, or never seen must not move or spoil the rest.
    static struct sco_stats whole,holed;
    whole=(struct sco_stats){.talk=true};holed=whole;
    uint8_t copy[400];
    unsigned kept=0;
    for(unsigned i=0;i<900;i++){
        uint32_t clk=i*12;
        assert(sco_generate(&whole,&sec,0x123456,42,clk,&h,bits)==366);
        holed.sent=whole.sent;
        memcpy(copy,bits,sizeof copy);
        assert(sco_level(&whole,&sec,clk,42,bits+126));
        if(i%10==4){                                    // no header, samples 5 to 9 hit
            for(unsigned j=126+40;j<126+80;j++)copy[j]^=j&1;
            assert(sco_partial(&holed,&sec,clk,copy+126,0x3e0,1));kept++;
        }else if(i%10==7)assert(sco_partial(&holed,&sec,clk,copy+126,REPAIR_ALL,2));
        else if(i%10!=9)assert(sco_level(&holed,&sec,clk,42,copy+126));
    }
    assert(holed.kept_frames[1]==kept && holed.kept_samples[1]==25*kept && holed.lost_frames==90);
    assert(whole.next==900 && holed.next==899);
    unsigned total=0,loudest=0;
    for(unsigned i=0;i<TALK_FRAMES/TALK_BLOCK;i++)if(whole.heard[i] && holed.heard[i]){
        const int x=whole.level[i]/(30*whole.heard[i]),y=holed.level[i]/(30*holed.heard[i]);
        assert(abs(x-y)<=60+x/8);
        total++;if((unsigned)x>loudest)loudest=x;
    }
    assert(total>=8 && loudest>500 && holed.peak<=2*whole.peak);   // CVSD overshoots after a gap
    puts("Partly read voice frames keep their place and level");
}
static void rf_trial(void){
    struct sdp_client c={.rf_cid=72,.rf_req=true,.rf_conf=true,.service=4};
    struct lmp_packet pkt;
    assert(!rf_open(&c));
    c.verified_resume=true;
    assert(rf_open(&c) && sdp_next(&c,&pkt)==2);
    assert(pkt.n==8 && pkt.p[4]==3 && pkt.p[5]==0x3f && pkt.p[7]==0x1c);
    uint8_t mux[]={3,115,1,215},pn[]={1,239,21,129,17,8,224,7,0,96,0,0,7,170};
    uint8_t dlc[]={35,115,1,2},msc[]={1,239,9,225,5,35,141,170};
    uint8_t brsf[]={33,239,21,65,84,43,66,82,83,70,61,49,13,128};
    assert(rf_input(&c,mux,sizeof mux) && c.rf.step==RF_PN);
    assert(!rf_input(&c,brsf,sizeof brsf));
    assert(rf_input(&c,pn,sizeof pn) && rf_input(&c,dlc,sizeof dlc));
    assert(rf_input(&c,msc,sizeof msc) && c.rf.step==RF_DATA);
    brsf[13]^=1;
    assert(!rf_input(&c,brsf,sizeof brsf) && !c.rf.lines);
    brsf[13]^=1;
    assert(rf_input(&c,brsf,sizeof brsf) && c.rf.lines==1 && c.rf.ag.stage==AG_INDICATORS);
    c.rf.credits=0;
    assert(rf_drain(&c) && c.rf.used);
    c.rf.credits=1;
    assert(rf_drain(&c) && !c.rf.used && !c.rf.credits);
    puts("RFCOMM initiator, credit flow, HFP, invalid FCS and gating passed");
}
static void early_trial(void){
    const uint8_t info[]={6,0,1,0,10,7,2,0,2,0},channel[]={8,0,1,0,2,17,4,0,1,0,0x57,0};
    const uint8_t descriptor[]={18,0,0x41,0,6,0,9,0,13,0x35,3,0x19,0x11,0x1f,2,0,0x35,3,9,0,4,0};
    struct lmp_packet p;
    struct sdp_client c={0};
    // In the clear: say what we support, refuse a channel, ignore the rest.
    sdp_early(&c,false,2,info,sizeof info);
    sdp_early(&c,false,2,channel,sizeof channel);
    sdp_early(&c,false,2,descriptor,sizeof descriptor);
    sdp_early(&c,false,1,info,sizeof info);
    sdp_early(&c,false,2,info,9);
    assert(c.pending==2 && !c.inbound && !c.early[0] && !c.started);
    assert(sdp_next(&c,&p)==2 && p.p[4]==11 && p.p[5]==7);
    assert(sdp_next(&c,&p)==2 && p.p[4]==3 && p.p[5]==17 && !p.p[8] && p.p[10]==0x57 && p.p[12]==3);
    assert(sdp_start(&c) && !c.inbound);
    // Encrypted, but still before the checks: the channel opens after them.
    memset(&c,0,sizeof c);
    sdp_early(&c,true,2,channel,sizeof channel);
    assert(!c.pending && !c.inbound);
    assert(sdp_start(&c) && c.inbound==0x57);
    assert(sdp_next(&c,&p)==2 && p.p[4]==10);
    assert(sdp_next(&c,&p)==2 && p.p[4]==3 && p.p[8]==0x41 && !p.p[12]);
    puts("SSP SIG: early questions answered, early channels held or refused");
}
static bool take_line(void *ctx,const char *s){
    struct rf_link *r=ctx;
    memcpy(r->buffer+r->used,s,strlen(s));r->used+=strlen(s);
    return true;
}
// A headset that takes a music connection, as far as `until`. It answers what the board sent, in order.
struct music_peer { unsigned until,opened,sets,opens,accepted,interim; bool refuse_all; uint8_t set[14],reply[32]; unsigned reply_n; };
static void to_board(struct sdp_client *c,unsigned cid,const uint8_t *p,unsigned n){
    uint8_t f[120]={(uint8_t)n,0,(uint8_t)cid,(uint8_t)(cid>>8)};
    memcpy(f+4,p,n);
    for(unsigned at=0;at<n+4;at+=17)assert(sdp_receive(c,at?1:2,f+at,n+4-at>17?17:n+4-at));
}
static void to_board_sig(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n){
    uint8_t b[64]={(uint8_t)code,(uint8_t)id,(uint8_t)n,0};
    memcpy(b+4,p,n);
    to_board(c,1,b,n+4);
}
static void music_answer(struct sdp_client *c,struct music_peer *h,unsigned cid,const uint8_t *p,unsigned n){
    if(cid==1){
        if(p[0]==2){
            assert(n==8 && (p[4]==25 || p[4]==23) && !p[5]);
            const bool no=h->refuse_all;
            to_board_sig(c,3,p[1],(uint8_t[]){no?0:p[6]+0x20,0,p[6],0,no?2:0,0,0,0},8);
            if(no)return;
            h->opened++;
            // Its own settings, with a buffer size, a flush time and basic mode.
            to_board_sig(c,4,9,(uint8_t[]){p[6],0,0,0,1,2,0xa0,2,2,2,0xff,0xff,4,9,0,0,0,0,0,0,0,0,0},23);
        }else if(p[0]==4)to_board_sig(c,5,p[1],(uint8_t[]){p[4]-0x20,0,0,0,0,0},6);
        return;
    }
    if(cid==MUSIC_CID+0x20 && !(p[0]&3)){
        const uint8_t ok=(p[0]&0xf0)|2;
        if(p[1]>h->until)return;
        if(p[1]==1)to_board(c,MUSIC_CID,(uint8_t[]){ok,1, 3<<2,0x10, 1<<2|2,8, 5<<2,8, 6<<2,8},10);   // a video place, one in use, two free
        else if(p[1]==2 && p[2]==5<<2)to_board(c,MUSIC_CID,(uint8_t[]){ok,2,1,0,7,8,0,2,0x80,1,1,0x80,0,0},14);         // AAC only
        else if(p[1]==2)to_board(c,MUSIC_CID,(uint8_t[]){ok,2,1,0,7,6,0,0,0x3f,0xff,2,40,8,0},14);
        else if(p[1]==3){h->sets++;assert(n==14);memcpy(h->set,p,n);to_board(c,MUSIC_CID,(uint8_t[]){ok,3},2);}
        else if(p[1]==6){h->opens++;to_board(c,MUSIC_CID,(uint8_t[]){ok,6},2);}
        return;
    }
    assert(n<=sizeof h->reply);
    memcpy(h->reply,p,n);h->reply_n=n;
}
static void music_run(struct sdp_client *c,struct music_peer *h){
    uint8_t f[128];
    unsigned have=0;
    for(unsigned idle=0;idle<12;idle++){
        assert(sdp_poll(c));
        struct lmp_packet p;
        while(sdp_next(c,&p)){
            memcpy(f+have,p.p,p.n);have+=p.n;idle=0;
            if(have>=4 && have==f[0]+4u){have=0;music_answer(c,h,f[2],f+4,f[0]);}
        }
    }
    assert(!have);
}
static struct sdp_client music_client(unsigned how){
    struct sdp_client c={.started=true,.service=4,.verified_resume=true,.closing=true,.closed=true,.cid=0x90,.rf_requested=true,
                         .rf_cid=72,.rf_req=true,.rf_conf=true,.rf={.step=RF_DATA,.granted=7,.ag={.stage=AG_READY}}};
    c.music.how=how;
    return c;
}
static void music_trial(void){
    uint8_t set[4];
    assert(music_choose((uint8_t[]){0xff,0xff,2,64},set) && !memcmp(set,(uint8_t[]){0x21,0x15,2,53},4));
    assert(music_choose((uint8_t[]){0x18,0x8a,10,30},set) && !memcmp(set,(uint8_t[]){0x18,0x8a,10,30},4));
    assert(!music_choose((uint8_t[]){0x0f,0xff,2,53},set) && !music_choose((uint8_t[]){0xff,0xff,60,20},set));
    // Refused, as before.
    struct music_peer h={.until=9};
    struct sdp_client c=music_client(BR_HEADSET_MUSIC_REFUSE);
    music_run(&c,&h);
    assert(!h.opened && !c.rf.ag.noted);
    to_board_sig(&c,2,7,(uint8_t[]){25,0,0x57,0},4);
    struct lmp_packet p;
    assert(sdp_next(&c,&p)==2 && p.p[4]==3 && p.p[12]==2 && p.p[10]==0x57);
    // The whole way: the first free place that takes SBC, the stream open but never started, then remote control.
    c=music_client(BR_HEADSET_MUSIC_OPEN);
    music_run(&c,&h);
    assert(c.music.step==MUSIC_READY && h.opened==3 && h.sets==1 && h.opens==1);
    assert(!memcmp(h.set+2,(uint8_t[]){6<<2,1<<2,1,0,7,6,0,0,0x21,0x15,2,40},12));
    assert(c.rf.ag.noted==3 && c.rf.ag.notes[2].kind==BR_HEADSET_SIGN_MUSIC && c.rf.ag.notes[2].value==MUSIC_REMOTE);
    c.rf.ag.noted=0;
    // Buttons: play pressed and let go. Accepted both times, noted once.
    const uint8_t play[]={0x30,0x11,0x0e,0,0x48,0x7c,0x44,0},let_go[]={0x40,0x11,0x0e,0,0x48,0x7c,0xc4,0};
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,play,8);music_run(&c,&h);
    assert(h.reply_n==8 && !memcmp(h.reply,(uint8_t[]){0x32,0x11,0x0e,9,0x48,0x7c,0x44,0},8));
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,let_go,8);music_run(&c,&h);
    assert(h.reply[0]==0x42 && h.reply[3]==9 && h.reply[6]==0xc4);
    assert(c.rf.ag.noted==1 && c.rf.ag.notes[0].kind==BR_HEADSET_SIGN_KEY && c.rf.ag.notes[0].value==0x44);
    // What else a remote control asks before it sends any.
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,(uint8_t[]){0,0x11,0x0e,1,0xff,0x30,0xff,0xff,0xff,0xff,0xff},11);music_run(&c,&h);
    assert(h.reply_n==11 && !memcmp(h.reply+3,(uint8_t[]){0xc,0xff,0x30,7,0x48,0xff,0xff,0xff},8));
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,(uint8_t[]){0,0x11,0x0e,1,0x48,0,0,0x19,0x58,0x10,0,0,1,3},14);music_run(&c,&h);
    assert(h.reply_n==16 && h.reply[3]==0xc && !memcmp(h.reply+11,(uint8_t[]){0,3,3,1,1},5));
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,(uint8_t[]){0,0x11,0x0e,3,0x48,0,0,0x19,0x58,0x31,0,0,5,1,0,0,0,0},18);music_run(&c,&h);
    assert(h.reply_n==15 && h.reply[3]==0xf && !memcmp(h.reply+11,(uint8_t[]){0,2,1,0},4));
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,(uint8_t[]){0,0x11,0x0e,0,0x48,0,0,0x19,0x58,0x50,0,0,1,9},14);music_run(&c,&h);
    assert(h.reply_n==14 && h.reply[3]==8);
    to_board(&c,MUSIC_CID+MUSIC_REMOTE,(uint8_t[]){0x50,0x12,0x34,0},4);music_run(&c,&h);
    assert(h.reply_n==3 && h.reply[0]==0x53 && h.reply[1]==0x12);
    // It wants to start the music: not now. The end of a channel is confirmed, and the call goes on.
    to_board(&c,MUSIC_CID,(uint8_t[]){0x70,7,1<<2},3);music_run(&c,&h);
    assert(!c.failed && c.rf.step==RF_DATA);
    to_board_sig(&c,6,33,(uint8_t[]){MUSIC_CID,0,MUSIC_CID+0x20,0},4);
    assert(sdp_next(&c,&p)==2 && p.p[4]==7 && p.p[5]==33 && !c.music.channel[0].remote);
    // Only a look: what it has, and nothing set.
    h=(struct music_peer){.until=9};
    c=music_client(BR_HEADSET_MUSIC_LOOK);
    music_run(&c,&h);
    assert(h.opened==1 && !h.sets && c.music.step==MUSIC_READY);
    // A headset that opens it by itself is served in the same way.
    c=music_client(BR_HEADSET_MUSIC_OPEN);
    c.rf.ag.stage=AG_EVENTS;                    // before the board gets to it
    to_board_sig(&c,2,7,(uint8_t[]){25,0,0x57,0},4);
    assert(sdp_next(&c,&p)==2 && p.p[4]==3 && p.p[8]==MUSIC_CID && !p.p[12] && c.music.channel[0].remote==0x57);
    // It finds both services, and only those it looked for.
    uint8_t found[100];
    assert(music_records((uint8_t[]){0x35,3,0x19,0x11,0x0a,0,99},7,found)==44 && found[1]==42 && found[9]==0x0a && found[22]==25);
    assert(!memcmp(found+31,(uint8_t[]){9,0,9,0x35,8,0x35,6,0x19,0x11,0x0d,9,1,3},13) && found[27]==0x19);
    assert(music_records((uint8_t[]){0x35,3,0x19,0x11,0x0e},5,found)==44 && found[9]==0x0c && found[22]==23 && found[27]==0x17);
    assert(music_records((uint8_t[]){0x35,3,0x19,1,0},5,found)==88 && !music_records((uint8_t[]){0x35,3,0x19,0x11,0x1f},5,found));
    assert(!music_records((uint8_t[]){0x35,9,0x19,0x11,0x0a},5,found) && !music_records(found,1,found));
    // Turned down, or no answer at some point: the call stays.
    h=(struct music_peer){.refuse_all=true};
    c=music_client(BR_HEADSET_MUSIC_OPEN);
    music_run(&c,&h);
    assert(!c.failed && !h.opened && c.music.step==MUSIC_GIVEN_UP);
    for(unsigned until=0;until<7;until++){
        h=(struct music_peer){.until=until};
        c=music_client(BR_HEADSET_MUSIC_OPEN);
        music_run(&c,&h);
        assert(!c.failed);
    }
    // Everything a headset may ask in one go, before the board can send: it looks for both services, opens both channels
    // and asks for the state of the hands-free line. That last answer must fit, or the call ends.
    c=music_client(BR_HEADSET_MUSIC_OPEN);
    c.inbound=0x55;c.inbound_conf=c.inbound_req=true;c.rf.dlci=8;c.rf.ag.stage=AG_EVENTS;
    to_board(&c,0x41,(uint8_t[]){6,0,1,0,13,0x35,3,0x19,1,0,2,0,0x35,3,9,0,4,0},18);
    for(unsigned i=0;i<2;i++){
        to_board_sig(&c,2,7+i,(uint8_t[]){i?23:25,0,0x57+i,0},4);
        to_board_sig(&c,4,9+i,(uint8_t[]){MUSIC_CID+(i?MUSIC_REMOTE:0),0,0,0},4);
        to_board_sig(&c,5,(i?MUSIC_REMOTE:0)+0x74,(uint8_t[]){MUSIC_CID+(i?MUSIC_REMOTE:0),0,0,0,0,0},6);
    }
    const uint8_t msc[]={1,0xef,9,0xe3,5,0x23,0x8d,0};
    uint8_t line[8];
    memcpy(line,msc,8);
    unsigned sum=255;
    for(unsigned i=0;i<2;i++){sum^=line[i];for(unsigned b=0;b<8;b++)sum=(sum>>1)^((sum&1)?0xe0:0);}
    line[7]=255-sum;
    to_board(&c,0x42,line,8);
    assert(c.music.channel[MUSIC_CONTROL].theirs && c.music.channel[MUSIC_REMOTE].theirs);
    // The headset hangs up, and the new call is announced step by step with time between, on the open connection.
    c=music_client(BR_HEADSET_MUSIC_REFUSE);
    c.rf.ag.events=c.rf.ag.local_call=c.rf.ag.stay=true;c.rf.ag.call_step=4;c.rf.credits=20;c.rf.mtu=96;c.rf.dlci=8;
    unsigned lines=0,at[5]={0};
    for(unsigned k=0;k<200;k++){
        if(k==3){
            const uint8_t tap[]="AT+CHUP\r";
            assert(ag_feed(&c.rf.ag,tap,8,take_line,&c.rf));
        }
        assert(sdp_poll(&c) && !c.failed && !c.rf.ag.hangup);
        bool sent=false;
        while(sdp_next(&c,&p))sent=true;
        if(sent && lines<5)at[lines++]=k;
    }
    assert(lines==5 && c.rf.ag.call_step==4 && !c.rf.ag.again);
    for(unsigned i=1;i<5;i++)assert(at[i]-at[i-1]>=4 && at[i]-at[i-1]<=10);
    // Without news of calls the connection stays as well.
    c.rf.ag.again=true;c.rf.ag.call_step=0;c.rf.ag.events=false;
    for(unsigned k=0;k<20;k++){assert(sdp_poll(&c) && !c.failed);while(sdp_next(&c,&p)){}}
    assert(!c.rf.ag.again);
    // Damaged or hostile messages on its channels never end the call either.
    h=(struct music_peer){.until=9};
    c=music_client(BR_HEADSET_MUSIC_OPEN);
    music_run(&c,&h);
    unsigned rnd=1;
    for(unsigned k=0;k<200000;k++){
        uint8_t b[40];
        for(unsigned i=0;i<sizeof b;i++){rnd=rnd*1664525u+1013904223u;b[i]=rnd>>24;}
        const unsigned which=b[39]%4,n=2+b[38]%34;
        if(which==3){
            static const uint8_t codes[]={3,4,5,7};
            b[0]=MUSIC_CID+b[0]%3;b[1]=0;b[2]=MUSIC_CID+b[2]%3;b[3]=0;
            to_board_sig(&c,codes[b[37]&3],0x71+b[36]%6,b,n);
        }else{
            if(b[37]&1)b[0]&=0xf0;
            if(which==MUSIC_REMOTE){b[1]=0x11;b[2]=0x0e;}
            to_board(&c,MUSIC_CID+which,b,n);
        }
        assert(!c.failed && c.rf.step==RF_DATA && c.pending<=SDP_QUEUE);
        if(b[35]&1){while(sdp_next(&c,&p)){}}
        assert(sdp_poll(&c));
        c.rf.ag.noted=0;
    }
    puts("Music connection: opened, looked at, refused, stalled, buttons and 200000 damaged messages passed");
}
static void sdp_trial(void){
    struct sdp_client c={0};
    struct lmp_packet p;
    early_trial();
    assert(sdp_start(&c) && sdp_next(&c,&p)==2 && p.n==10);
    {
        struct sdp_client in=c;
        const uint8_t req[]={8,0,1,0,2,17,4,0,1,0,0x57,0};
        const uint8_t cfg[]={8,0,1,0,4,18,4,0,0x41,0,0,0};
        const uint8_t ok[]={10,0,1,0,5,0x64,6,0,0x41,0,0,0,0,0};
        const uint8_t lookup[]={18,0,0x41,0,6,0,9,0,13,0x35,3,0x19,0x11,0x1f,2,0,0x35,3,9,0,4,0};
        const uint8_t disc[]={8,0,1,0,6,19,4,0,0x41,0,0x57,0};
        assert(sdp_receive(&in,2,req,sizeof req) && in.inbound==0x57);
        assert(sdp_next(&in,&p)==2 && p.p[4]==3 && p.p[8]==0x41);
        assert(sdp_next(&in,&p)==2 && p.p[4]==4 && p.p[8]==0x57);
        assert(!sdp_receive(&in,2,lookup,sizeof lookup));
        assert(sdp_receive(&in,2,cfg,sizeof cfg) && sdp_next(&in,&p)==2 && p.p[4]==5);
        assert(sdp_receive(&in,2,ok,sizeof ok) && in.inbound_stage==7);
        assert(sdp_receive(&in,2,lookup,sizeof lookup));
        assert(sdp_next(&in,&p)==2 && p.p[2]==0x57 && p.p[4]==7 && p.p[6]==9);
        assert(sdp_receive(&in,2,disc,sizeof disc) && in.inbound_stage==15 && !in.inbound);
        assert(sdp_next(&in,&p)==2 && p.p[4]==7);
    }
    for(int i=0;i<24;i++)assert(sdp_poll(&c));
    assert(sdp_next(&c,&p)==2 && p.n==12);
    const uint8_t connected[]={12,0,1,0,3,0x62,8,0,0x44,0,0x40,0,0,0,0,0};
    assert(sdp_receive(&c,2,connected,sizeof connected));
    assert(sdp_next(&c,&p)==2 && p.p[4]==4);
    const uint8_t conf[]={8,0,1,0,4,6,4,0,0x40,0,0,0};
    const uint8_t answer[]={10,0,1,0,5,0x63,6,0,0x40,0,0,0,0,0};
    assert(sdp_receive(&c,2,conf,sizeof conf) && sdp_next(&c,&p)==2 && p.p[4]==5);
    assert(sdp_receive(&c,2,answer,sizeof answer) && c.queried);
    assert(sdp_next(&c,&p)==2 && p.p[2]==0x44 && p.n==17);
    assert(sdp_next(&c,&p)==1 && p.n==5);
    uint8_t desc[]={29,0,0x40,0,7,0,1,0,24,0,21,0x35,19,0x35,17,9,0,4,0x35,12,
                    0x35,3,0x19,1,0,0x35,5,0x19,0,3,8,7,0};
    for(unsigned i=6;i<=27;i++){
        struct sdp_client d=c;
        assert(sdp_receive(&d,2,desc,i) && !d.service);
        assert(sdp_receive(&d,1,desc+i,sizeof(desc)-i) && d.service==7);
    }
    // The same answer in pieces of at most nine bytes, each asked for with the peer's own marker.
    {
        struct sdp_client d=c;
        for(unsigned at=0,part=1;at<21;at+=9,part++){
            const unsigned size=21-at<9?21-at:9,mark=at+9<21?3:0;
            uint8_t piece[32]={8+size+mark,0,0x40,0,7,0,part,0,3+size+mark,0,size};
            memcpy(piece+11,desc+11+at,size);
            piece[11+size]=mark;
            if(mark)memset(piece+12+size,0xa0+part,mark);
            const unsigned n=12+size+mark;
            assert(!d.service && sdp_receive(&d,2,piece,n));
            if(!mark)break;
            assert(sdp_next(&d,&p)==2 && p.n==17 && p.p[4]==6 && p.p[6]==part+1 && p.p[8]==16);
            assert(sdp_next(&d,&p)==1 && p.n==8 && p.p[4]==3 && p.p[5]==0xa0+part && p.p[7]==0xa0+part);
        }
        assert(d.service==7 && d.listed==21);
    }
    desc[31]=31;
    assert(!sdp_receive(&c,1,desc,10));
    assert(sdp_receive(&c,2,desc,11) && !sdp_receive(&c,1,desc+11,sizeof desc-11));
    puts("HFP SDP 22 split positions and malformed channel checks passed");
}
#include "tinycrypt/ecc.h"
#include "tinycrypt/ecc_dh.h"

// Core Vol. 2, Part G 7.1.1.1 data set 1. Host test only.
static void sig_agreement(void){
    const uint8_t priv[24]={0x1e,0x63,0x6c,0xa7,0x90,0xb5,0x0f,0x68,0xf1,0x5d,0x8d,0xbe,0x86,0x24,0x4e,0x30,0x92,0x11,0xd6,0x35,0xde,0x00,0xe1,0x6d};
    const uint8_t pub[48]={0x15,0x20,0x70,0x09,0x98,0x44,0x21,0xa6,0x58,0x6f,0x9f,0xc3,0xfe,0x7e,0x43,0x29,0xd2,0x80,0x9e,0xa5,0x11,0x25,0xf8,0xed,
                           0xb0,0x9d,0x42,0xb8,0x1b,0xc5,0xbd,0x00,0x9f,0x79,0xe4,0xb5,0x9d,0xbb,0xaa,0x85,0x7f,0xca,0x85,0x6f,0xb9,0xf7,0xea,0x25};
    const uint8_t want[24]={0xfb,0x3b,0xa2,0x01,0x2c,0x7e,0x62,0x46,0x6e,0x48,0x6e,0x22,0x92,0x90,0x17,0x5b,0x4a,0xfe,0xbc,0x13,0xfd,0xcc,0xee,0x46};
    uint8_t got[24]={0};
    uECC_Curve curve=uECC_secp192r1();
    assert(curve && uECC_valid_public_key(pub,curve)==0);
    assert(uECC_shared_secret(pub,priv,got,curve)==1 && !memcmp(got,want,24));
    assert(uECC_valid_public_key((uint8_t[48]){0},curve)!=0);
    puts("SIG P-192 agreement data set 1 passed");
}

static struct ssp trial;
static struct br_proof proof;
static void encrypted_packets(void){
    struct acl_security sec={.phase=ENC_ACTIVE,.key={1,2,3},.addr={4,5,6}};
    struct bt_header h={.lt_addr=1,.type=BT_TYPE_DM1,.flow=1};
    uint8_t in[17]={34},out[27],bits[400],llid;
    for(unsigned clk=0;clk<128;clk+=2)for(unsigned len=1;len<=17;len++){
        memset(bits,0,sizeof bits);
        assert(enc_dm1(&sec,0x123456,0x27,clk,&h,3,in,len,bits)>126);
        size_t got;
        assert(enc_receive(&sec,0x27,clk,&h,bits+126,240,&llid,out,&got));
        assert(llid==3 && got==len && !memcmp(in,out,len));
    }
    puts("1088 encrypted DM1 payload round trips passed");
}
struct br_proof *auth_session(void){return &proof;}
struct ssp *pairing_session(void){return &trial;}
void pairing_start_dh(void){assert(0 && "unexpected ECDH request");}
static void link_replay(void){
    struct pair_stats d={0};
    struct bt_header event={.type=BT_TYPE_NULL,.lt_addr=1,.arqn=1};
    pair_observe(&d,38,true,false,NULL,1,0,0,0);
    pair_observe(&d,39,true,false,&event,1,0,0,0);
    event.type=BT_TYPE_DM1;
    pair_observe(&d,40,false,true,&event,0,2,3,65);
    pair_observe(&d,41,false,true,&event,1,3,4,65);
    assert(d.requests==2 && d.no_reply==1 && d.base_ack==1 && d.first_ack==39 &&
           d.duplicates==1 && d.fresh==1 && d.accepted==1 && d.rejected==1 && d.last_rx==41);
    struct lm_setup m;
    struct bt_header h={.type=BT_TYPE_DM1,.lt_addr=1,.arqn=1,.seqn=0};
    struct lmp_packet out;
    uint8_t data[17];
    lm_start(&m,true,1);
    assert(lm_request(&m,data)==12 && data[3]==1 && data[4]==1);
    m.step=LM_ACCEPTED;
    m.delivered=true;
    assert(!lm_post_setup(&m) && !m.length);
    m.peer_complete=true;
    assert(!lm_post_setup(&m) && lm_request(&m,data)==1 && data[0]==98);
    event.type=BT_TYPE_NULL;
    event.arqn=0;
    lm_rx(&m,&event,NULL,0);
    assert(!lm_post_setup(&m) && !m.local_complete && m.length==1);
    event.arqn=1;
    lm_rx(&m,&event,NULL,0);
    assert(lm_post_setup(&m) && m.local_complete && !m.length);
    assert(ssp_begin(&trial,1,2,&out));
    lm_queue(&m,&out);
    assert(lm_request(&m,data)==5 && data[1]==25);
    const uint8_t response[]={254,26,3,0,2};
    lm_rx(&m,&h,response,sizeof response);
    assert(trial.phase==SSP_HEADER && m.ack && m.length==4);
    h.arqn=0;
    lm_rx(&m,&h,response,sizeof response);
    assert(trial.phase==SSP_HEADER && m.ack && m.length==4);
    assert(lm_request(&m,data)==4 && data[0]==122);
    h.arqn=1;h.seqn=1;
    lm_rx(&m,&h,(uint8_t[]){6,61},2);
    assert(trial.phase==SSP_TX1 && m.ack && lm_request(&m,data)==17);
    // The acknowledgement of the start of encryption is lost, and the peer's answer follows.
    // It proves the request arrived. Anything else has to wait for the acknowledgement.
    // A headset that prefers a shorter retransmission window is asked once more, then followed.
    {
        struct lm_setup v;
        struct bt_header vh={.type=BT_TYPE_DM1,.lt_addr=1,.arqn=1,.seqn=0};
        lm_start(&v,false,1);
        v.step=LM_ACCEPTED;v.security.phase=ENC_VERIFIED;v.extended_voice=v.sco_pending=true;
        struct lmp_packet ask=esco_setup(48),reply;
        ask.p[7]=ESCO_WINDOW;
        lm_queue(&v,&ask);
        reply=ask;reply.p[7]=2;reply.p[15]=1;
        vh.arqn=0;
        lm_rx(&v,&vh,reply.p,16);               // before it has acknowledged our request
        assert(v.step==LM_ACCEPTED && !v.ack && !v.voice_counters && v.length==16);
        vh.arqn=1;
        lm_rx(&v,&vh,reply.p,16);
        assert(v.ack && v.sco_pending && lm_request(&v,data)==16 && data[7]==ESCO_WINDOW && data[15]==1 && data[5]==ask.p[5]);
        vh.seqn=1;
        lm_rx(&v,&vh,reply.p,16);
        assert(lm_request(&v,data)==16 && data[7]==2 && v.voice_request[7]==2 && !memcmp(data,ask.p,7));
        const uint8_t yes[4]={254,1,127,12};
        vh.seqn=0;
        lm_rx(&v,&vh,yes,4);
        assert(v.sco_active && !v.sco_pending && v.step==LM_ACCEPTED);
        // Another interval or packet length is not ours to give.
        lm_start(&v,false,1);
        v.step=LM_ACCEPTED;v.security.phase=ENC_VERIFIED;v.extended_voice=v.sco_pending=true;
        lm_queue(&v,&ask);
        reply.p[6]=12;vh.seqn=0;
        lm_rx(&v,&vh,reply.p,16);
        assert(v.step==LM_ACCEPTED && !v.sco_pending && v.voice_refused==2);      // so try SCO next
        assert(lm_request(&v,data)==5 && !memcmp(data,(uint8_t[]){254,2,127,12,0x20},5));
        // Things we don't offer are declined. Unknown and security messages still end the link.
        static const uint8_t wanted[][3]={{46,46<<1,1},{23,23<<1,2},{19,19<<1,1},{43,(43<<1)|1,2}};
        for(unsigned i=0;i<4;i++){
            lm_start(&v,false,1);
            v.step=LM_ACCEPTED;v.security.phase=ENC_VERIFIED;v.delivered=true;vh.seqn=0;
            lm_rx(&v,&vh,wanted[i]+1,2);
            assert(v.step==LM_ACCEPTED && v.ack && v.declined==1 && v.length==3 &&
                   v.queued[0]==(8|(wanted[i][1]&1)) && v.queued[1]==wanted[i][0] && v.queued[2]==0x1a);
        }
        for(unsigned i=0;i<2;i++){
            lm_start(&v,false,1);
            v.step=LM_ACCEPTED;v.security.phase=ENC_VERIFIED;v.delivered=true;
            lm_rx(&v,&vh,i?(uint8_t[]){254,23}:(uint8_t[]){72,0},2);
            assert(i?v.step==LM_STOP:v.ack && !v.length && v.delivered && v.step==LM_ACCEPTED);
        }
        // A refusal is not the end of the connection until the fourth one.
        lm_start(&v,false,1);
        v.step=LM_ACCEPTED;v.security.phase=ENC_VERIFIED;v.extended_voice=true;
        vh.seqn=1;
        for(unsigned i=1;i<=4;i++){
            struct lmp_packet next=i<3?ask:sco_setup(48);
            v.extended_voice=i<3;v.sco_pending=true;
            lm_queue(&v,&next);
            vh.seqn^=1;
            if(i<3)lm_rx(&v,&vh,(uint8_t[]){254,2,127,12,0x0d},5);
            else lm_rx(&v,&vh,(uint8_t[]){8,43,0x0d},3);
            assert(v.voice_refused==i && !v.sco_pending && !v.sco_active && v.voice_reason==0x0d);
            assert(v.step==(i<4?LM_ACCEPTED:LM_STOP) && (i==4 || v.ack));
        }
    }
    const enum auth_phase proved=auth_session()->phase;
    trial.phase=SSP_KEY_READY;auth_session()->phase=AUTH_FINISHED;
    lm_start(&m,false,1);
    m.step=LM_ACCEPTED;m.security.phase=ENC_START;
    out=(struct lmp_packet){17,{34}};
    lm_queue(&m,&out);
    h.arqn=0;h.seqn=0;
    const unsigned seq=m.seq;
    lm_rx(&m,&h,(uint8_t[]){6,16},2);
    assert(m.step==LM_ACCEPTED && !m.ack && !m.delivered && m.security.phase==ENC_START);
    lm_rx(&m,&h,(uint8_t[]){6,17},2);
    assert(m.step==LM_ACCEPTED && m.ack && m.delivered && !m.length && m.seq==(seq^1) && m.security.phase==ENC_ACTIVE);
    lm_queue(&m,&(struct lmp_packet){6,{74,4,255,255,1,0}});
    h.seqn=1;
    lm_rx(&m,&h,(uint8_t[]){126,1},2);
    assert(m.step==LM_ACCEPTED && !m.ack && m.length==6);       // held, not a reason to hang up
    lm_rx(&m,&h,(uint8_t[]){14,0x13},2);
    assert(m.step==LM_STOP && m.reason==0x13);                  // but a detach is
    // The same loss, but the peer asks for our name before it answers.
    lm_start(&m,false,1);
    m.step=LM_ACCEPTED;m.security.phase=ENC_START;
    lm_queue(&m,&out);
    h=(struct bt_header){.type=BT_TYPE_DM1,.lt_addr=1,.seqn=0};
    lm_encrypted(&m,&h);
    lm_rx(&m,&h,(uint8_t[]){3,0},2);
    assert(m.security.phase==ENC_ACTIVE && m.step==LM_ACCEPTED && m.ack && lm_request(&m,data)==17 && data[0]==5);
    h.seqn=1;h.arqn=0;
    lm_encrypted(&m,&h);
    lm_rx(&m,&h,(uint8_t[]){6,17},2);
    assert(m.step==LM_ACCEPTED && !m.ack);          // our answer first
    h.arqn=1;
    lm_rx(&m,&h,(uint8_t[]){6,17},2);
    assert(m.step==LM_ACCEPTED && m.ack && m.delivered && m.security.phase==ENC_ACTIVE);
    // A challenge on the encrypted link gets its answer, more than once. Our own one sent back does not.
    {
        const struct br_proof saved=*auth_session();
        for(int pass=0;pass<4;pass++){
            lm_start(&m,false,1);
            m.step=LM_ACCEPTED;m.security.phase=pass==2?ENC_ACTIVE:ENC_VERIFIED;m.delivered=true;m.length=0;
            auth_session()->phase=pass?AUTH_FINISHED:AUTH_WAIT_CHALLENGE;
            memset(auth_session()->challenge,0x5a,16);
            uint8_t ask[17]={23},r[16];
            memset(ask+1,pass==3?0x5a:0x30+pass,16);
            auth_compute(&trial,true,ask+1,r);
            h=(struct bt_header){.type=BT_TYPE_DM1,.lt_addr=1,.seqn=0};
            lm_rx(&m,&h,ask,17);
            if(pass>=2){assert(m.step==LM_STOP);continue;}
            assert(m.step==LM_ACCEPTED && m.ack && lm_request(&m,data)==5 && data[0]==25 && !memcmp(data+1,r,4));
            h.type=BT_TYPE_NULL;h.arqn=1;
            lm_rx(&m,&h,NULL,0);
            assert(auth_session()->phase==AUTH_FINISHED && m.delivered);
        }
        *auth_session()=saved;
        puts("SSP SIG: repeated identity checks answered, a reflected one refused");
    }
    auth_session()->phase=proved;
    ssp_clear(&trial,sizeof trial);
}

// Emulate a responder using fixed synthetic values and the SDK's HMAC.
static void tag(uint8_t *p,const uint8_t *key,unsigned k,const uint8_t *msg,unsigned len){
    struct tc_hmac_state_struct h={0};
    uint8_t t[32];
    assert(tc_hmac_set_key(&h,key,k) && tc_hmac_init(&h) &&
           tc_hmac_update(&h,msg,len) && tc_hmac_final(t,sizeof t,&h));
    for(unsigned i=0;i<16;i++)p[i]=t[15-i];
}
static void exchange(unsigned fault){
    struct ssp s={0};
    if(fault>=9)s.local_auth=2;
    struct lmp_packet out;
    for(unsigned i=0;i<48;i++)s.pub[i]=1+i;
    for(unsigned i=0;i<16;i++)s.nonce[i]=91+i;
    assert(ssp_begin(&s,0x010203040506ULL,0x111213141516ULL,&out));
    assert(out.n==5 && out.p[1]==25 && out.p[4]==s.local_auth);
    uint8_t io[]={254,26,3,0,0};
    if(fault==1)io[4]=1;
    if(fault==2)io[3]=1;
    if(fault==3)io[4]=4;
    if(fault==4)io[0]++;
    if(fault==9)io[4]=2;
    if(fault==10)io[4]=4;       // general bonding
    if(fault==12)io[4]=5;       // wants protection we cannot give
    if((fault>=1 && fault<=4) || fault>=11){assert(!ssp_process(&s,io,5,&out));goto rejected;}
    assert(ssp_process(&s,io,5,&out) && out.n==4 && out.p[3]==48);
    uint8_t ack[]={6,61};
    uint8_t payload[3][17];
    for(int i=0;i<3;i++){
        assert(ssp_process(&s,ack,2,&out) && out.n==17 && out.p[0]==124);
        memcpy(payload[i],out.p,17);
        for(int j=1;j<=16;j++){
            int z=16*i+j-1;
            assert(out.p[j]==(z/24)*24+24-z%24);
            if(fault!=5)payload[i][j]+=50;
        }
        ack[1]=62;
    }
    assert(ssp_process(&s,ack,2,&out) && !out.n);
    assert(ssp_process(&s,(uint8_t[]){122,1,1,48},4,&out));
    for(int i=0;i<3;i++){
        if(i==2 && fault==5){assert(!ssp_process(&s,payload[i],17,&out));goto rejected;}
        assert(ssp_process(&s,payload[i],17,&out) && out.n==2 && out.p[1]==62);
    }
    for(int i=0;i<48;i++)assert(s.peer[i]==i+51);
    uint8_t m[63]={0},nonce[16],p[17]={126},dh[24]={9};
    for(int i=0;i<16;i++)nonce[i]=200+i;
    memcpy(m,s.peer,24);memcpy(m+24,s.pub,24);
    tag(p+1,nonce,16,m,49);
    if(fault==6)p[16]^=1;
    assert(ssp_process(&s,p,17,&out) && out.p[0]==128);
    assert(ssp_process(&s,(uint8_t[]){6,64},2,&out) && !out.n);
    p[0]=128;
    for(int i=0;i<16;i++)p[i+1]=nonce[15-i];
    if(fault==6){assert(!ssp_process(&s,p,17,&out));goto rejected;}
    assert(ssp_process(&s,p,17,&out) && out.p[1]==64);
    if(fault==7){assert(!ssp_finish_dh(&s,NULL,&out));goto rejected;}
    assert(ssp_finish_dh(&s,dh,&out) && out.n==17 && out.p[0]==130);
    memset(m,0,sizeof m);
    memcpy(m,s.nonce,16);memcpy(m+16,nonce,16);m[48]=s.local_auth;m[50]=3;
    memcpy(m+51,s.local,6);memcpy(m+57,s.remote,6);
    tag(p+1,dh,24,m,63);
    assert(!memcmp(out.p+1,p+1,16));
    assert(ssp_process(&s,(uint8_t[]){6,65},2,&out));
    memset(m,0,63);
    memcpy(m,nonce,16);memcpy(m+16,s.nonce,16);m[48]=io[4];m[50]=3;
    memcpy(m+51,s.remote,6);memcpy(m+57,s.local,6);
    p[0]=130;
    tag(p+1,dh,24,m,63);
    if(fault==8){p[1]^=1;assert(!ssp_process(&s,p,17,&out));goto rejected;}
    assert(ssp_process(&s,p,17,&out) && out.n==2 && out.p[1]==65);
    assert(s.phase==SSP_KEY_READY && memcmp(s.key,(uint8_t[16]){0},16));
    return;
rejected:
    assert(s.phase==SSP_FAILED && !out.n && !memcmp(s.key,(uint8_t[16]){0},16));
}
extern void test_br_auth(void);
// A damaged header that passes its 8-bit check must not end a call.
static void damaged_types(void){
    for(unsigned type=0;type<16;type++){
        assert(sco_type_fits(true,true,7,type)==(type==7 || type==BT_TYPE_NULL));
        assert(sco_type_fits(true,false,7,type)==(type!=7));
        assert(sco_type_fits(false,false,7,type));      // SCO carries control in its voice slots
    }
    puts("SSP SIG: impossible packet types on a voice link are taken as damage");
}
int main(void){
    damaged_types();
    test_br_auth();
    encrypted_packets();
    sdp_trial();
    music_trial();
    rf_trial();
    sco_trial();
    sig_agreement();
    assert(ssp_kat());
    link_replay();
    for(unsigned i=0;i<=12;i++)exchange(i);
    puts("SSP SIG f1/f2/f3 vectors, two P-192 transcripts and eight rejection cases passed");
}
