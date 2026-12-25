// SPDX-License-Identifier: AGPL-3.0-or-later
#include "central_trial.h"
#include "link_setup.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void setup_tests(void) {
    struct lm_setup m;
    struct bt_header h={.type=BT_TYPE_DM1,.lt_addr=1,.arqn=1};
    uint8_t b[17];
    lm_start(&m,true,1);
    for(int page=1;page<=2;page++){
        assert(lm_request(&m,b)==12 && b[0]==254 && b[1]==3 && b[2]==page);
        b[1]=4;b[3]=2;b[4]=9;
        h.seqn=page-1;
        lm_rx(&m,&h,b,12);
        assert(m.ack && m.seq==(page&1));
    }
    assert(m.pages==3 && m.host[0]==9 && m.controller[0]==9);
    assert(lm_request(&m,b)==1 && b[0]==102);
    h.type=BT_TYPE_NULL;
    lm_rx(&m,&h,NULL,0);
    assert(!lm_request(&m,b) && m.step==LM_CONNECT);
    assert(lm_tx_seq(&m,false)==0 && lm_tx_seq(&m,true)==1);
    lm_missed(&m,true);
    assert(m.ack);
    lm_missed(&m,false);
    assert(!m.ack && m.delivered && m.last==1);
    lm_rx(&m,&h,NULL,0);
    assert(!m.ack);
    h.type=BT_TYPE_DM1;
    lm_rx(&m,&h,NULL,0);
    assert(m.ack && m.last==1 && m.step==LM_CONNECT);
    lm_missed(&m,false);
    lm_rx(&m,&h,b,12);
    assert(m.step==LM_CONNECT);
    h.seqn=0;
    b[0]=6;b[1]=51;
    lm_rx(&m,&h,b,2);
    assert(m.step==LM_ACCEPTED && m.ack && m.last==0);
    h.seqn=1;
    b[0]=99;
    lm_rx(&m,&h,b,1);
    assert(m.peer_complete && m.step==LM_ACCEPTED && m.ack && lm_request(&m,b)==0);
    h.seqn=0;
    b[0]=3;b[1]=0;
    lm_rx(&m,&h,b,2);
    assert(lm_request(&m,b)==17 && b[0]==5 && b[2]==9 && !memcmp(b+3,"BR Lab S3",9));
    h.type=BT_TYPE_NULL;
    lm_rx(&m,&h,NULL,0);
    assert(m.delivered && !lm_request(&m,b));
    h.type=BT_TYPE_DM1;
    h.seqn=1;
    b[0]=255;b[1]=3;b[2]=1;
    lm_rx(&m,&h,b,12);
    assert(lm_request(&m,b)==12 && b[0]==255 && b[1]==4 && b[2]==1 && !b[4]);
    h.seqn=0;
    b[0]=255;b[1]=11;b[2]=1;
    lm_rx(&m,&h,b,3);
    assert(lm_request(&m,b)==5 && b[1]==2 && b[4]==0x1a);
    lm_start(&m,false,1);
    b[0]=8;b[1]=51;b[2]=0x0f;
    lm_rx(&m,&h,b,3);
    assert(m.step==LM_STOP && m.reason==0x0f);
    // A weak link can request power before host setup. Both feature pages,
    // the reply and a lost acknowledgment must still finish in order.
    lm_start(&m,true,1);
    uint8_t up[1]={31<<1},page[12]={254,4,1,1};
    h=(struct bt_header){.lt_addr=1,.type=BT_TYPE_DM1,.seqn=0};
    lm_rx(&m,&h,up,1);
    assert(m.step==LM_EXT1 && !m.ack);          // our request is not acknowledged yet
    h.arqn=1;
    lm_rx(&m,&h,up,1);
    assert(m.step==LM_EXT1 && m.ack && lm_request(&m,b)==1 && b[0]==(33<<1));
    h.arqn=0;h.seqn=1;
    lm_rx(&m,&h,page,12);
    assert(m.step==LM_EXT1 && !m.ack && lm_request(&m,b)==1);
    h.arqn=1;
    lm_rx(&m,&h,page,12);
    assert(m.step==LM_CONNECT && m.ack && m.power_requests==1);
    assert(lm_request(&m,b)==1 && b[0]==(51<<1));
    // With steps left, a request moves one step and needs no reply. Only the limits answer.
    lm_start(&m,false,1);
    m.power=3;m.power_min=3;m.power_max=4;
    uint8_t down[1]={32<<1};
    h=(struct bt_header){.lt_addr=1,.type=BT_TYPE_DM1,.arqn=1,.seqn=0};
    lm_rx(&m,&h,up,1);
    assert(m.power==4 && m.ack && !lm_request(&m,b));
    lm_rx(&m,&h,up,1);                          // a retransmission is not a second request
    assert(m.power==4 && !lm_request(&m,b));
    h.seqn=1;
    lm_rx(&m,&h,up,1);
    assert(m.power==4 && m.ack && lm_request(&m,b)==1 && b[0]==(33<<1));
    m.delivered=true;m.length=0;h.seqn=0;
    lm_rx(&m,&h,down,1);
    assert(m.power==3 && m.ack && !lm_request(&m,b));
    h.seqn=1;
    lm_rx(&m,&h,down,1);
    assert(m.power==3 && lm_request(&m,b)==1 && b[0]==(34<<1));
    // The peer may ask for our features and version before it accepts the connection.
    lm_start(&m,false,1);
    uint8_t ask[9]={79},version[6]={75};
    h=(struct bt_header){.lt_addr=1,.type=BT_TYPE_DM1,.arqn=1,.seqn=0};
    lm_rx(&m,&h,ask,9);
    assert(m.step==LM_CONNECT && m.ack && lm_request(&m,b)==9 && b[0]==81);
    h.seqn=1;
    lm_rx(&m,&h,version,6);
    assert(m.step==LM_CONNECT && lm_request(&m,b)==6 && b[0]==77);
    h.type=BT_TYPE_NULL;
    lm_rx(&m,&h,NULL,0);
    assert(m.step==LM_CONNECT && !lm_request(&m,b));    // the host request is not repeated
    h.type=BT_TYPE_DM1;h.seqn=0;
    b[0]=6;b[1]=51;
    lm_rx(&m,&h,b,2);
    assert(m.step==LM_ACCEPTED && m.ack);
    puts("BR extended features, host accept, rejection and duplicate tests passed");
}
static void failures(void) {
    setup_tests();
    struct br_central c;
    struct br_round r;
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41};
    uint8_t bits[400];
    struct br_rx rx={.bits=bits};
    assert(!br_page(&c,&local,&local,0,0,100));
    assert(!br_page(&c,&local,&peer,1,0,100));
    assert(br_page(&c,&local,&peer,0,0,20000));
    unsigned channels[79]={0};
    for(int round=0;round<=2048;round++) {
        assert(br_plan(&c,&r));
        assert(r.length==68 && r.count==2 && r.tick==4u*round);
        if(round<8) for(int i=0;i<2;i++) assert(!channels[r.tx[i]]++);
        if(round==2048) {
            assert(r.tx[0]==bt_hop_kernel(0x1233445,24,0,0,0,0,0));
            // k=2, offset B=8, (0-2) mod 16=14.
            break;
        }
        rx.tick=r.tick+2;
        rx.channel=r.rx[0];
        rx.length=bt_id_packet(peer.lap,bits);
        switch(round%5) {
        case 0: rx.tick++; rx.tick++; break;
        case 1: rx.channel=(rx.channel+1)%79; break;
        case 2: bits[52]^=1; break;
        case 3: rx.length--; break;
        case 4: break;
        }
        assert(!br_finish(&c,round%5!=4,&rx) && c.state==BR_PAGE);
    }
    for(int pass=0;pass<2;pass++){
        assert(br_plan(&c,&r));
        rx.channel=r.rx[1]; rx.tick=r.tick+3; rx.length=bt_id_packet(peer.lap,bits);
        assert(br_finish(&c,true,&rx) && c.state==BR_FHS);
        if(pass==0) {
            for(int j=0;j<4;j++) assert(!br_finish(&c,true,NULL));
            assert(c.state==BR_POLL);           // it may have our FHS all the same
            for(int j=0;j<16;j++) assert(c.state==BR_POLL && !br_finish(&c,true,NULL));
        } else {
            assert(br_plan(&c,&r));
            rx.channel=r.rx[0]; rx.tick=r.tick+2;
            assert(br_finish(&c,true,&rx) && c.state==BR_POLL);
            for(int j=0;j<16;j++){
                assert(br_plan(&c,&r));
                rx.channel=r.rx[0]; rx.tick=r.tick+2;
                struct bt_header h={.type=BT_TYPE_NULL,.lt_addr=2};
                rx.length=bt_encode_packet(local.lap,local.uap,(rx.tick>>1)&63,&h,NULL,0,NULL,0,bits);
                assert(!br_finish(&c,true,&rx));
            }
        }
        assert(c.state==BR_PAGE);
    }
    br_cancel(&c);
    assert(!br_plan(&c,&r) && !br_finish(&c,true,&rx));
    assert(br_inquiry(&c,0,4));
    assert(!br_finish(&c,true,NULL) && br_plan(&c,&r));
    assert(!br_finish(&c,false,NULL) && c.state==BR_TIMEOUT && !br_plan(&c,&r));
}
static void predictions(void) {
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41};
    struct br_central c;
    struct br_round current,prepared,actual;
    assert(br_page(&c,&local,&peer,0xfffffe0,0x1fff0,9000));
    for(unsigned j=0;j<4096;j++) {
        assert(br_plan(&c,&current));
        for(unsigned half=0;half<2;half++) {
            struct br_central copy=c;
            assert(br_predict_fhs(&c,half,&prepared));
            struct br_rx id={current.tick+2+half,current.rx[half],current.bits,68};
            assert(br_finish(&copy,true,&id) && copy.state==BR_FHS);
            assert(br_plan(&copy,&actual) && actual.tick==prepared.tick);
            assert(actual.tx[0]==prepared.tx[0] && actual.rx[0]==prepared.rx[0]);
            assert(prepared.length==366 && !memcmp(prepared.bits,actual.bits,366));
            assert(!br_predict_fhs(&copy,half,&prepared));
        }
        assert(!br_predict_fhs(&c,2,&prepared));
        assert(!br_finish(&c,true,NULL));
    }
    assert(br_page(&c,&local,&peer,0,0,2));
    assert(!br_predict_fhs(&c,0,&prepared));
    puts("8192 advance FHS predictions match the accepted response across both trains");
}
// With a known clock, every 11.25 ms listening window has to contain a page on its frequency,
// also when the estimate is one 1.28 s step off.
// Every moment and frequency a peer can start to listen at: how long until it hears an inquiry?
static void searched(void) {
    const double turn=BR_INQUIRY_TURN_CYCLES/240.;      // us
    static const unsigned intervals[]={1280000,1291000,2560000,2583000};
    for(unsigned i=0;i<4;i++)for(unsigned shared=0;shared<2;shared++){
        const unsigned every=intervals[i];
        double worst=0,sum=0;
        unsigned n=0;
        for(unsigned from=0;from<every;from+=3000)for(unsigned k=0;k<32;k++,n++){
            double heard=0;
            for(double at=from;!heard && at<90e6;at+=every)
                for(uint32_t t=(uint32_t)(at/turn)+1;!heard && (t+.05)*turn<at+11250;t++)
                    if(!(shared && br_inquiry_pause(t)) && br_inquiry_step(t)==((k+(unsigned)(at/1280000))&31))heard=t*turn;
            assert(heard);
            sum+=heard;
            if(heard>worst)worst=heard;
        }
        printf("Synthetic search, peer listens every %u ms%s: heard after %.1f s on average, %.1f at worst\n",
               every/1000,shared?", Wi-Fi on":"",sum/n/1e6,worst/1e6);
        assert(worst<(shared?22e6:16e6)*every/1280000);
    }
}
// With the clock known, no more than one window in a row may fall into a pause for Wi-Fi.
static void unpaused(void) {
    static const unsigned intervals[]={2048,4096,4132,8192,8266,16384,16532};      // ticks of 312.5 us
    for(unsigned i=0;i<7;i++){
        unsigned worst=0;
        for(unsigned from=0;from<intervals[i];from++)for(unsigned missed=0,at=from;at<48000;at+=intervals[i]){
            unsigned open=0;
            for(unsigned t=at;t<at+36;t++)open+=!(t&7) && !br_page_pause(t&~7u);   // its frequency every 2.5 ms
            missed=open?0:missed+1;
            if(missed>worst)worst=missed;
        }
        printf("Synthetic page, peer listens every %u ms: at most %u windows in a row missed\n",intervals[i]*5/16,worst);
        assert(worst<=2);
    }
}
// The same for a page to a peer whose clock is unknown, through to the FHS that follows its reply.
static void called(void) {
    static const unsigned intervals[]={4096,4132,8192,8266,16384,16532};      // ticks of 312.5 us
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41,.sr=1};
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    for(unsigned i=0;i<6;i++)for(unsigned shared=0;shared<2;shared++){
        unsigned worst=0,n=0,soon=0,missed=0;
        double sum=0;
        for(unsigned from=0;from<intervals[i];from+=33)for(unsigned k=0;k<32;k++,n++){
            bool heard=false;
            for(unsigned at=from;!heard && at<400000;at+=intervals[i])for(unsigned t=(at+3)&~3u;!heard && t+1<=at+36;t+=4){
                if((shared && br_page_gentle(t,0)) || br_page_step(t)!=((k+(at>>12))&31))continue;
                heard=true;sum+=t;soon+=t<20*3200;
                if(t>worst)worst=t;
            }
            missed+=!heard;
        }
        // A search of 20 s that finds nothing is followed by another, at a new place in the pattern.
        printf("Synthetic direct page, peer listens every %u ms%s: heard after %.1f s on average, %.1f at worst, %u%% in 20 s, %u of %u never\n",
               intervals[i]*5/16,shared?", Wi-Fi on":"",sum/(n-missed)/3200,worst/3200.,soon*100/n,missed,n);
        assert(soon*100/n>=(i<2?99u:i<4?90u:50u));
    }
    for(unsigned k=0;k<32;k++){
        const uint32_t listens=k*4096+1000;         // its clock when the window opens
        struct br_central c;
        struct br_round r;
        assert(br_page(&c,&local,&peer,0,0,48000));
        c.blind=true;
        for(unsigned j=0;;j++){
            assert(j<32 && br_plan(&c,&r));
            const unsigned half=br_page_half(c.elapsed);
            if(r.tx[half]!=bt_hop_page_scan(a,listens)){assert(!br_finish(&c,true,NULL));continue;}
            assert(r.rx[half]==bt_hop_page_response(a,listens,2,0));
            struct br_rx id={r.tick+2+half,r.rx[half],r.bits,68};
            assert(br_finish(&c,true,&id) && br_plan(&c,&r));
            assert(r.tx[0]==bt_hop_page_response(a,listens,0,1));
            break;
        }
    }
}
// A page to a peer whose clock is remembered. Right, or useless because the peer was restarted since.
static void recalled(void) {
    assert(br_clock_heard(0,false,7)==7*4096+2048 && br_clock_heard(7*4096+99,true,7)==7*4096+99);
    assert(br_clock_heard(6*4096+4000,true,7)==7*4096+256 && br_clock_heard(8*4096+9,true,7)==8*4096-256);
    assert(br_clock_heard(31*4096,true,0)==256 && br_clock_heard(5,true,31)==32*4096-256 && br_clock_heard(20*4096,true,7)==7*4096+2048);
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41,.sr=1};
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    for(int wrong=0;wrong<2;wrong++){
        unsigned worst=0,n=0,lost=0,soon=0;
        double sum=0;
        for(unsigned from=0;from<4096;from+=133)for(unsigned k=wrong?2:0;k<(wrong?31u:3u);k++,n++){
            struct br_central c;
            struct br_round r;
            const uint32_t clock=((wrong?20+k:19+k)&31)*4096+77;      // right: at most one channel off
            assert(br_page(&c,&local,&peer,0,20*4096+77,48000));
            c.focus=c.blind=true;
            bool heard=false;
            while(!heard && c.elapsed<95000){
                if(!br_page_gentle(c.elapsed,c.aimed_at) && (c.elapsed+4096-from)%4096<36){
                    assert(br_plan(&c,&r));
                    // The peer keeps one frequency for a whole window.
                    if(r.tx[br_page_half(c.elapsed)]==bt_hop_page_scan(a,clock+c.elapsed-(c.elapsed+4096-from)%4096))heard=true;
                }
                if(!heard)assert(!br_finish(&c,true,NULL));
            }
            lost+=!heard;sum+=c.elapsed;soon+=heard && c.elapsed<20*3200;
            if(c.elapsed>worst)worst=c.elapsed;
        }
        printf("Recalled clock, %s, Wi-Fi on: heard after %.1f s on average, %.1f at worst, %u%% in 20 s, %u of %u not in 30 s\n",
               wrong?"wrong":"right",sum/n/3200,worst/3200.,soon*100/n,lost,n);
        assert(soon*100/n>=99 && (wrong || worst<=2u*4096+40));
    }
}
// An answer that leads nowhere still tells where the peer listens. It has to be reached again in its next two windows.
static void again(void) {
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41,.sr=1};
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    unsigned worst=0,n=0,twice=0;
    double sum=0;
    for(unsigned from=0;from<4096;from+=133)for(unsigned k=0;k<32;k++)for(unsigned turned=0;turned<4096;turned+=1024,n++){
        struct br_central c;
        struct br_round r;
        const uint32_t clock=k*4096+turned;             // the channel may change at any time between windows
        assert(br_page(&c,&local,&peer,0,0,64000));
        c.blind=true;
        uint32_t first=0;
        for(bool heard=false;!heard;){
            assert(br_plan(&c,&r));
            const uint32_t in=(c.elapsed+4096-from)%4096;
            struct br_rx id={0};
            if(c.state==BR_PAGE && in<36 && !br_page_gentle(c.elapsed,c.aimed_at)){
                const unsigned half=br_page_half(c.elapsed);
                if(r.tx[half]==bt_hop_page_scan(a,clock+c.elapsed-in)){
                    id=(struct br_rx){r.tick+2+half,r.rx[half],r.bits,68};
                    if(first){heard=true;sum+=c.elapsed-first;if(c.elapsed-first>worst)worst=c.elapsed-first;}
                    else first=c.elapsed;
                }
            }
            if(!heard)assert(br_finish(&c,true,id.bits?&id:NULL)==!!id.bits && c.state!=BR_TIMEOUT);
        }
        twice+=c.elapsed-first>4096+40;
    }
    printf("Page answer lost, Wi-Fi on: heard again after %.1f s on average, %.1f at worst, %u of %u later than the next window\n",
           sum/n/3200,worst/3200.,twice,n);
    assert(worst<=2*4096+40);
}
static void focused(void) {
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41,.sr=1};
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    unsigned worst[3]={0};
    for(int error=-1;error<=1;error++)for(unsigned phase=0;phase<32;phase++){
        const uint32_t peer_clock=phase*4096+2048;
        struct br_central c;
        struct br_round r;
        assert(br_page(&c,&local,&peer,0,(peer_clock+error*4096)&0xfffffff,16384));
        c.focus=true;
        unsigned gap=0,most=0;
        for(unsigned j=0;j<4096;j++){       // 5.12 s
            assert(br_plan(&c,&r));
            const uint8_t listen=bt_hop_page_scan(a,peer_clock+c.elapsed);
            const unsigned half=br_page_half(c.elapsed);
            gap++;
            if(r.tx[half]==listen){
                gap=0;
                // The FHS after the reply still follows the peer's sequence.
                struct br_central copy=c;
                struct br_rx id={r.tick+2+half,r.rx[half],r.bits,68};
                assert(r.rx[half]==bt_hop_page_response(a,peer_clock+c.elapsed,2,0));
                assert(br_finish(&copy,true,&id) && br_plan(&copy,&r));
                assert(r.tx[0]==bt_hop_page_response(a,peer_clock+c.elapsed,0,1));
            }
            if(gap>most)most=gap;
            assert(!br_finish(&c,true,NULL));
        }
        assert(most<=4);
        if(most>worst[error+1])worst[error+1]=most;
    }
    printf("Focused paging: at most %u, %u and %u other rounds before the right channel, clock 1.28 s off, right, 1.28 s off\n",
        worst[0],worst[1],worst[2]);
}
// Peers listen for 11.25 ms at a fixed interval. Whatever the phase, the pauses for Wi-Fi
// may cover one window but not three in a row, and the clock is known.
static void paused(void) {
    struct bt_fhs local={.lap=0x140883,.uap=0x15},peer={.lap=0x233445,.uap=0x41,.sr=1};
    const uint32_t a=((peer.uap&15u)<<24)|peer.lap;
    for(uint32_t interval=2048;interval<=8192;interval*=2){
        unsigned worst=0,first=0,trials=0;
        for(uint32_t phase=0;phase<interval;phase+=28){
            struct br_central c;
            struct br_round r;
            assert(br_page(&c,&local,&peer,0,1234*4,32768));
            c.focus=true;
            unsigned windows=0,hit=0;
            while(!hit && windows<8){
                assert(br_plan(&c,&r));
                const uint32_t at=(c.elapsed+interval-phase)%interval;
                if(at<36 && !br_page_pause(c.elapsed) &&
                   r.tx[br_page_half(c.elapsed)]==bt_hop_page_scan(a,1234*4+c.elapsed))hit=1;
                if(at>=36 && at<40)windows++;
                assert(!br_finish(&c,false,NULL));
            }
            trials++;first+=hit && !windows;
            if(windows>worst)worst=windows;
        }
        printf("Paging beside Wi-Fi, peer listens every %u ms: %u%% reached at once, at most %u windows missed\n",
            (unsigned)(interval*5/16),100*first/trials,worst);
        fflush(stdout);
        assert(worst<=2);
    }
}
int main(void) {
    failures();
    focused();
    recalled();
    again();
    searched();
    unpaused();
    called();
    paused();
    predictions();
    unsigned passed=0;
    for(unsigned phase=0;phase<32;phase++) for(unsigned drop=0;drop<=4;drop++)
        for(unsigned seed=0;seed<32;seed++) {
            int rc=central_trial(0xfffff80+4*seed,phase,drop,NULL);
            if(rc) {
                fprintf(stderr,"Trial line %d phase %u drop %u seed %u\n",rc,phase,drop,seed);
                return 1;
            }
            passed++;
        }
    printf("Classic central %u simulated links through feature ACK, timeout/error tests passed\n",passed);
}
