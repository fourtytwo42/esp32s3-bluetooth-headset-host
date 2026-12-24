// SPDX-License-Identifier: AGPL-3.0-or-later
// Wideband frames that start anywhere in a packet, with packets lost and damaged on the way.
#include "msbc_link.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
enum { FRAMES=300 };
static int16_t in[FRAMES*120],out[FRAMES*120];
static uint8_t wire[(FRAMES+2)*60];
static double quality(int delay,int from,int to){
    double s=0,e=0;
    for(int i=from;i<to;i++){const double d=in[i-delay]-out[i];s+=(double)in[i-delay]*in[i-delay];e+=d*d;}
    return 10*log10(s/(e+1));
}
static void send(int shift){
    struct msbc_encoder e={0};
    memset(wire,0,sizeof wire);
    for(int f=0;f<FRAMES;f++)msbc_pack(&e,f,in+120*f,wire+shift+60*f);
}
int main(void){
    for(int i=0;i<FRAMES*120;i++)       // a voice's pitch and its overtones, some of them above 4 kHz
        in[i]=(int16_t)(4000*sin(i*2*M_PI*160/16000)+2000*sin(i*2*M_PI*480/16000)+900*sin(i*2*M_PI*2400/16000)+500*sin(i*2*M_PI*5600/16000));
    const int16_t none[120]={0};
    double worst=99;
    for(int shift=0;shift<60;shift++){
        struct msbc_input r={0};
        send(shift);
        for(int f=0;f<FRAMES;f++)msbc_receive(&r,wire+60*f,true,true,out+120*f);
        // A frame that ends in the next packet comes one packet later.
        const double q=quality(73+(shift?120:0),3000,FRAMES*120);
        if(q<worst)worst=q;
        assert(r.at==(shift?shift:60));
        assert(!r.moved && r.holes<=1);
    }
    if(worst<=25)printf("worst %.1f\n",worst);
    assert(worst>25);
    // One packet in ten is lost: gaps are filled with something like the sound itself, and it recovers at once.
    struct msbc_input r={0};
    send(17);
    unsigned lost=0;
    for(int f=0;f<FRAMES;f++){
        const bool good=f<50 || f%10;
        uint8_t bytes[60];
        memcpy(bytes,wire+60*f,60);
        if(!good){lost++;for(int i=0;i<60;i++)bytes[i]=(uint8_t)rand();}
        msbc_receive(&r,bytes,good,good,out+120*f);
    }
    const double holed=quality(193,9000,FRAMES*120);
    printf("holes %u of %u lost, moved %u, %.1f dB\n",r.holes,lost,r.moved,holed);fflush(stdout);
    assert(r.holes==2*lost+1 && !r.moved && holed>8);
    // Half a packet lost costs no more than the frames it touches.
    memset(&r,0,sizeof r);send(0);
    for(int f=0;f<FRAMES;f++)msbc_receive(&r,wire+60*f,true,f<50 || f%10,out+120*f);
    assert(r.holes==lost);
    // The headset starts its frames elsewhere halfway: found again within two packets.
    memset(&r,0,sizeof r);send(5);
    for(int f=0;f<100;f++)msbc_receive(&r,wire+60*f,true,true,out);
    send(41);
    for(int f=100;f<200;f++)msbc_receive(&r,wire+60*f,true,true,out);
    assert(r.moved==1 && r.at==41 && r.holes<=3);
    // It stops: silence within 40 ms, and no sound out of noise.
    int peak=0;
    for(int f=0;f<40;f++){
        uint8_t noise[60];
        for(int i=0;i<60;i++)noise[i]=(uint8_t)rand();
        msbc_receive(&r,noise,f%2,true,out);
        if(f>=5)assert(!memcmp(out,none,sizeof none));
        for(int i=0;i<120;i++)if(abs(out[i])>peak)peak=abs(out[i]);
    }
    assert(peak<9000);
    printf("Wideband link: 60 places, losses, moves and silence passed. Worst place %.1f dB, with one packet in ten lost %.1f dB\n",worst,holed);
}
