// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "secure_acl.h"
#include "cvsd.h"
#include "sco_trace.h"
#include "talk_mix.h"
#include "air_pattern.h"
#include "echo.h"
enum { VOICE_ADDR=2 };
// With this many uncertain bits, about a tenth of an HV3 frame is wrong. Up to there CVSD
// sounds better with the errors than with the frame replaced.
enum { VOICE_DAMAGED=32 };
// Core Vol 2 Part C 4.1.4. Basic hopping until the agreed instant.
// AHS(79) preserves the central's hop. Only the response frequency changes.
// During a call, channel_map.h then drops the channels that lose replies.
enum { AFH_DELAY=480 };
static inline struct lmp_packet sco_afh(uint32_t clk,const uint8_t *map){
    uint32_t when=((clk>>1)+AFH_DELAY)&0x7ffffff;
    struct lmp_packet out={16,{60<<1,when,when>>8,when>>16,when>>24,1}};
    memcpy(out.p+6,map,10);
    return out;
}
static inline uint32_t reply_hop_clock(uint32_t clk,bool afh){
    return afh?clk:(clk+2)&0xfffffff;
}
// A tick is half of a 625 us slot. The first POLL acknowledges the
// accepted PDU on the primary address. The two 4-slot turnarounds leave
// room for single-bank RX, processing and TX in the next exchange.
enum { SCO_TURN=8, SCO_PERIOD=12 };
static inline unsigned sco_start_delay(unsigned position){
    return position<2 ? SCO_TURN : SCO_PERIOD;
}
static inline unsigned sco_slot(uint32_t clock,unsigned init){
    return (((clock^((init&2u)<<26))&0xfffffff)>>1)%6;
}
static inline unsigned sco_align(unsigned current,unsigned desired){
    return 2*((desired+6-current)%6);
}
// HV2 uses four slots per frame. Keep the interleaved pair free for ACL.
static inline unsigned hv2_delay(uint32_t previous,unsigned anchor,bool control){
    unsigned target=(anchor+(control?2:0))%4;
    return 8+2*((target+4-((previous>>1)&3))%4);
}
static inline struct lmp_packet hv2_setup(uint32_t clk){
    return (struct lmp_packet){7,{43<<1,1,clk>>27?2:0,(clk>>1)&3,4,1,2}};
}
// One HV2, HV3 or EV3 CVSD transport on an encrypted BR connection.
struct sco_stats {
    struct cvsd tx,rx;
    unsigned sent,received,peak,sum[4],frames[4],runs;
    unsigned bins[8];
    unsigned weak,damaged;      // uncertain bits in the frame at hand, and frames dropped for it
    bool ev,ack,short_ev,hv2;
    unsigned fec_bad,fec_fixed;
    unsigned crc_errors,sequence;
    // Two-way check: frame clock since the first inbound HV3, block levels only.
    bool talk,mix,air;
    unsigned air_frames,air_clean,air_bits,air_filler;   // compared, perfect, wrong bits, no pattern at all
    struct echo *echo;          // plays the microphone back instead of the test sounds
    const int16_t *clip;
    size_t clip_length;
    unsigned first_rx,level[TALK_FRAMES/TALK_BLOCK],heard[TALK_FRAMES/TALK_BLOCK];
};
static inline struct lmp_packet sco_setup(uint32_t clk){
    // All control rounds share the same phase modulo six slots.
    unsigned flags=clk>>27?2:0;
    unsigned d=((clk&0x7ffffff)>>1)%6;
    return (struct lmp_packet){7,{43<<1,1,flags,d,6,2,2}};
}
static inline struct lmp_packet esco_setup(uint32_t clk){
    struct lmp_packet sco=sco_setup(clk);
    // Anchor on even slot zero of the six-slot period.
    return (struct lmp_packet){16,{254,12,1,VOICE_ADDR,sco.p[2],0,6,2,7,7,30,0,30,0,2,0}};
}
static inline struct lmp_packet esco_short_setup(uint32_t clk){
    return (struct lmp_packet){16,{254,12,1,VOICE_ADDR,clk>>27?2:0,0,4,0,7,7,20,0,20,0,2,0}};
}
// Is there silence to spend on a control poll?
static inline bool sco_quiet(const struct sco_stats *a){
    if(!a->received || a->air)return true;
    unsigned frame=a->sent-a->first_rx;
    if(a->echo)return echo_quiet(frame);
    return a->mix?mix_quiet(frame,a->clip,a->clip_length):talk_quiet(frame);
}
static inline size_t sco_generate(struct sco_stats *a,const struct acl_security *sec,
                     uint32_t lap,uint8_t uap,uint32_t clk,struct bt_header *h,uint8_t *bits){
    if(sec->phase!=ENC_VERIFIED || (a->ev && a->hv2))return 0;
    h->type=a->hv2?6:7;
    if(a->ev){h->lt_addr=VOICE_ADDR;h->seqn=a->sequence&1;h->arqn=a->ack;}
    if(bt_encode_packet(lap,uap,(clk>>1)&63,h,NULL,0,NULL,0,bits)!=126)return 0;
    int16_t pcm[30]={0};
    unsigned samples=a->hv2 || (a->ev && a->short_ev)?20:30;
    // Two short, quiet 1 kHz bursts at -36 dBFS. No microphone loopback.
    static const int16_t tone[8]={0,362,512,362,0,-362,-512,-362};
    if(a->talk && a->echo){
        if(a->received && samples==30)echo_generate(a->echo,a->sent-a->first_rx,pcm);
    }else if(a->talk && a->mix){
        for(unsigned i=0;a->received && i<samples;i++)
            pcm[i]=mix_sample((a->sent-a->first_rx)*samples+i,a->clip,a->clip_length);
    }
    unsigned period=a->talk && !a->mix && !a->echo && a->received?talk_tone(a->sent-a->first_rx):0;
    if(a->talk){
        // -24 dBFS triangle. Keep the headset off your ears.
        for(unsigned i=0;period && i<samples;i++){
            int x=((a->sent*samples+i)%period)*4*2048/period;
            pcm[i]=x<2048?x:x<3*2048?2*2048-x:x-4*2048;
        }
    }else if((a->sent>=344 && a->sent<408) || (a->sent>=472 && a->sent<536))
        for(unsigned i=0;i<samples;i++)pcm[i]=tone[(a->sent*samples+i)%8];
    uint8_t octets[30];
    if(a->air)air_frame(a->sent,octets);
    else cvsd_encode(&a->tx,pcm,octets,samples);
    for(unsigned i=0;i<samples*8;i++)bits[126+i]=(octets[i/8]>>(i%8))&1;
    unsigned width=samples*8+(a->ev?16:0);
    if(a->ev)bt_crc16(bits+126,samples*8,uap,bits+126+samples*8);
    if(!br_crypt_payload(sec->key,sec->addr,clk,bits+126,width))return 0;
    acl_whiten(bits+126,width,clk);
    if(a->hv2){
        uint8_t coded[240];
        bt_fec23_encode(bits+126,160,coded);
        memcpy(bits+126,coded,sizeof coded);
        width=240;
    }
    a->ack=false;
    a->sent++;
    return 126+width;
}
static inline bool sco_level(struct sco_stats *a,const struct acl_security *sec,
                             uint32_t clk,uint8_t uap,uint8_t *bits){
    if(sec->phase!=ENC_VERIFIED || (a->ev && a->hv2))return false;
    unsigned samples=a->hv2 || (a->ev && a->short_ev)?20:30;
    if(a->hv2){
        int fixed=0;
        if(bt_fec23_decode(bits,240,bits,&fixed)){
            a->fec_bad++;ssp_clear(bits,240);return true;
        }
        a->fec_fixed+=fixed;
    }
    unsigned width=samples*8+(a->ev?16:0);
    acl_whiten(bits,width,clk);
    if(!br_crypt_payload(sec->key,sec->addr,clk,bits,width))return false;
    if(a->ev && !bt_crc16_check(bits,samples*8,bits+samples*8,uap)){
        a->crc_errors++;ssp_clear(bits,width);return true;
    }
    a->ack=true;
    uint8_t octets[30]={0};
    int16_t pcm[30];
    for(unsigned i=0;i<samples*8;i++){
        octets[i/8]|=bits[i]<<(i%8);
        if(i>=3 && bits[i]==bits[i-1] && bits[i]==bits[i-2] && bits[i]==bits[i-3])a->runs++;
    }
    if(a->air){
        unsigned wrong=air_errors(octets);
        if(wrong>60)a->air_filler++;
        else{a->air_frames++;a->air_clean+=!wrong;a->air_bits+=wrong;}
    }
    if(!a->received)a->first_rx=a->sent;
    if(a->weak>=VOICE_DAMAGED){     // noise at any volume: treat the sound as lost
        a->damaged++;a->received++;
        ssp_clear(octets,sizeof octets);ssp_clear(bits,width);
        return true;
    }
    cvsd_decode(&a->rx,octets,pcm,samples);
    if(a->echo && samples==30)echo_store(a->echo,a->sent-a->first_rx,pcm);
    unsigned slot=(a->sent-a->first_rx)/TALK_BLOCK;
    unsigned block=a->sent?(a->sent-1)/160:0;
    if(a->sent && a->sent<=640)a->bins[(a->sent-1)/80]++;
    if(block>3)block=3;
    a->frames[block]++;
    for(unsigned i=0;i<samples;i++){
        unsigned magnitude=pcm[i]<0?-pcm[i]:pcm[i];
        a->sum[block]+=magnitude;
        if(a->talk && slot<TALK_FRAMES/TALK_BLOCK)a->level[slot]+=magnitude;
        if(magnitude>a->peak)a->peak=magnitude;
    }
    if(a->talk && slot<TALK_FRAMES/TALK_BLOCK)a->heard[slot]++;
    a->received++;
    ssp_clear(pcm,sizeof pcm);ssp_clear(octets,sizeof octets);ssp_clear(bits,width);
    return true;
}
