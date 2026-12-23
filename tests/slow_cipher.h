// SPDX-License-Identifier: AGPL-3.0-or-later
// The cipher one bit at a time, close to the specification's drawing. Reference for the fast one.
#pragma once
#include <string.h>
struct generator {
    uint32_t a,b;
    uint64_t c,d;
    unsigned prev,blend;
};
static unsigned symbol(struct generator *g,bool update){
    unsigned sum=((g->a>>23)&1)+((g->b>>23)&1)+((g->c>>31)&1)+((g->d>>31)&1);
    unsigned z=(sum^g->blend)&1;
    if(update){
        unsigned t2=(g->prev>>1)^((g->prev&1)*3);
        unsigned next=((sum+g->blend)>>1)^g->blend^t2;
        g->prev=g->blend;
        g->blend=next;
    }
    return z;
}
static void clock_one(struct generator *g,unsigned t,uint64_t input[4]){
    unsigned a=0,b=0,c=0,d=0;
    if(t>=25)a=(g->a>>24)^(g->a>>19)^(g->a>>11)^(g->a>>7);
    if(t>=31)b=(g->b>>30)^(g->b>>23)^(g->b>>15)^(g->b>>11);
    if(t>=33)c=(g->c>>32)^(g->c>>27)^(g->c>>23)^(g->c>>3);
    if(t>=39)d=(g->d>>38)^(g->d>>35)^(g->d>>27)^(g->d>>3);
    if(t<55){
        a^=input[0]>>t;b^=input[1]>>t;c^=input[2]>>t;d^=input[3]>>t;
    }
    g->a=(g->a<<1)|(a&1);g->b=(g->b<<1)|(b&1);
    g->c=(g->c<<1)|(c&1);g->d=(g->d<<1)|(d&1);
}
static bool slow_crypt_payload(const uint8_t k[16],const uint8_t addr[6],uint32_t clk,
                      uint8_t *bits,size_t count){
    if(!k || !addr || !bits || !count || count>256 || clk>0xfffffff)return false;
    uint32_t cl=clk>>1;
    uint64_t input[4]={ (cl>>24)&1,1|((cl&15)<<3),(cl>>25)&1,7|(((cl>>4)&15)<<3) };
    uint8_t high[4]={cl>>8,addr[0],cl>>16,addr[1]};
    for(unsigned row=0;row<4;row++){
        unsigned pos=row%2?7:1;
        for(unsigned i=0;i<4;i++)input[row]|=(uint64_t)k[row+4*i]<<(pos+i*8);
        input[row]|=(uint64_t)high[row]<<(pos+32);
        input[row]|=(uint64_t)addr[row+2]<<(pos+40);
    }
    struct generator g={0};
    uint8_t z[16]={0};
    for(unsigned t=1;t<=239;t++){
        clock_one(&g,t-1,input);
        // At 39 both blend registers are zero but compute c[40] now.
        if(t>=39){
            unsigned bit=symbol(&g,t!=239);
            if(t>=112)z[(t-112)/8]|=bit<<((t-112)%8);
        }
    }
    // Parallel load at t=240 preserves both blend registers.
    g.a=z[0]|z[4]<<8|z[8]<<16|(z[12]&1)<<24;
    g.b=z[1]|z[5]<<8|z[9]<<16|(uint32_t)(z[12]>>1)<<24;
    g.c=z[2]|z[6]<<8|z[10]<<16|(uint64_t)z[13]<<24|(uint64_t)(z[15]&1)<<32;
    g.d=z[3]|z[7]<<8|z[11]<<16|(uint64_t)z[14]<<24|(uint64_t)(z[15]>>1)<<32;
    for(size_t j=0;j<count;j++){
        bits[j]^=symbol(&g,true);
        clock_one(&g,240,input);
    }
    return true;
}
