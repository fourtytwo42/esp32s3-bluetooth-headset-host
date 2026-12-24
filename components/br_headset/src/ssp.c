// SPDX-License-Identifier: AGPL-3.0-or-later
// Core Vol 2 Part C 4.2.7, Part H 7.7, Part G 7.2.
#include "ssp.h"
#include "tinycrypt/hmac.h"
#include <string.h>

void ssp_clear(void *ptr,size_t n){
    volatile uint8_t *b=ptr;
    while(n--)*b++=0;
}
static bool same(const uint8_t *a,const uint8_t *b,size_t n){
    volatile unsigned diff=0;
    while(n--)diff|=*a++ ^ *b++;
    return !diff;
}
static void reverse(uint8_t *d,const uint8_t *src,unsigned n){
    for(unsigned i=0;i<n;i++)d[i]=src[n-i-1];
}
static bool mac(const uint8_t *key,unsigned size,const uint8_t *data,unsigned len,uint8_t *tag){
    struct tc_hmac_state_struct ctx={0};
    uint8_t full[32];
    bool ok=tc_hmac_set_key(&ctx,key,size)==1 && tc_hmac_init(&ctx)==1 &&
        tc_hmac_update(&ctx,data,len)==1 && tc_hmac_final(full,sizeof full,&ctx)==1;
    if(ok)memcpy(tag,full,16);
    ssp_clear(full,sizeof full);
    ssp_clear(&ctx,sizeof ctx);
    return ok;
}
static bool f1(const uint8_t *u,const uint8_t *v,const uint8_t *x,uint8_t *out){
    uint8_t m[49]={0};
    memcpy(m,u,24);memcpy(m+24,v,24);
    return mac(x,16,m,sizeof m,out);
}
static bool f2(const struct ssp *s,uint8_t *out){
    uint8_t m[48];
    memcpy(m,s->nonce,16);memcpy(m+16,s->other,16);memcpy(m+32,"btlk",4);
    memcpy(m+36,s->local,6);memcpy(m+42,s->remote,6);
    return mac(s->dh,24,m,sizeof m,out);
}
static bool f3(const struct ssp *s,bool peer,const uint8_t *r,uint8_t *out){
    uint8_t m[63]={0};
    memcpy(m,peer?s->other:s->nonce,16);memcpy(m+16,peer?s->nonce:s->other,16);
    if(r)memcpy(m+32,r,16);
    if(peer)memcpy(m+48,s->io,3);
    else {m[48]=s->local_auth;m[50]=3;}
    memcpy(m+51,peer?s->remote:s->local,6);memcpy(m+57,peer?s->local:s->remote,6);
    return mac(s->dh,24,m,sizeof m,out);
}
static bool fail(struct ssp *s,struct lmp_packet *out){
    ssp_clear(s,sizeof *s);
    s->phase=SSP_FAILED;
    *out=(struct lmp_packet){0};
    return false;
}
bool ssp_begin(struct ssp *s,uint64_t local,uint64_t remote,struct lmp_packet *out){
    if(s->phase!=SSP_IDLE || !local || !remote || local==remote ||
       (local|remote)>>48)return fail(s,out);
    for(int i=5;i>=0;i--){
        s->local[i]=local;s->remote[i]=remote;local>>=8;remote>>=8;
    }
    if(s->local_auth!=0 && s->local_auth!=2)return fail(s,out);
    *out=(struct lmp_packet){5,{254,25,3,0,s->local_auth}};
    s->phase=SSP_IO;
    return true;
}
bool ssp_finish_dh(struct ssp *s,const uint8_t *secret,struct lmp_packet *out){
    uint8_t check[16],zero[24]={0};
    if(s->phase!=SSP_CALCULATE || !secret || same(secret,zero,24))return fail(s,out);
    memcpy(s->dh,secret,24);
    if(!f3(s,false,NULL,check))return fail(s,out);
    *out=(struct lmp_packet){17,{130}};
    reverse(out->p+1,check,16);
    ssp_clear(check,sizeof check);
    s->phase=SSP_CHECK_ACK;
    return true;
}
bool ssp_process(struct ssp *s,const uint8_t *p,size_t n,struct lmp_packet *out){
    uint8_t v[16],expected[16];
    *out=(struct lmp_packet){0};
    if(!p || !n || n>17 || (p[0]&1))return fail(s,out);
    bool accepted=n==2 && p[0]==6;
    switch(s->phase){
    case SSP_IO:
        // A dedicated bond request can proceed through commitment validation.
        // The radio test will detach before completing a persistent pairing.
        if(n!=5 || p[0]!=254 || p[1]!=26 || p[2]>3 || p[3])return fail(s,out);
        // To keep a key both sides must want to: dedicated (2) or general (4) bonding. The key and
        // its protection are the same. Nothing here can promise protection against a man in the middle.
        if(s->local_auth==2?p[4]!=2 && p[4]!=4:p[4]!=0 && p[4]!=2)return fail(s,out);
        reverse(s->io,p+2,3);
        *out=(struct lmp_packet){4,{122,1,1,48}};
        break;
    case SSP_HEADER:case SSP_TX1:case SSP_TX2:case SSP_TX3:{
        if(!accepted || p[1]!=(s->phase==SSP_HEADER?61:62))return fail(s,out);
        if(s->phase==SSP_TX3)break;
        unsigned start=(s->phase-SSP_HEADER)*16;
        *out=(struct lmp_packet){17,{124}};
        for(unsigned i=0;i<16;i++){
            unsigned j=i+start;
            out->p[i+1]=s->pub[(j/24)*24+23-j%24];
        }
        break;}
    case SSP_RX_HEADER:
        if(n!=4 || memcmp(p,(uint8_t[]){122,1,1,48},4))return fail(s,out);
        *out=(struct lmp_packet){2,{6,61}};
        break;
    case SSP_RX1:case SSP_RX2:case SSP_RX3:
        if(n!=17 || p[0]!=124)return fail(s,out);
        for(unsigned i=0;i<16;i++){
            unsigned j=i+16*(s->phase-SSP_RX1);
            s->peer[(j/24)*24+23-j%24]=p[1+i];
        }
        if(s->phase==SSP_RX3 && same(s->pub,s->peer,24))return fail(s,out);
        *out=(struct lmp_packet){2,{6,62}};
        break;
    case SSP_CONFIRM:
        if(n!=17 || p[0]!=126)return fail(s,out);
        reverse(s->commit,p+1,16);
        *out=(struct lmp_packet){17,{128}};
        reverse(out->p+1,s->nonce,16);
        break;
    case SSP_NUMBER_ACK:
        if(!accepted || p[1]!=64)return fail(s,out);
        break;
    case SSP_NUMBER:
        if(n!=17 || p[0]!=128)return fail(s,out);
        reverse(s->other,p+1,16);
        if(!f1(s->peer,s->pub,s->other,expected) || !same(expected,s->commit,16))
            return fail(s,out);
        *out=(struct lmp_packet){2,{6,64}};
        break;
    case SSP_CHECK_ACK:
        if(!accepted || p[1]!=65)return fail(s,out);
        break;
    case SSP_CHECK:
        if(n!=17 || p[0]!=130)return fail(s,out);
        reverse(v,p+1,16);
        if(!f3(s,true,NULL,expected) || !same(v,expected,16) || !f2(s,s->key))
            return fail(s,out);
        ssp_clear(s->dh,sizeof s->dh);
        *out=(struct lmp_packet){2,{6,65}};
        break;
    default:return fail(s,out);
    }
    s->phase++;
    return true;
}

// Public Bluetooth SIG known-answer data. Never used as device keys.
bool ssp_kat(void){
    struct ssp s={
        .pub={0x15,0x20,0x70,0x09,0x98,0x44,0x21,0xa6,0x58,0x6f,0x9f,0xc3,0xfe,0x7e,0x43,0x29,0xd2,0x80,0x9e,0xa5,0x11,0x25,0xf8,0xed},
        .peer={0x35,0x6b,0x31,0x93,0x84,0x21,0xfb,0xbf,0x2f,0xb3,0x31,0xc8,0x9f,0xd5,0x88,0xa6,0x93,0x67,0xe9,0xa8,0x33,0xf5,0x68,0x12},
        .nonce={0xd5,0xcb,0x84,0x54,0xd1,0x77,0x73,0x3e,0xff,0xff,0xb2,0xec,0x71,0x2b,0xae,0xab},
        .other={0xa6,0xe8,0xe7,0xcc,0x25,0xa7,0x5f,0x6e,0x21,0x65,0x83,0xf7,0xff,0x3d,0xc4,0xcf},
        .dh={0xfb,0x3b,0xa2,0x01,0x2c,0x7e,0x62,0x46,0x6e,0x48,0x6e,0x22,0x92,0x90,0x17,0x5b,0x4a,0xfe,0xbc,0x13,0xfd,0xcc,0xee,0x46},
        .local={0x56,0x12,0x37,0x37,0xbf,0xce},.remote={0xa7,0x13,0x70,0x2d,0xcf,0xc1}
    };
    uint8_t t[16];
    const uint8_t r[]={0x12,0xa3,0x34,0x3b,0xb4,0x53,0xbb,0x54,0x08,0xda,0x42,0xd2,0x0c,0x2d,0x0f,0xc8};
    if(!f1(s.pub,s.peer,s.nonce,t) || !same(t,(uint8_t[]){0x1b,0xdc,0x95,0x5a,0x9d,0x54,0x2f,0xfc,0x9f,0x9e,0x67,0x0c,0xdf,0x66,0x50,0x10},16))return false;
    if(!f2(&s,t) || !same(t,(uint8_t[]){0xc2,0x34,0xc1,0x19,0x8f,0x3b,0x52,0x01,0x86,0xab,0x92,0xa2,0xf8,0x74,0x93,0x4e},16))return false;
    struct ssp swapped=s;
    memcpy(swapped.nonce,s.other,16);memcpy(swapped.other,s.nonce,16);
    memcpy(swapped.local,s.remote,6);memcpy(swapped.remote,s.local,6);
    return f3(&swapped,true,r,t) && same(t,(uint8_t[]){0x5e,0x6a,0x34,0x6b,0x8a,0xdd,0x7e,0xe8,0x0e,0x7e,0xc0,0xc2,0x46,0x1b,0x15,0x09},16);
}
