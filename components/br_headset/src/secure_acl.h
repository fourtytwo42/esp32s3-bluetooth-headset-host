// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "auth_link.h"
#include "br_cipher.h"
#include "bt_br/bt_bb.h"

enum secure_phase { ENC_IDLE,ENC_MODE,ENC_SIZE,ENC_START,ENC_ACTIVE,ENC_VERSION,ENC_VERIFIED,ENC_STOP };
struct acl_security {
    enum secure_phase phase;
    uint8_t random[16],key[16],addr[6];
};
static inline void enc_request(struct acl_security *sec,struct lmp_packet *out){
    *out=(struct lmp_packet){2,{30,1}};
    sec->phase=ENC_MODE;
}
static inline bool enc_accept(struct acl_security *sec,const struct ssp *s,
                       const struct br_proof *proof,const uint8_t *p,size_t n,struct lmp_packet *out){
    *out=(struct lmp_packet){0};
    if(s->phase!=SSP_KEY_READY || (proof->phase!=AUTH_WAIT_CHALLENGE &&
       proof->phase!=AUTH_FINISHED))return false;
    if(n==2 && p[0]==6 && p[1]==15 && sec->phase==ENC_MODE){
        *out=(struct lmp_packet){2,{32,16}};
        sec->phase=ENC_SIZE;
    }else if(n==2 && p[0]==6 && p[1]==16 && sec->phase==ENC_SIZE){
        uint8_t k[16];
        for(unsigned i=0;i<16;i++)k[i]=s->key[15-i];
        for(unsigned i=0;i<6;i++)sec->addr[i]=s->local[5-i];
        br_e3(k,sec->random,proof->aco,sec->key);
        ssp_clear(k,sizeof k);
        *out=(struct lmp_packet){17,{34}};
        memcpy(out->p+1,sec->random,16);
        sec->phase=ENC_START;
    }else if(n==2 && p[0]==6 && p[1]==17 && sec->phase>=ENC_START && sec->phase<=ENC_VERSION){
        if(sec->phase==ENC_START)sec->phase=ENC_ACTIVE;     // or lm_encrypted was first
    }else if(n==6 && p[0]==76 && sec->phase==ENC_VERSION){
        sec->phase=ENC_VERIFIED;
    }else return false;
    return true;
}
// Only locally negotiated point-to-point single-slot packets. The packet
// header is outside E0. CRC is inside. Whitening precedes 2/3 FEC.
static inline void acl_whiten(uint8_t *info,size_t n,uint32_t clk){
    struct bt_whitener w;
    uint8_t skip[18]={0};
    bt_whitener_init(&w,(clk>>1)&63);
    bt_whitener_apply(&w,skip,18);
    bt_whitener_apply(&w,info,n);
}
static inline size_t enc_dm1(const struct acl_security *sec,uint32_t lap,uint8_t uap,uint32_t clk,
                const struct bt_header *h,uint8_t llid,const uint8_t *body,size_t n,uint8_t *bits){
    if(sec->phase<ENC_ACTIVE || sec->phase>=ENC_STOP || !n || n>17 || h->type!=BT_TYPE_DM1 ||
       !llid || llid>3 || !body || !bits)return 0;
    if(bt_encode_packet(lap,uap,(clk>>1)&63,h,NULL,0,NULL,0,bits)!=126)return 0;
    uint8_t info[160]={0};
    const uint8_t head=(n<<3)|4|llid;
    for(unsigned j=0;j<8;j++)info[j]=(head>>j)&1;
    for(unsigned i=0;i<n*8;i++)info[8+i]=(body[i/8]>>(i%8))&1;
    size_t length=8+n*8;
    bt_crc16(info,length,uap,info+length);
    length+=16;
    if(!br_crypt_payload(sec->key,sec->addr,clk,info,length))return 0;
    acl_whiten(info,length,clk);
    bt_fec23_encode(info,length,bits+126);
    ssp_clear(info,sizeof info);
    return 126+bt_fec23_encoded_bits(length);
}
static inline bool enc_receive(const struct acl_security *sec,uint8_t uap,uint32_t clk,
        const struct bt_header *h,const uint8_t *raw,size_t nbits,uint8_t *llid,uint8_t *out,size_t *n){
    *n=0;
    if(sec->phase<ENC_START || sec->phase>=ENC_STOP || nbits!=240 ||
       (h->type!=BT_TYPE_DM1 && h->type!=BT_TYPE_DH1))return false;
    uint8_t info[240];
    bool fec=h->type==BT_TYPE_DM1;
    size_t count=fec?160:240;
    if(fec)bt_fec23_decode(raw,240,info,NULL);
    else memcpy(info,raw,240);
    acl_whiten(info,count,clk);
    if(!br_crypt_payload(sec->key,sec->addr,clk,info,count))return false;
    unsigned len=0;
    for(unsigned j=0;j<5;j++)len|=info[3+j]<<j;
    size_t body=8+len*8;
    bool ok=body+16<=count && bt_crc16_check(info,body,info+body,uap);
    if(ok){
        *n=len;
        *llid=info[0]|(info[1]<<1);
        memset(out,0,len);
        for(unsigned j=0;j<len*8;j++)out[j/8]|=info[8+j]<<(j%8);
    }
    ssp_clear(info,sizeof info);
    return ok;
}
