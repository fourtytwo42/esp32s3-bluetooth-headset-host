/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Two bits per symbol, made and read back offline. No device, antenna or captured traffic. */
#include "edr_rx.h"
#include "bt_br/bt_bb.h"
#include "bt_br/bt_gfsk.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static _Alignas(16) uint32_t dac[16384],adc[16384];
static struct bt_gfsk_tx gfsk;
static int32_t pieces[BT_EDR_PIECES][8][40];
static struct br_iq d;
static struct edr_samples space;
static uint32_t rnd=5;
static unsigned next(void){rnd=rnd*1664525u+1013904223u;return rnd>>16;}
static double normal(void){double v=0;for(int i=0;i<12;i++)v+=next()/65536.;return v-6;}
static int part(uint32_t x){return (int)((x&1023)^512)-512;}
static unsigned word(double v){long r=lround(v);if(r>511)r=511;if(r<-512)r=-512;return (unsigned)r&1023;}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    struct edr_filter f={0};
    assert(!bt_gfsk_tx_init(&gfsk,40,0.32f,0.5f,1));
    edr_init(&f);bt_edr_init(pieces,1);
    uint8_t head[126],bits[496],got[496],reply[126],id[126],doubt[62],phase[400];
    const uint32_t lap=0x123456;
    int peak=0;
    double power=0;
    // At noise 60 a perfect receiver of this kind gets one bit in 1000 wrong as well. Tuning error in kHz (the header is found up to about 60 either way), noise against a signal of 150 per sample, how many of 200 packets may be damaged.
    static const struct { int khz,noise,limit; } trial[]={{0,0,0},{50,0,0},{-50,0,0},{0,42,4},{50,42,4},{-50,42,4},{0,60,90}};
    for(unsigned c=0;c<sizeof trial/sizeof *trial;c++){
        unsigned missed=0,damaged=0,wrong=0,doubted=0,caught=0;
        for(unsigned n=0;n<200;n++){
            const struct bt_header h={.type=6,.lt_addr=2,.flow=1,.seqn=n&1};
            assert(bt_encode_packet(lap,42,n&63,&h,NULL,0,NULL,0,head)==126);
            for(unsigned i=0;i<496;i++)bits[i]=next()&1;
            memset(dac,0,sizeof dac);
            bt_gfsk_tx_synth(&gfsk,head,126,0x12345678u,dac);
            memset(dac+126*40,0,sizeof dac-126*40*4);
            const unsigned symbols=bt_edr_phases(bits,496,phase);
            assert(symbols==261);
            const unsigned end=BT_EDR_FROM+bt_edr_shape(pieces,phase,symbols,dac+BT_EDR_FROM);
            assert(end==394*40+20);
            for(unsigned i=BT_EDR_FROM;i<end;i++){
                const int x=part(dac[i]),y=part(dac[i]>>10);
                if(abs(x)>peak)peak=abs(x);
                if(abs(y)>peak)peak=abs(y);
                if(i>=132*40 && i<390*40)power+=((double)x*x+(double)y*y)/(258*40);
            }
            const unsigned offset=100+next()%600;          // in 80 MHz steps, so at any time between samples
            const double turn=2*M_PI*trial[c].khz/16000.,start=next();
            for(unsigned k=0;k<7200;k++){
                const long t=(long)k*5-(long)offset;       // 80 MHz, twice the transmit rate
                double x=0,y=0;
                if(t>=0 && t/2+1<16384){x=(part(dac[t/2])+part(dac[(t+1)/2]))/2.;y=(part(dac[t/2]>>10)+part(dac[(t+1)/2]>>10))/2.;}
                const double w=start+turn*k,a=(x*cos(w)-y*sin(w))*0.3,b=(x*sin(w)+y*cos(w))*0.3;
                adc[k]=(word(a+trial[c].noise*normal())<<10)|word(b+trial[c].noise*normal());
            }
            assert(bt_encode_packet(lap,42,0,&h,NULL,0,NULL,0,id)==126);
            struct br_read read;
            struct edr_read e;
            unsigned sample;
            if(!br_average(adc,7200,1800,&d) || !br_filtered_rx(&d,40,id,126,reply,sizeof reply,&sample,&read)){missed++;continue;}
            assert(edr_rx(&f,&d,&space,read.match,got,496,doubt,&e));
            unsigned bad=0;
            for(unsigned i=0;i<496;i++)if(got[i]!=bits[i]){bad++;caught+=doubt[i/8]!=0;}
            for(unsigned i=0;i<62;i++)doubted+=doubt[i]>=3;
            damaged+=bad!=0;wrong+=bad;
            if(!trial[c].noise)assert(abs(e.turn-trial[c].khz*256/1000)<=3);
        }
        printf("Two bits per symbol, %d kHz, noise %d: %u missed, %u of 200 damaged, %u wrong bits, %u doubted, %u bytes given up\n",
               trial[c].khz,trial[c].noise,missed,damaged,wrong,caught,doubted);
        assert((int)(missed+damaged)<=trial[c].limit && caught*10>=wrong*9);
    }
    power=sqrt(power/1200);
    printf("Two bits per symbol: peak %d of 511, level %.1f dB against the header\n",peak,20*log10(power/480));
    assert(peak<=511 && 20*log10(power/480)>-4);
}
