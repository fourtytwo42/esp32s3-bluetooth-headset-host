// SPDX-License-Identifier: AGPL-3.0-or-later
// Core Vol 2 Part H sections 6.1, 6.2 and 6.4. Only E1 and full-size E3.
// Independent of the link manager. Uses octets in LSO-first order.
#include "br_auth.h"
#include "ssp.h"
#include <string.h>

static void ar(const uint8_t key[16],const uint8_t in[16],uint8_t out[16],
               bool modified,const uint8_t exp[256],const uint8_t log[256]){
    static const uint8_t map[16]={8,11,12,15,2,1,6,5,10,9,14,13,0,7,4,3};
    uint8_t schedule[17]={0},tmp[16];
    memcpy(out,in,16);
    for(unsigned j=0;j<16;j++)schedule[16]^=(schedule[j]=key[j]);
    for(unsigned step=0;step<=16;step++){
        if(step)for(unsigned j=0;j<17;j++)
            schedule[j]=(schedule[j]<<3)|(schedule[j]>>5);
        for(unsigned j=0;j<16;j++){
            bool outer=(j%4==0 || j%4==3);
            uint8_t x=out[j];
            if(step==4 && modified)x=outer?x^in[j]:x+in[j];
            uint8_t sub=schedule[(step+j)%17];
            if(step)sub+=exp[exp[(17*(step+1)+j+1)&255]];
            if(!(step&1)){
                x=outer?x^sub:x+sub;
                if(step<16)x=outer?exp[x]:log[x];
            }else x=outer?x+sub:x^sub;
            out[j]=x;
        }
        if(step&1)for(unsigned stage=0;stage<4;stage++){
            for(unsigned j=0;j<16;j+=2){
                out[j+1]+=out[j];
                out[j]+=out[j+1];
            }
            if(stage!=3){
                memcpy(tmp,out,16);
                for(unsigned j=0;j<16;j++)out[j]=tmp[map[j]];
            }
        }
    }
    ssp_clear(tmp,sizeof tmp);
    ssp_clear(schedule,sizeof schedule);
}
static void keyed_hash(const uint8_t key[16],const uint8_t rand[16],
                       const uint8_t *suffix,unsigned len,uint8_t result[16]){
    static const uint8_t offset[]={233,229,223,193,179,167,149,131};
    uint8_t exp[256],log[256],input[16],adjusted[16];
    for(unsigned i=0,v=1;i<256;i++,v=(v*45)%257){
        exp[i]=v;log[exp[i]]=i;
    }
    ar(key,rand,input,false,exp,log);
    for(unsigned i=0;i<16;i++){
        input[i]=(input[i]^rand[i])+suffix[i%len];
        unsigned v=offset[i%8];
        adjusted[i]=((i&1)^(i>>3))?key[i]^v:key[i]+v;
    }
    ar(adjusted,input,result,true,exp,log);
    ssp_clear(input,sizeof input);
    ssp_clear(adjusted,sizeof adjusted);
}
void br_e1(const uint8_t key[16],const uint8_t rand[16],const uint8_t addr[6],uint8_t result[16]){
    keyed_hash(key,rand,addr,6,result);
}
void br_e3(const uint8_t key[16],const uint8_t rand[16],const uint8_t aco[12],uint8_t result[16]){
    keyed_hash(key,rand,aco,12,result);
}
// Public SIG test data, Core Part G 10.1 and 10.5. Never a pairing credential.
bool br_auth_kat(void){
    const uint8_t z[16]={0};
    const uint8_t sres_aco[]={0x05,0x6c,0x0f,0xe6,0x48,0xaf,0xcd,0xd4,0xbd,0x40,0xfe,0xf7,0x66,0x93,0xb1,0x13};
    const uint8_t kc[]={0xcc,0x80,0x2a,0xec,0xc7,0x31,0x22,0x85,0x91,0x2e,0x90,0xaf,0x6a,0x1e,0x11,0x54};
    uint8_t out[16];
    br_e1(z,z,z,out);
    if(memcmp(out,sres_aco,16))return false;
    br_e3(z,z,sres_aco+4,out);
    return !memcmp(out,kc,16);
}
