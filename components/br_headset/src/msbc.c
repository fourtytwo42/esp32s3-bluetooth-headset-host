// SPDX-License-Identifier: AGPL-3.0-or-later
#include "msbc.h"
#include <string.h>
// The prototype filter of the A2DP specification, times 2^17. Synthesis uses 8 times it, which is 2^14 here.
static const int16_t window[80]={
    0,21,45,73,108,149,194,234,264,276,261,212,118,-23,-216,-458,
    742,1052,1371,1671,1921,2085,2126,2008,1696,1161,383,-644,-1919,-3422,-5122,-6971,
    8913,10877,12789,14575,16157,17467,18449,19057,19262,19057,18449,17467,16157,14575,12789,10877,
    -8913,-6971,-5122,-3422,-1919,-644,383,1161,1696,2008,2126,2085,1921,1671,1371,1052,
    -742,-458,-216,-23,118,212,261,276,264,234,194,149,108,73,45,21
};
// cos((band+1/2)*m*pi/8) times 2^14. For bands 4 to 7 it is the mirror image, negative for odd m.
static const int16_t wave[8][4]={
    {16384,16384,16384,16384},
    {16069,13623,9102,3196},
    {15137,6270,-6270,-15137},
    {13623,-3196,-16069,-9102},
    {11585,-11585,-11585,11585},
    {9102,-16069,3196,13623},
    {6270,-15137,15137,-6270},
    {3196,-9102,13623,-16069}
};
enum { FRACTION=8 };        // bits below one PCM step in a subband sample
static uint8_t check(const uint8_t *frame){
    uint8_t crc=0x0f;
    for(unsigned i=1;i<8;i++){
        if(i==3)continue;
        crc^=frame[i];
        for(unsigned b=0;b<8;b++)crc=(uint8_t)(crc<<1^(crc&128?0x1d:0));
    }
    return crc;
}
// How many bits a sample of each band gets, from the scale factors alone.
static void allocate(const uint8_t scale[MSBC_BANDS],uint8_t bits[MSBC_BANDS]){
    static const int8_t offset[MSBC_BANDS]={-2,0,0,0,0,0,0,1};
    int need[MSBC_BANDS],slice=0,count=0,more=0;
    for(unsigned b=0;b<MSBC_BANDS;b++){
        const int loud=scale[b]-offset[b];
        need[b]=!scale[b]?-5:loud>0?loud/2:loud;
        if(need[b]>slice)slice=need[b];
    }
    slice++;
    do{
        slice--;count+=more;more=0;
        for(unsigned b=0;b<MSBC_BANDS;b++)
            if(need[b]>slice+1 && need[b]<slice+16)more++;
            else if(need[b]==slice+1)more+=2;
    }while(count+more<MSBC_POOL);
    if(count+more==MSBC_POOL){count+=more;slice--;}
    for(unsigned b=0;b<MSBC_BANDS;b++){
        const int n=need[b]-slice;
        bits[b]=n<2?0:n>16?16:n;
    }
    for(unsigned b=0;b<MSBC_BANDS && count<MSBC_POOL;b++)
        if(bits[b]>=2 && bits[b]<16){bits[b]++;count++;}
        else if(need[b]==slice+1 && count+1<MSBC_POOL){bits[b]=2;count+=2;}
    for(unsigned b=0;b<MSBC_BANDS && count<MSBC_POOL;b++)
        if(bits[b]<16){bits[b]++;count++;}
}
// Eight samples into one of each band. x: the newest 80 samples, newest last.
static void analyse(const int16_t *x,int32_t band[MSBC_BANDS]){
    int32_t y[16],t[8];
    for(unsigned i=0;i<16;i++){
        int32_t sum=0;
        for(unsigned k=i;k<80;k+=16)sum+=x[79-k]*window[k];     // the window adds up to less than 2^16
        y[i]=sum>>(17-FRACTION-4);
    }
    t[0]=y[4];t[1]=y[3]+y[5];t[2]=y[2]+y[6];t[3]=y[1]+y[7];t[4]=y[0]+y[8];t[5]=y[9]-y[15];t[6]=y[10]-y[14];t[7]=y[11]-y[13];
    for(unsigned b=0;b<4;b++){
        int64_t even=0,odd=0;
        for(unsigned m=0;m<8;m+=2){even+=(int64_t)t[m]*wave[m][b];odd+=(int64_t)t[m+1]*wave[m+1][b];}
        band[b]=(int32_t)((even+odd)>>18);band[7-b]=(int32_t)((even-odd)>>18);
    }
}
static void synthesise(struct msbc_decoder *s,const int32_t band[MSBC_BANDS],int16_t pcm[8]){
    int32_t t[8];
    for(unsigned m=0;m<8;m++){
        int64_t sum=0;
        for(unsigned b=0;b<4;b++)sum+=(int64_t)(m&1?band[b]-band[7-b]:band[b]+band[7-b])*wave[m][b];
        t[m]=(int32_t)(sum>>14);
    }
    s->at=(s->at+9)%10;
    int32_t *v=s->v[s->at];
    for(unsigned i=0;i<16;i++){
        const unsigned m=i+4;
        v[i]=m<8?t[m]:m==8?0:m<=16?-t[16-m]:-t[m-16];
    }
    for(unsigned j=0;j<8;j++){
        int64_t sum=0;
        for(unsigned i=0;i<5;i++){
            sum+=(int64_t)s->v[(s->at+2*i)%10][j]*window[16*i+j];
            sum+=(int64_t)s->v[(s->at+2*i+1)%10][8+j]*window[16*i+8+j];
        }
        const int32_t x=(int32_t)((-sum+(1<<(13+FRACTION)))>>(14+FRACTION));
        pcm[j]=(int16_t)(x>32767?32767:x<-32768?-32768:x);
    }
}
void msbc_encode(struct msbc_encoder *s,const int16_t pcm[MSBC_SAMPLES],uint8_t out[MSBC_BYTES]){
    int32_t band[MSBC_BLOCKS][MSBC_BANDS],peak[MSBC_BANDS]={0};
    int16_t x[72+MSBC_SAMPLES];
    memcpy(x,s->past,sizeof s->past);
    memcpy(x+72,pcm,MSBC_SAMPLES*sizeof *pcm);
    memcpy(s->past,x+MSBC_SAMPLES,sizeof s->past);
    for(unsigned n=0;n<MSBC_BLOCKS;n++){
        analyse(x+8*n,band[n]);
        for(unsigned b=0;b<MSBC_BANDS;b++){
            const int32_t v=band[n][b],size=v<0?-v:v;
            if(size>peak[b])peak[b]=size;
        }
    }
    uint8_t scale[MSBC_BANDS],bits[MSBC_BANDS];
    memset(out,0,MSBC_BYTES);
    out[0]=0xad;
    for(unsigned b=0;b<MSBC_BANDS;b++){
        for(scale[b]=0;scale[b]<15 && peak[b]>=(int32_t)2<<(scale[b]+FRACTION);scale[b]++){}
        out[4+b/2]|=(uint8_t)(b&1?scale[b]:scale[b]<<4);
    }
    out[3]=check(out);
    allocate(scale,bits);
    uint8_t *to=out+8;
    uint32_t held=0;
    unsigned width=0;
    for(unsigned n=0;n<MSBC_BLOCKS;n++)for(unsigned b=0;b<MSBC_BANDS;b++){
        if(!bits[b])continue;
        const int levels=(1<<bits[b])-1;
        const int64_t v=(int64_t)band[n][b]+((int64_t)2<<(scale[b]+FRACTION));
        int q=(int)(v*levels>>(scale[b]+FRACTION+2));
        q=q<0?0:q>=levels?levels-1:q;
        held=held<<bits[b]|(unsigned)q;
        for(width+=bits[b];width>=8;)*to++=(uint8_t)(held>>(width-=8));
    }
    if(width)*to=(uint8_t)(held<<(8-width));
    for(volatile int16_t *p=x;p<x+72+MSBC_SAMPLES;p++)*p=0;
}
bool msbc_decode(struct msbc_decoder *s,const uint8_t in[MSBC_BYTES],int16_t pcm[MSBC_SAMPLES]){
    if(in[0]!=0xad || in[1] || in[2] || in[3]!=check(in))return false;
    uint8_t scale[MSBC_BANDS],bits[MSBC_BANDS];
    uint32_t part[MSBC_BANDS];
    for(unsigned b=0;b<MSBC_BANDS;b++)scale[b]=b&1?in[4+b/2]&15:in[4+b/2]>>4;
    allocate(scale,bits);
    for(unsigned b=0;b<MSBC_BANDS;b++)part[b]=bits[b]?0xffffffffu/((1u<<bits[b])-1):0;    // one level, times 2^32
    const uint8_t *from=in+8;
    uint32_t held=0;
    unsigned width=0;
    for(unsigned n=0;n<MSBC_BLOCKS;n++){
        int32_t band[MSBC_BANDS];
        for(unsigned b=0;b<MSBC_BANDS;b++){
            if(!bits[b]){band[b]=0;continue;}
            for(;width<bits[b];width+=8)held=held<<8|*from++;
            const uint32_t q=held>>(width-=bits[b])&((1u<<bits[b])-1);
            band[b]=(int32_t)(((uint64_t)(2*q+1)*part[b])>>(31-scale[b]-FRACTION))-((int32_t)2<<(scale[b]+FRACTION));
        }
        synthesise(s,band,pcm+8*n);
    }
    return true;
}
