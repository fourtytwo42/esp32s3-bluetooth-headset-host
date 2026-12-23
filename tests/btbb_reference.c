// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline interoperability check using synthetic piconets only.
#include <assert.h>
#include <stdio.h>
#include <btbb.h>
#include "headset_sco.h"

// These three libbtbb symbols are exported by the 2018.12.R1 Linux
// library but not declared in the public header. Keep this test optional.
extern void precalc(btbb_piconet *);
extern void address_precalc(int,btbb_piconet *);
extern char single_hop(int,btbb_piconet *);

static void check_header(uint8_t *bits,unsigned len,uint32_t clk,uint32_t lap,
                         uint8_t uap,unsigned channel,unsigned addr,unsigned type,unsigned flags){
    btbb_packet *p=NULL;
    // libbtbb starts at the sync word, after the four preamble bits.
    int offset=btbb_find_ac((char *)bits,5,lap,0,&p);
    assert(offset==4 && p);
    btbb_packet_set_data(p,(char *)bits+offset,len-offset,channel,clk);
    btbb_packet_set_uap(p,uap);
    btbb_packet_set_flag(p,BTBB_CLK6_VALID,1);
    btbb_packet_set_flag(p,BTBB_WHITENED,1);
    assert(btbb_decode_header(p)==1);
    assert(btbb_packet_get_type(p)==type);
    assert(btbb_packet_get_lt_addr(p)==addr);
    assert(btbb_packet_get_header_flags(p)==flags);
    btbb_packet_unref(p);
}

int main(void){
    assert(btbb_init(0)==0);
    unsigned hops=0,headers=0;
    const uint32_t addresses[]={0x2123456,0x5abcdef,0x9c0ffee};
    for(unsigned k=0;k<3;k++){
        uint32_t addr=addresses[k],lap=addr&0xffffff;
        uint8_t uap=addr>>24;
        btbb_piconet *pn=btbb_piconet_new();
        assert(pn);
        btbb_init_piconet(pn,lap);
        precalc(pn);
        address_precalc(addr,pn);
        struct acl_security sec={.phase=ENC_VERIFIED};
        struct sco_stats voice[2]={{.ev=false},{.ev=true}};
        uint32_t start=k==0?0:k==1?0x7fff000:0xffff000;
        for(unsigned i=0;i<640;i++){
            uint32_t clk=(start+12*i)&0xfffffff;
            for(unsigned j=0;j<6;j++){
                uint32_t tick=(clk+2*j)&0xfffffff;
                assert(bt_hop_connection(addr,tick)==single_hop(tick,pn));
                hops++;
            }
            uint8_t bits[400];
            for(unsigned ev=0;ev<2;ev++){
                struct bt_header h={.lt_addr=1,.flow=1};
                voice[ev].sequence=i;
                voice[ev].ack=(i>>1)&1;
                unsigned len=sco_generate(&voice[ev],&sec,lap,uap,clk,&h,bits);
                assert(len==(ev?382u:366u));
                check_header(bits,len,clk,lap,uap,bt_hop_connection(addr,clk),
                             ev?VOICE_ADDR:1,7,ev?1|(i&2)|((i&1)<<2):1);
                headers++;
            }
            uint32_t reply=(clk+2)&0xfffffff;
            struct bt_header h={.lt_addr=1,.flow=1,.type=BT_TYPE_NULL};
            unsigned len=bt_encode_packet(lap,uap,(reply>>1)&63,&h,NULL,0,NULL,0,bits);
            assert(len==126);
            check_header(bits,len,reply,lap,uap,bt_hop_connection(addr,reply),1,0,1);
            headers++;
        }
        btbb_piconet_unref(pn);
    }
    printf("libbtbb matched %u headers and %u hop channels\n",headers,hops);
}
