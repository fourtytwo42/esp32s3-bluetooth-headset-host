// SPDX-License-Identifier: AGPL-3.0-or-later
// Wideband speech. With MSBC_REFERENCE, also against the independent codec that comes with ESP-IDF.
#include "msbc.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef MSBC_REFERENCE
#include "sbc_encoder.h"
#include "oi_codec_sbc.h"
static SBC_ENC_PARAMS ref_enc;
static OI_CODEC_SBC_DECODER_CONTEXT ref_dec;
static uint32_t ref_room[CODEC_DATA_WORDS(1,SBC_CODEC_FAST_FILTER_BUFFERS)];
static void ref_start(void){
    memset(&ref_enc,0,sizeof ref_enc);
    ref_enc.s16SamplingFreq=SBC_sf16000;ref_enc.s16ChannelMode=SBC_MONO;ref_enc.s16NumOfSubBands=8;ref_enc.s16NumOfChannels=1;
    ref_enc.s16NumOfBlocks=15;ref_enc.s16AllocationMethod=SBC_LOUDNESS;ref_enc.s16BitPool=26;ref_enc.sbc_mode=SBC_MODE_MSBC;
    SBC_Encoder_Init(&ref_enc);
    ref_enc.s16NumOfBlocks=15;ref_enc.s16BitPool=26;ref_enc.u8NumPacketToEncode=1;
    assert(OI_SUCCESS(OI_CODEC_SBC_DecoderReset(&ref_dec,ref_room,sizeof ref_room,1,1,FALSE,TRUE)));
}
static void ref_encode(const int16_t *pcm,uint8_t *out){
    memcpy(ref_enc.as16PcmBuffer,pcm,240);
    ref_enc.ps16NextPcmBuffer=ref_enc.as16PcmBuffer;ref_enc.pu8Packet=ref_enc.pu8NextPacket=out;
    SBC_Encoder(&ref_enc);
}
static void ref_decode(const uint8_t *in,int16_t *pcm){
    const OI_BYTE *at=in;
    OI_UINT32 left=57,room=240;
    assert(OI_SUCCESS(OI_CODEC_SBC_DecodeFrame(&ref_dec,&at,&left,pcm,&room)) && room==240);
}
#endif
enum { FRAMES=400, N=FRAMES*120, DELAY=73 };
static int16_t in[N],out[N];
static double noise_db(const int16_t *a,const int16_t *b,int delay){       // signal over difference
    double s=0,e=0;
    for(int i=2400;i<N;i++){const double d=a[i-delay]-b[i];s+=(double)a[i-delay]*a[i-delay];e+=d*d;}
    return 10*log10((s+1e-9)/(e+1e-9));
}
static void make(int kind){
    double low=0;
    srand(1);
    for(int i=0;i<N;i++){
        double x=0;
        if(kind==0)x=8000*sin(i*2*M_PI*1000/16000);
        if(kind==1)x=6000*sin(i*2*M_PI*300/16000)+3000*sin(i*2*M_PI*2500/16000)+1000*sin(i*2*M_PI*6200/16000);
        if(kind==2){low+=((rand()%20001-10000)-low)*.2;x=low*(1+sin(i*2*M_PI*4/16000));}     // like speech: more lows, comes and goes
        if(kind==3)x=i/200%2?32767:-32768;
        if(kind==4)x=rand()%65536-32768;
        in[i]=(int16_t)(x>32767?32767:x<-32768?-32768:x);
    }
}
int main(void){
    // The least a good codec should leave of each sound, in dB.
    static const double want[5]={25,18,10,8,2};
    for(int kind=0;kind<5;kind++){
        struct msbc_encoder e={0};
        struct msbc_decoder d={0};
        make(kind);
#ifdef MSBC_REFERENCE
        ref_start();
        static int16_t ours_theirs[N],theirs[N],other[N];
        unsigned same=0,head=0;
#endif
        for(int f=0;f<FRAMES;f++){
            uint8_t code[57];
            msbc_encode(&e,in+120*f,code);
            assert(msbc_decode(&d,code,out+120*f));
#ifdef MSBC_REFERENCE
            uint8_t ref[64]={0};
            ref_encode(in+120*f,ref);
            same+=!memcmp(ref,code,57);head+=!memcmp(ref,code,8);
            ref_decode(code,ours_theirs+120*f);
            static struct msbc_decoder second;
            if(!f)memset(&second,0,sizeof second);
            assert(msbc_decode(&second,ref,other+120*f));
#endif
        }
        const double got=noise_db(in,out,DELAY);
        printf("Wideband sound %d: %.1f dB",kind,got);
#ifdef MSBC_REFERENCE
        ref_start();
        for(int f=0;f<FRAMES;f++){uint8_t ref[64]={0};ref_encode(in+120*f,ref);ref_decode(ref,theirs+120*f);}
        const double both=noise_db(in,theirs,DELAY),a=noise_db(in,ours_theirs,DELAY),b=noise_db(in,other,DELAY);
        printf(", reference %.1f, ours to it %.1f, it to ours %.1f, same frames %u, same headers %u of %d",both,a,b,same,head,FRAMES);
#endif
        printf("\n");fflush(stdout);
#ifdef MSBC_REFERENCE
        if(!getenv("MSBC_LOOK")){const double least=(both<60?both:60)-1;assert(got>least && a>least && b>least);}
#endif
        assert(got>want[kind]);
    }
    // Damage in a header is noticed, and leaves the state as it was.
    struct msbc_encoder e={0};
    struct msbc_decoder d={0},was;
    uint8_t code[57];
    int16_t pcm[120];
    make(2);
    msbc_encode(&e,in+4800,code);
    assert(msbc_decode(&d,code,pcm));was=d;
    for(unsigned bit=0;bit<64;bit++){
        code[bit/8]^=1<<bit%8;
        assert(!msbc_decode(&d,code,pcm) && !memcmp(&d,&was,sizeof d));
        code[bit/8]^=1<<bit%8;
    }
    // Any contents decode without harm.
    for(unsigned n=0;n<200000;n++){
        for(unsigned i=0;i<57;i++)code[i]=rand();
        code[0]=0xad;code[1]=code[2]=0;
        for(unsigned crc=0;crc<256;crc++){code[3]=crc;if(msbc_decode(&d,code,pcm))break;assert(crc<255);}
    }
    printf("Wideband speech codec tests passed\n");
}
