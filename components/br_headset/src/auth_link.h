// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "br_auth.h"
#include "ssp.h"
#include <string.h>

// Core Vol 2 part C sections 4.2.1 and 4.2.7.4. Use only after SSP or
// loading an authenticated record for this exact local/remote address.
enum auth_phase { AUTH_IDLE,AUTH_WAIT_SRES,AUTH_WAIT_CHALLENGE,AUTH_REPLY,AUTH_FINISHED,AUTH_FAILED };
struct br_proof {
    enum auth_phase phase;
    uint8_t challenge[16],expected[4],aco[12],enc_random[16];
};
static inline void auth_compute(const struct ssp *s,bool local,const uint8_t rand[16],uint8_t r[16]){
    uint8_t k[16],addr[6];
    for(int i=0;i<16;i++)k[i]=s->key[15-i];
    for(int i=0;i<6;i++)addr[i]=(local?s->local:s->remote)[5-i];
    br_e1(k,rand,addr,r);
    ssp_clear(k,sizeof k);
}
static inline bool auth_begin(struct br_proof *a,const struct ssp *s,struct lmp_packet *out){
    if(a->phase!=AUTH_IDLE || s->phase!=SSP_KEY_READY ||
       !memcmp(a->challenge,(uint8_t[16]){0},16))return false;
    uint8_t r[16];
    auth_compute(s,false,a->challenge,r);
    memcpy(a->expected,r,4);
    memcpy(a->aco,r+4,12);
    ssp_clear(r,sizeof r);
    *out=(struct lmp_packet){17,{22}};
    memcpy(out->p+1,a->challenge,16);
    a->phase=AUTH_WAIT_SRES;
    return true;
}
static inline bool auth_rx(struct br_proof *a,const struct ssp *s,const uint8_t *p,size_t n,
                           struct lmp_packet *out){
    *out=(struct lmp_packet){0};
    if(s->phase==SSP_KEY_READY && a->phase==AUTH_WAIT_SRES && n==5 && p[0]==24){
        volatile unsigned diff=0;
        for(int i=0;i<4;i++)diff|=p[i+1]^a->expected[i];
        if(!diff){
            a->phase=AUTH_WAIT_CHALLENGE;
            return true;
        }
    // The peer may check us again at any time, also after it has already done so.
    }else if(s->phase==SSP_KEY_READY && (a->phase==AUTH_WAIT_CHALLENGE || a->phase==AUTH_FINISHED) &&
             n==17 && (p[0]>>1)==11 && memcmp(p+1,a->challenge,16)){
        uint8_t r[16];
        auth_compute(s,true,p+1,r);
        *out=(struct lmp_packet){5,{24|(p[0]&1)}};
        memcpy(out->p+1,r,4);
        memcpy(a->aco,r+4,12);
        ssp_clear(r,sizeof r);
        a->phase=AUTH_REPLY;
        return true;
    }
    ssp_clear(a,sizeof *a);
    a->phase=AUTH_FAILED;
    return false;
}
