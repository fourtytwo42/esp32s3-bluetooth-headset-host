// SPDX-License-Identifier: AGPL-3.0-or-later
// Bluetooth Core Vol 2 Part H 4.4-4.6. E0 for an authenticated BR peer.
// No shortened keys, stream reuse across packets or key export.
#include "br_cipher.h"
#include "ssp.h"

struct generator {
    uint32_t a,b;
    uint64_t c,d;
    unsigned state;         // both blend registers: previous<<2|current
};
// One clock of the four registers while the key is still shifted in.
static void clock_one(struct generator *g,unsigned t,const uint64_t input[4]){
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
// A voice frame takes 958 clocks, and it has to be sent and received every 3.75 ms. No register
// feeds back a bit younger than four clocks, so take four at a time, oldest in the top bit.
static inline void clock_four(struct generator *g){
    g->a=(g->a<<4)|(((g->a>>21)^(g->a>>16)^(g->a>>8)^(g->a>>4))&15);
    g->b=(g->b<<4)|(((g->b>>27)^(g->b>>20)^(g->b>>12)^(g->b>>8))&15);
    g->c=(g->c<<4)|((unsigned)((g->c>>29)^(g->c>>24)^(g->c>>20)^g->c)&15);
    g->d=(g->d<<4)|((unsigned)((g->d>>35)^(g->d>>32)^(g->d>>24)^g->d)&15);
}
// The sum of the four output bits, for each of the next four clocks in a hex digit of its own.
static inline unsigned sums(const struct generator *g){
    static const uint16_t apart[16]={0,1,0x10,0x11,0x100,0x101,0x110,0x111,
                                     0x1000,0x1001,0x1010,0x1011,0x1100,0x1101,0x1110,0x1111};
    return apart[(g->a>>20)&15]+apart[(g->b>>20)&15]+apart[(unsigned)(g->c>>28)&15]+apart[(unsigned)(g->d>>28)&15];
}
// Next state<<1 | output bit, by state<<3 | sum.
static uint8_t blend[128];
static void blend_table(void){
    for(unsigned at=0;at<128;at++){
        const unsigned sum=at&7,now=(at>>3)&3,prev=at>>5;
        const unsigned next=(((sum+now)>>1)^now^(prev>>1)^((prev&1)*3))&3;
        blend[at]=(now<<2|next)<<1|((sum^now)&1);
    }
}
static inline unsigned step(struct generator *g,unsigned sum){
    const unsigned e=blend[g->state<<3|sum];
    g->state=e>>1;
    return e&1;
}
bool br_crypt_payload(const uint8_t k[16],const uint8_t addr[6],uint32_t clk,
                      uint8_t *bits,size_t count){
    if(!k || !addr || !bits || !count || count>512 || clk>0xfffffff)return false;
    if(!blend[127])blend_table();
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
    for(unsigned t=1;t<=60;t++){
        // At 39 both blend registers are zero but compute c[40] now.
        if(t>39)step(&g,(sums(&g)>>12)&7);
        clock_one(&g,t-1,input);
    }
    unsigned last=0;
    for(unsigned t=60;t<240;t+=4){
        const unsigned sum=sums(&g);
        for(unsigned i=0;i<4;i++){
            last=g.state;
            const unsigned bit=step(&g,(sum>>(12-4*i))&7);
            if(t+i>=112)z[(t+i-112)/8]|=bit<<((t+i-112)%8);
        }
        clock_four(&g);
    }
    // Parallel load at t=240 preserves both blend registers, as they were before the last bit.
    g.state=last;
    g.a=z[0]|z[4]<<8|z[8]<<16|(z[12]&1)<<24;
    g.b=z[1]|z[5]<<8|z[9]<<16|(uint32_t)(z[12]>>1)<<24;
    g.c=z[2]|z[6]<<8|z[10]<<16|(uint64_t)z[13]<<24|(uint64_t)(z[15]&1)<<32;
    g.d=z[3]|z[7]<<8|z[11]<<16|(uint64_t)z[14]<<24|(uint64_t)(z[15]>>1)<<32;
    for(size_t j=0;j<count;j+=4){
        const unsigned sum=sums(&g);
        for(unsigned i=0;i<4 && j+i<count;i++)bits[j+i]^=step(&g,(sum>>(12-4*i))&7);
        clock_four(&g);
    }
    ssp_clear(&g,sizeof g);
    ssp_clear(z,sizeof z);
    ssp_clear(input,sizeof input);
    return true;
}
bool br_cipher_kat(void){
    // SIG Core Part G 1.1. Compare all 125 output bits in each public example.
    static const struct {uint8_t k[16],address[6];uint32_t clk;uint8_t expected[16];} samples[]={
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
         {0x00,0x00,0x00,0x00,0x00,0x00},0x0000000,
         {0x62,0x96,0x72,0x86,0xc9,0x2c,0x3a,0xe1,0x8e,0x18,0x29,0x49,0xd8,0xed,0xb1,0x05}},
        {{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
         {0x00,0x00,0x00,0x00,0x00,0x00},0x6000000,
         {0x31,0xc3,0xd8,0x9c,0xa0,0x6b,0x54,0x32,0x6c,0xb1,0x5a,0x4b,0x52,0xc2,0x6c,0x12}},
        {{0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
         {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},0x7FFFFFE,
         {0xd1,0xff,0xbf,0x95,0xb1,0x6b,0x9f,0x9e,0x43,0x3d,0xa6,0x1a,0xca,0xe8,0x21,0x12}},
        {{0x21,0x87,0xF0,0x4A,0xBA,0x90,0x31,0xD0,0x78,0x0D,0x4C,0x53,0xE0,0x15,0x3A,0x63},
         {0x2C,0x7F,0x94,0x56,0x0F,0x1B},0x40034BE,
         {0x94,0x99,0x6f,0xe0,0xbf,0x07,0x74,0x25,0x33,0x39,0xd8,0xa1,0xc0,0xa5,0x29,0x14}}
    };
    for(unsigned i=0;i<sizeof samples/sizeof samples[0];i++){
        uint8_t data[125]={0};
        if(!br_crypt_payload(samples[i].k,samples[i].address,samples[i].clk,data,125))return false;
        for(unsigned j=0;j<125;j++)
            if(data[j]!=((samples[i].expected[j/8]>>(j%8))&1))return false;
    }
    return true;
}
