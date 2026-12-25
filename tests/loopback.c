/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Offline, synthetic bits and I/Q only. No device, antenna or captured traffic.
 */
#include "voice_packet.h"
#include "voice_pcm.h"
#include "cvsd.h"
#include "inquiry_detector.h"
#include "br_stage.h"
#include "scheduled_rx.h"
#include "filtered_rx.h"
#include "voice_repair.h"
#include "short_eir.h"
#include <math.h>
#include "bt_br/bt_gfsk.h"
#include "bt_br/bt_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(16) uint32_t dac[16384], adc[16380];
static struct bt_gfsk_tx tx;
static uint32_t rnd=17;
static uint8_t next_byte(void) {
    rnd=rnd*1664525u+1013904223u;
    return rnd>>24;
}
static int sample(uint32_t x) { return (int)((x&1023)^512)-512; }
static unsigned channel(uint32_t a, uint32_t b, bool half) {
    int v=sample(a);
    if(half) v=(v+sample(b))/2;
    return (unsigned)(v/2+(int)(next_byte()&7)-4)&1023;
}
static bool loop(const struct voice_link *l,uint8_t seed,const uint8_t *packet,
                 size_t n, const uint8_t *input, unsigned phase) {
    bt_gfsk_tx_synth(&tx,packet,n,0x12345678u,dac);
    memset(adc,0,sizeof(adc));
    // 40 MS/s transmit words to the 16 MS/s receiver. Swap I and Q packing.
    const unsigned offset=1024+phase;
    for(unsigned k=0;k<n*16;k++){
        size_t j=k*5/2;
        uint32_t a=dac[j], b=dac[j+1];
        adc[offset+k]=(channel(a,b,k&1)<<10) | channel(a>>10,b>>10,k&1);
    }
    struct bt_rx_detect rx;
    bt_rx_scan_fast(adc,16380,l->lap,&rx);
    if(!rx.found) return false;
    // Use only the coarse sync position and the known access code to
    // select the sampling phase. Hard-bit agreement alone can tie.
    if(rx.sym<14) return false;
    size_t start=(rx.sym-14)*16u;
    uint8_t decoded[400],output[30],id[68];
    bt_id_packet(l->lap,id);
    if(start>=16380 || !br_scheduled_rx(adc+start,16380-start,20,id,n,decoded,sizeof(decoded)))
        return false;
    struct bt_header h;
    return voice_unpack(l,seed,decoded+72,n-72,&h,output,sizeof(output)) &&
           !memcmp(input,output,l->octets);
}
static void codec_test(void){
    struct cvsd txstate={0}, rxstate={0}, continuous={0};
    int16_t in[2400],out[2400];
    uint8_t data[2400],one[2400];
    for(int i=0;i<2400;i++) in[i]=(int16_t)(4000*sin(i*6.283185307179586/8));
    cvsd_encode(&continuous,in,one,2400);
    for(int i=0;i<2400;i+=30){
        cvsd_encode(&txstate,in+i,data+i,30);
        cvsd_decode(&rxstate,data+i,out+i,30);
    }
    assert(!memcmp(data,one,sizeof(data)));
    assert(rxstate.estimate==txstate.estimate && rxstate.step==txstate.step);
    double energy=0,noise=0;
    for(int i=240;i<2400;i++){
        double ref=in[i-6],d=out[i]-ref;
        energy+=ref*ref;noise+=d*d;
    }
    printf("CVSD 1 kHz loopback SNR %.1f dB\n",10*log10(energy/noise));
    assert(energy>noise*10);
    struct cvsd pos={0},neg={0};
    memset(data,0,sizeof(data));
    cvsd_decode(&pos,data,out,2400);
    memset(data,255,sizeof(data));
    cvsd_decode(&neg,data,out,2400);
    assert(pos.estimate>0 && neg.estimate<0 && pos.step==neg.step);
}
static void render_test(const uint8_t *bits,unsigned n,uint32_t *bank) {
    bt_gfsk_tx_synth(&tx,bits,n,0x12345678u,bank);
}
static void stage_test(void) {
    struct br_round r={.count=2,.tx={12,47},.rx={3,51},.length=68};
    struct br_burst bursts[2];
    bt_id_packet(BT_LAP_GIAC,r.bits);
    memset(dac,0xa5,sizeof(dac));
    assert(br_stage_round(&r,dac,16384,render_test,bursts));
    assert(bursts[0].words==3260 && bursts[1].words==3260);
    assert(bursts[0].channel==12 && bursts[1].channel==47);
    assert(bursts[0].offset_cycles==0 && bursts[1].offset_cycles==75000);
    assert(bursts[0].words*6<75000);
    r.length=366;
    assert(!br_stage_round(&r,dac,16384,render_test,bursts));
    r.count=1;
    assert(br_stage_round(&r,dac,16384,render_test,bursts));
    assert(bursts[0].words==15180 && !bursts[1].words);
    r.length=382;
    memset(dac,0xa5,sizeof(dac));
    assert(!br_stage_round(&r,dac,15819,render_test,bursts));
    assert(dac[0]==0xa5a5a5a5u);
    assert(br_stage_round(&r,dac,15820,render_test,bursts));
    assert(bursts[0].words==15820);
    for(size_t i=15280;i<15820;i++) assert(!dac[i]);
    for(size_t i=15820;i<16384;i++) assert(dac[i]==0xa5a5a5a5u);
    assert(!br_stage_packet(r.bits,382,dac+1,16383,render_test));
    assert(!br_stage_packet(r.bits,397,dac,16384,render_test));
    r.bits[0]=2;
    assert(!br_stage_round(&r,dac,16384,render_test,bursts));
    puts("One-bank ID/FHS/EV3 staging, alignment and guard checks passed");
}
static void scheduled_test(void) {
    uint8_t id[68],wrong[68],decoded[400],bits[400];
    bt_id_packet(0x6b11cd,id);
    bt_id_packet(0x5b0249,wrong);
    struct bt_fhs f={.lap=0x486bed,.nap=0x1234,.uap=0x29,.lt_addr=1,.clk27_2=0x1778};
    struct bt_header h={.type=BT_TYPE_FHS,.flow=1};
    size_t n=bt_encode_packet(0x6b11cd,0x13,0x39,&h,&f,0,NULL,0,bits);
    assert(n==366);
    render_test(bits,n,dac);
    size_t words=(n+20)*16+6;
    for(unsigned offset=0;offset<=320;offset++) {
        memset(adc,0,words*sizeof(*adc));
        for(unsigned k=0;k<n*16;k++) {
            unsigned j=k*5/2;
            uint32_t a=dac[j],b=dac[j+1];
            adc[offset+k]=(channel(a,b,k&1)<<10)|channel(a>>10,b>>10,k&1);
        }
        assert(!br_scheduled_rx(adc,words,20,wrong,n,decoded,sizeof(decoded)));
        assert(!br_scheduled_rx(adc,words-1,20,id,n,decoded,sizeof(decoded)));
        assert(br_scheduled_rx(adc,words,20,id,n,decoded,sizeof(decoded)));
        assert(!memcmp(bits,decoded,n));
    }
    puts("Scheduled FHS recovered at 321 offsets, wrong codes and short buffers rejected");
    struct br_window m={0};
    for(unsigned start=0;start<=144;start++){
        memset(adc,0,8960*sizeof *adc);
        for(unsigned k=0;k<n*16;k++){
            unsigned j=k*5/2;
            uint32_t a=dac[j],b=dac[j+1];
            adc[start*16+k]=(channel(a,b,k&1)<<10)|channel(a>>10,b>>10,k&1);
        }
        unsigned pos=0;
        assert(!br_timed_rx(adc,8960,144,wrong,n,decoded,sizeof decoded,&pos));
        assert(br_timed_rx(adc,8960,144,id,n,decoded,sizeof decoded,&pos));
        assert(pos/16==start && !memcmp(decoded,bits,n));
        br_measure(&m,adc,8960,true,pos,true);
    }
    assert(m.sync==145 && m.early==46 && m.late==78 && m.valid==145 && m.long_signal>100);
    puts("Wide receive timing, ADC and address checks passed");
}
// The filtered decoder must read what the plain one reads, and still read it with noise and a
// stronger signal 3 MHz away, where the plain one fails.
static void filtered_test(void){
    static struct br_iq d;
    uint8_t id[68],wrong[68],bits[400],decoded[400];
    bt_id_packet(0x6b11cd,id);bt_id_packet(0x5b0249,wrong);
    struct bt_fhs fhs={.lap=0x486bed,.nap=0x1234,.uap=0x29,.lt_addr=1,.clk27_2=0x1778};
    struct bt_header h={.type=BT_TYPE_FHS,.flow=1};
    const unsigned n=bt_encode_packet(0x6b11cd,0x13,0x39,&h,&fhs,0,NULL,0,bits);
    render_test(bits,n,dac);
    memset(adc,0,sizeof adc);
    assert(!br_average(adc,8960,2116,&d) && !br_average(adc,8000,2080,&d));
    {   // Averages that replace the samples they come from, wherever those start behind them.
        static union { struct br_iq iq; struct { _Alignas(16) uint8_t before[offsetof(struct br_iq,i)]; uint32_t words[6480]; } raw; } m;
        for(unsigned i=0;i<8960;i++)adc[i]=(i*2654435761u)>>12;
        for(unsigned first=0;first<80;first+=16){
            assert(br_average(adc,6400,1600,&d));
            memcpy(m.raw.words+first,adc,6400*4);
            assert(br_average(m.raw.words+first,6400,1600,&m.iq));
            assert(!memcmp(m.iq.i,d.i,3200) && !memcmp(m.iq.q,d.q,3200));
        }
        memset(adc,0,sizeof adc);
    }
    {
        unsigned plain=0,filtered=0,wrong_bits=0;
        for(unsigned start=0;start<=144;start++)for(int noisy=0;noisy<2;noisy++){
            double phase=0;
            for(unsigned k=0;k<8960;k++){
                double i=0,q=0;
                if(k>=start*16+start%16 && k<start*16+start%16+n*16){
                    unsigned j=(k-start*16-start%16)*5/2;
                    i=sample(dac[j])/16.;q=sample(dac[j]>>10)/16.;
                }
                if(noisy){
                    phase+=6.283185307179586*(3+0.16*((k/16*7)%3-1.))/16;
                    i+=48*cos(phase)+(next_byte()%9)-4;q+=48*sin(phase)+(next_byte()%9)-4;
                }
                adc[k]=((unsigned)lrint(i)&1023)<<10|((unsigned)lrint(q)&1023);
            }
            unsigned pos=0;
            assert(br_average(adc,8960,4*(144+n)+4,&d));
            assert(!br_filtered_rx(&d,144,wrong,n,decoded,sizeof decoded,&pos,NULL));
            assert(!br_filtered_rx(&d,144,id,n,decoded,n-1,&pos,NULL));
            bool ok=br_filtered_rx(&d,144,id,n,decoded,sizeof decoded,&pos,NULL);
            if(!noisy){assert(ok && !memcmp(decoded,bits,n));continue;}
            filtered+=ok;
            if(ok)for(unsigned j=68;j<n;j++)wrong_bits+=decoded[j]!=bits[j];
            plain+=br_timed_rx(adc,8960,144,id,n,decoded,sizeof decoded,&pos) && !memcmp(decoded,bits,n);
        }
        printf("Channel filter: strong neighbour, found %u/145, wrong bits %u, plain decoder %u/145\n",filtered,wrong_bits,plain);
        assert(filtered==145 && !wrong_bits && !plain);
    }
}
// Every reply length used to search, page and set up a link, at every start the search covers.
static void channel_rx_test(void){
    static struct br_iq d;
    static const unsigned widths[]={68,126,276,366,400};
    uint8_t id[68],wrong[68],bits[400],decoded[400];
    bt_id_packet(0x6b11cd,id);bt_id_packet(0x5b0249,wrong);
    for(unsigned w=0;w<sizeof widths/sizeof *widths;w++){
        const unsigned n=widths[w],words=(n+22)*16;
        memcpy(bits,id,68);
        for(unsigned j=68;j<n;j++)bits[j]=next_byte()&1;
        render_test(bits,n,dac);
        for(unsigned start=0;start<=320;start++){
            for(unsigned k=0;k<words;k++){
                int i=(int)(next_byte()%5)-2,q=(int)(next_byte()%5)-2;
                if(k>=start && k<start+n*16){const unsigned j=(k-start)*5/2;i+=sample(dac[j])/16;q+=sample(dac[j]>>10)/16;}
                adc[k]=((unsigned)i&1023)<<10|((unsigned)q&1023);
            }
            memset(&d,0x55,sizeof d);       // an earlier capture must not matter
            assert(!br_channel_rx(adc,words,20,wrong,n,decoded,sizeof decoded,NULL,&d));
            assert(!br_channel_rx(adc,words-1,20,id,n,decoded,sizeof decoded,NULL,&d));
            assert(br_channel_rx(adc,words,20,id,n,decoded,sizeof decoded,NULL,&d));
            assert(!memcmp(bits,decoded,n));
        }
    }
    puts("Channel filter: every setup reply length read at 321 offsets");
}
// A call from a headset is an ID alone, at any time. It is found wherever it falls into a longer capture.
static void page_heard_test(void){
    static struct br_iq d;
    const unsigned n=68,slack=BR_CALL_SLACK,words=BR_CALL_SAMPLES;
    uint8_t id[68],wrong[68],decoded[68];
    bt_id_packet(0x6b11cd,id);bt_id_packet(0x6b11ce,wrong);
    render_test(id,n,dac);
    for(unsigned start=0;start<=slack*16;start+=7){
        for(unsigned k=0;k<words;k++){
            int i=(int)(next_byte()%5)-2,q=(int)(next_byte()%5)-2;
            if(k>=start && k<start+n*16){const unsigned j=(k-start)*5/2;i+=sample(dac[j])/16;q+=sample(dac[j]>>10)/16;}
            adc[k]=((unsigned)i&1023)<<10|((unsigned)q&1023);
        }
        assert(br_channel_rx(adc,words,slack,id,n,decoded,sizeof decoded,NULL,&d));
        assert(!br_channel_rx(adc,words,slack,wrong,n,decoded,sizeof decoded,NULL,&d));
    }
    for(unsigned t=0;t<3000;t++){
        for(unsigned k=0;k<words;k++)adc[k]=(unsigned)next_byte()<<11|next_byte()<<1;
        assert(!br_channel_rx(adc,words,slack,id,n,decoded,sizeof decoded,NULL,&d));
    }
    // One channel in 22 ms. Within a second all 32, and never the same half of them twice in a row.
    unsigned seen=0;
    for(unsigned turn=0;turn<32;turn++){
        const unsigned x=br_call_step(turn);
        assert(x<32 && ((x^br_call_step(turn+1))&16));
        seen|=1u<<x;
    }
    assert(seen==0xffffffff);
    puts("A headset's call: heard at every place, not in noise, on all channels");
}
// A burst over the access code or the header must not cost the sound, and only the hit part is dropped.
static void partial_test(void){
    static struct br_iq d;
    uint8_t id[68],bits[400],decoded[400],blind[240];
    bt_id_packet(0x6b11cd,id);
    memcpy(bits,id,68);
    for(unsigned j=68;j<366;j++)bits[j]=next_byte()&1;
    render_test(bits,366,dac);
    unsigned kept_wrong=0,kept[3]={0},noise_kept=0;
    int ratio=0;
    for(unsigned trial=0;trial<96;trial++){
        // 64 us of a strong transmitter: none first, then over the access code, the header, the payload.
        const int from=trial?(int)(640+(trial%3==1?2:trial%3==2?72:140+trial)*16):100000;
        const unsigned start=640+trial%16;
        double phase=0;
        for(unsigned k=0;k<8960;k++){
            double i=(next_byte()%5)-2,q=(next_byte()%5)-2;
            if(k>=start && k<start+366*16){const unsigned j=(k-start)*5/2;i+=sample(dac[j])/16.;q+=sample(dac[j]>>10)/16.;}
            if((int)k>=from && (int)k<from+1024){
                phase+=6.283185307179586*(0.3+0.16*((k/16*7)%3-1.))/16;i+=150*cos(phase);q+=150*sin(phase);
            }
            adc[k]=((unsigned)lrint(i)&1023)<<10|((unsigned)lrint(q)&1023);
        }
        struct br_read read;
        unsigned pos;
        assert(br_average(adc,8960,2112,&d));
        const bool hit=br_filtered_rx(&d,144,id,366,decoded,sizeof decoded,&pos,&read);
        if(!trial){assert(hit && !memcmp(decoded,bits,366));ratio=read.mean*256/read.swing;}
        assert(trial%3==1 || hit);
        const int due=((int)start+2)/4;
        assert(br_blind_rx(&d,due-1+(int)(trial%2),ratio,blind,&read));
        const uint32_t bad=repair_mask(read.doubt);
        for(unsigned i=0;i<30;i++)if(!(bad>>i&1)){
            kept[trial%3]++;
            for(unsigned j=8*i;j<8*i+8;j++)kept_wrong+=blind[j]!=bits[126+j];
        }
    }
    // A capture that began during the reply still holds the sound.
    for(unsigned cut=4;cut<124;cut+=8){
        for(unsigned k=0;k<8960;k++){
            const unsigned at=k+cut*16;
            int i=(int)(next_byte()%5)-2,q=(int)(next_byte()%5)-2;
            if(at<366*16){const unsigned j=at*5/2;i+=sample(dac[j])/16;q+=sample(dac[j]>>10)/16;}
            adc[k]=((unsigned)i&1023)<<10|((unsigned)q&1023);
        }
        struct br_read read;
        assert(br_average(adc,8960,2112,&d) && br_blind_rx(&d,-4*(int)cut,ratio,blind,&read));
        assert(!repair_mask(read.doubt) && !memcmp(blind,bits+126,240));
    }
    for(unsigned trial=0;trial<32;trial++){
        for(unsigned k=0;k<8960;k++)adc[k]=((unsigned)((next_byte()%21)-10)&1023)<<10|((unsigned)((next_byte()%21)-10)&1023);
        struct br_read read;
        assert(br_average(adc,8960,2112,&d));
        noise_kept+=br_blind_rx(&d,160,ratio,blind,&read) && repair_mask(read.doubt)!=REPAIR_ALL;
    }
    printf("Partial frames: kept %u%%, %u%% and %u%% of the samples, %u wrong bits, %u of 32 noise frames\n",
        100*kept[1]/960,100*kept[2]/960,100*kept[0]/960,kept_wrong,noise_kept);
    assert(kept[1]>=930 && kept[2]>=860 && kept[0]>=600 && kept_wrong<=100 && noise_kept<=2);
}
// Another transmitter coming on during the reply leaves many uncertain bits. Noise does not.
static void collision_test(void){
    static struct br_iq d;
    uint8_t id[68],bits[400],decoded[400];
    bt_id_packet(0x6b11cd,id);
    struct bt_fhs fhs={.lap=0x486bed,.nap=0x1234,.uap=0x29,.lt_addr=1,.clk27_2=0x1778};
    struct bt_header h={.type=BT_TYPE_FHS,.flow=1};
    const unsigned n=bt_encode_packet(0x6b11cd,0x13,0x39,&h,&fhs,0,NULL,0,bits);
    render_test(bits,n,dac);
    unsigned most=0,least=400;
    for(int level=0;level<=100;level+=10)for(int offset=-1;offset<=1;offset++){
        double phase=0;
        for(unsigned k=0;k<8960;k++){
            double i=0,q=0;
            if(k>=640 && k<640+n*16){unsigned j=(k-640)*5/2;i=sample(dac[j])/16.;q=sample(dac[j]>>10)/16.;}
            if(level && k>=640+200*16){
                phase+=6.283185307179586*(offset*.3+0.16*((k/16*7)%3-1.))/16;
                i+=2*level*cos(phase);q+=2*level*sin(phase);
            }
            adc[k]=((unsigned)lrint(i+(next_byte()%5)-2)&1023)<<10|((unsigned)lrint(q+(next_byte()%5)-2)&1023);
        }
        unsigned pos=0;
        struct br_read read;
        assert(br_average(adc,8960,4*(144+n)+4,&d));
        if(!br_filtered_rx(&d,144,id,n,decoded,sizeof decoded,&pos,&read)){assert(0);}
        const unsigned weak=read.weak;
        if(!level){if(weak>most)most=weak;}
        else if(level>=40 && weak<least)least=weak;
    }
    printf("Uncertain bits: %u without a collision, at least %u with a strong one\n",most,least);
    assert(most<8 && least>=32);
}
static void detector_test(void){
    uint8_t id[68];
    unsigned trials=0;
    for(int target=0;target<=1;target++){
        bt_id_packet(target?BT_LAP_GIAC:BT_LAP_LIAC,id);
        bt_gfsk_tx_synth(&tx,id,68,0xdeadbeefu,dac);
        for(int offset=-5;offset<=5;offset++) for(unsigned start=48;start<64;start++){
            memset(adc,0,sizeof(adc));
            for(unsigned k=0;k<68*16;k++){
                uint32_t v=dac[k*5/2];
                int i=sample(v),q=sample(v>>10);
                double phi=6.283185307179586*k*(offset+0.035)/16;
                int a=lround(i*cos(phi)-q*sin(phi))+(next_byte()&15)-8;
                int b=lround(i*sin(phi)+q*cos(phi))+(next_byte()&15)-8;
                adc[start+k]=((a&1023)<<10)|(b&1023);
            }
            unsigned err=giac_errors(adc,1280,offset);
            assert(target?err<=4:err>4);
            trials++;
        }
    }
    printf("GIAC positive/negative signal tests %u passed\n",trials);
}
static void eir_test(void) {
    for(int type=BT_TYPE_DM1;type<=BT_TYPE_DH1;type++)for(int seed=32;seed<=63;seed++){
        uint8_t raw[]={2,1,6,4,9,'L','A','B'},bits[400];
        char name[8];
        struct bt_header h={.type=type};
        size_t n=bt_encode_packet(BT_LAP_GIAC,BT_DCI,seed,&h,NULL,2,raw,sizeof(raw),bits);
        assert(n>=126 && n<=400);
        assert(short_eir_name(bits,n,seed,name,sizeof(name)) && !strcmp(name,"LAB"));
        assert(!short_eir_name(bits,n,seed,name,3));
        assert(!short_eir_name(bits,127,seed,name,sizeof(name)));
        assert(!short_eir_name(bits,n,seed^1,name,sizeof(name)));
        for(int i=126;i<156;i++)bits[i]^=1;
        assert(!short_eir_name(bits,n,seed,name,sizeof(name)));
        raw[3]=6;
        n=bt_encode_packet(BT_LAP_GIAC,BT_DCI,seed,&h,NULL,2,raw,sizeof(raw),bits);
        assert(!short_eir_name(bits,n,seed,name,sizeof(name)));
    }
    // Long packets, cut off at the end of the capture: 240 bytes, the name first.
    static const uint8_t types[]={10,11,14,15};
    for(unsigned t=0;t<4;t++)for(int seed=32;seed<=63;seed++){
        const bool fec=types[t]==10 || types[t]==14;
        uint8_t body[34]={2|4|((240&31)<<3),240>>5,10,9,'B','R','H','e','a','d','s','e','t',5,3,0x1e,0x11,8,0x11,30,9,'x'};
        uint8_t raw[272],bits[400],coded[420];
        struct bt_header h={.type=types[t]};
        struct bt_whitener w;
        char name[28];
        for(unsigned i=0;i<272;i++)raw[i]=body[i/8]>>(i%8)&1;
        bt_whitener_init(&w,seed);
        uint8_t skip[18]={0};
        bt_whitener_apply(&w,skip,18);
        bt_whitener_apply(&w,raw,272);
        bt_encode_packet(BT_LAP_GIAC,BT_DCI,seed,&h,NULL,2,raw,0,bits);     // access code and header
        if(fec){bt_fec23_encode(raw,190,coded);memcpy(bits+126,coded,274);}
        else memcpy(bits+126,raw,272);
        const unsigned n=fec?400:398;
        assert(short_eir_name(bits,n,seed,name,sizeof name) && !strcmp(name,"BRHeadset"));
        assert(!short_eir_name(bits,n,seed^1,name,sizeof name));
        if(fec){
            bits[150]^=1;                   // corrected
            assert(short_eir_name(bits,n,seed,name,sizeof name) && !strcmp(name,"BRHeadset"));
        }
        for(unsigned i=126;i<142;i++)bits[i]^=1;
        assert(!short_eir_name(bits,n,seed,name,sizeof name) || strcmp(name,"BRHeadset"));
    }
    puts("64 short and 128 long EIR name and rejection tests passed");
}
static double pcm_roundtrip(int frequency,int gaps) {
    struct voice_output speaker={0};
    struct voice_input mic={0};
    const struct voice_link l={0x616cec,0x47,3,CVSD_BYTES,VOICE_EV3};
    struct bt_header h={.lt_addr=3,.type=7},rx;
    int16_t in[PCM24_SAMPLES],out[PCM24_SAMPLES];
    uint8_t data[CVSD_BYTES],decoded[CVSD_BYTES],bits[VOICE_PACKET_CAPACITY];
    double energy=0;
    for(int k=0;k<384;k++){
        for(int i=0;i<PCM24_SAMPLES;i++)
            in[i]=(int16_t)(10000*sin(6.283185307179586*frequency*(k*PCM24_SAMPLES+i)/24000.0));
        voice_output_frame(&speaker,in,data);
        uint8_t seed=(k*6)&63;
        size_t n=voice_pack(&l,seed,&h,data,sizeof data,bits,sizeof bits);
        assert(n==382);
        int lost=gaps && k>=64 && k%32<11;
        if(lost) bits[150]^=1;
        bool ok=voice_unpack(&l,seed,bits+72,n-72,&rx,decoded,sizeof decoded);
        assert(ok==!lost);
        voice_input_frame(&mic,ok?decoded:NULL,out);
        if(lost){
            assert(out[PCM24_SAMPLES-1]==0);
            if(k%32) for(int i=0;i<PCM24_SAMPLES;i++) assert(out[i]==0);
        }
        if(k>=64) for(int i=0;i<PCM24_SAMPLES;i++) energy+=(double)out[i]*out[i];
    }
    for(int k=0;k<32;k++){
        voice_output_frame(&speaker,NULL,data);
        voice_input_frame(&mic,data,out);
    }
    for(int i=0;i<PCM24_SAMPLES;i++) assert(out[i]>-64 && out[i]<64);
    return sqrt(energy/(320*PCM24_SAMPLES));
}
int main(void){
    double clean=pcm_roundtrip(1000,0),alias=pcm_roundtrip(7000,0),gaps=pcm_roundtrip(1000,1);
    printf("24 kHz PCM round trip RMS 1k %.1f, 7k %.1f, repeated 11-frame gaps %.1f\n",clean,alias,gaps);
    assert(clean>5000 && clean<9000 && alias<clean/100 && gaps>3000 && gaps<clean);
    eir_test();
    codec_test();
    assert(!bt_gfsk_tx_init(&tx,40,0.32f,0.5f,1));
    stage_test();
    scheduled_test();
    filtered_test();
    channel_rx_test();
    page_heard_test();
    partial_test();
    collision_test();
    detector_test();
    unsigned packets=0, rejected=0, correct[2]={0};
    for(int kind=0;kind<=1;kind++){
        for(int bytes=kind?1:30;bytes<=30;bytes++){
            struct voice_link l={0x616cec,0x47,3,bytes,kind};
            for(int seed=0;seed<64;seed++){
                uint8_t input[30], out[30], packet[400];
                for(int i=0;i<bytes;i++) input[i]=next_byte();
                struct bt_header h={.lt_addr=3,.type=7,.arqn=kind},decoded;
                assert(!voice_pack(&l,seed,&h,input,bytes-1,packet,sizeof(packet)));
                assert(!voice_pack(&l,seed,&h,input,bytes,packet,100));
                size_t n=voice_pack(&l,seed,&h,input,bytes,packet,sizeof(packet));
                assert(n==126u+bytes*8+(kind?16:0));
                assert(!voice_unpack(&l,seed,packet+72,n-73,&decoded,out,sizeof(out)));
                assert(voice_unpack(&l,seed,packet+72,n-72,&decoded,out,sizeof(out)));
                assert(!memcmp(input,out,bytes));
                packets++;
                if(bytes==30) correct[kind]+=loop(&l,seed,packet,n,input,seed%16);
                if(kind){
                    packet[126+seed%(8*bytes)]^=1;
                    memset(out,0xaa,sizeof(out));
                    assert(!voice_unpack(&l,seed,packet+72,n-72,&decoded,out,sizeof(out)));
                    assert(out[0]==0xaa);rejected++;
                }
            }
        }
    }
    printf("Payload round trips %u, EV3 single-bit errors rejected %u\n",packets,rejected);
    printf("Synthetic GFSK max-size packet recovery: HV3 %u/64, EV3 %u/64\n",correct[0],correct[1]);
    return correct[0]!=64 || correct[1]!=64;
}
