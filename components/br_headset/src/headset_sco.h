// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "secure_acl.h"
#include "cvsd.h"
#include "sco_trace.h"
#include "talk_mix.h"
#include "air_pattern.h"
#include "echo.h"
#include "voice_repair.h"
#include "second_copy.h"
#include "live_audio.h"
#include "msbc_link.h"
enum { VOICE_ADDR=2 };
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
// 2-EV3: two frames of sound in one packet at 2 Mbit/s, every 12 slots.
enum { WIDE_SLOTS=12, WIDE_BYTES=60, WIDE_BITS=WIDE_BYTES*8+16, WIDE_TYPE=6 };
// The second exchange starts 2.5 ms after the first, in the last slots of a window of 4. A bench peer agreed to
// 6 slots, and then never listened to the last two.
enum { WIDE_AGAIN=8 };
// Frames between two chances for the headset to say something. A headset that hangs up says so for a quarter of a
// second, and is gone. With double packets such a chance costs no sound.
enum { WIDE_POLL=32 };
static inline unsigned wide_slot(uint32_t clock,unsigned init){
    return (((clock^((init&2u)<<26))&0xfffffff)>>1)%WIDE_SLOTS;
}
static inline void wide_setup(struct lmp_packet *esco,uint32_t clk){
    esco->p[5]=wide_slot(clk,esco->p[4]);esco->p[6]=WIDE_SLOTS;
    esco->p[8]=esco->p[9]=0x26;
    esco->p[10]=esco->p[12]=WIDE_BYTES;
}
// Half a period after each voice packet the slots are free. Control goes there and costs no sound. Given the slot
// that comes next, counted from a voice packet's: how many more to wait. A due voice packet goes before control.
static inline unsigned wide_wait(unsigned slot,bool *control,bool only_control){
    if(only_control)*control=true;
    else if(!slot || slot>WIDE_SLOTS/2)*control=false;
    return ((*control?WIDE_SLOTS/2:0)+WIDE_SLOTS-slot)%WIDE_SLOTS;
}
static inline struct lmp_packet hv2_setup(uint32_t clk){
    return (struct lmp_packet){7,{43<<1,1,clk>>27?2:0,(clk>>1)&3,4,1,2}};
}
// One HV2, HV3 or EV3 CVSD transport on an encrypted BR connection.
struct sco_sound { unsigned at; uint32_t bad; uint8_t octets[30]; };     // one incoming frame
struct sco_stats {
    bool wideband;              // both ways. Set by sco_codec() before the link opens, for double packets only.
    union {
        struct { struct cvsd tx,rx; struct repair repair; };
        struct { struct msbc_encoder pack; struct msbc_input unpack; uint8_t first[MSBC_PIECE]; bool first_good; };
    };
    unsigned sent,received,peak,sum[4],frames[4],runs;
    unsigned bins[8];
    // Samples to replace in the frame at hand. Kept frames by what was read: everything, no
    // header, no access code. For the bench pattern, also the wrong bits in what was kept.
    uint32_t bad;
    unsigned kept_frames[3],kept_samples[3],kept_wrong[3],lost_frames;
    unsigned trust[3][8][2];    // kept samples and wrong bits, by how and by samples replaced/4
    // Decoding and repair are too slow for the slot. If set, hands the frame to another core.
    void (*post)(const struct sco_sound *);
    unsigned next;              // first frame since first_rx not yet repaired
    bool ev,ack,short_ev,hv2;
    unsigned fec_bad,fec_fixed;
    unsigned crc_errors,sequence;
    bool late;                  // this frame goes out in the retransmission window only, so nothing of its pair was heard yet
    uint8_t ahead[256];         // see sco_prepare
    unsigned ahead_width,ahead_sent;
    uint32_t ahead_clk;
    uint8_t wide_last[WIDE_BYTES];      // the outgoing double packet, for the same reason
    uint8_t last[30];           // the outgoing EV3 frame, in case the peer missed it
    // Two-way check: frame clock since the first inbound HV3, block levels only.
    bool talk,mix,air;
    bool second;                // damage some first copies on purpose, see second_copy.h
    bool edges;                 // the same two groups, the first without fades
    enum second_mode copy;      // how the latest frame went out
    unsigned air_frames,air_clean,air_bits,air_filler;   // compared, perfect, wrong bits, no pattern at all
    struct live_audio *live;    // a real call: its sound comes from and goes to the application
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
// A tone that starts or stops at once is a click by itself. Fade over its first and last frames.
enum { FADE_FRAMES=4 };
static inline unsigned sco_tone(const struct sco_stats *a,unsigned frame){
    return a->second || a->edges?second_tone(frame):talk_tone(frame);
}
static inline int fade_sample(const struct sco_stats *a,unsigned frame,int x,unsigned i,unsigned samples){
    if(a->edges && frame<SECOND_START+SECOND_GROUP)return x;        // the first group of `edges` keeps its clicks
    unsigned before=0,after=0;
    while(before<FADE_FRAMES && frame>before && sco_tone(a,frame-before-1))before++;
    while(after<FADE_FRAMES && sco_tone(a,frame+after+1))after++;
    const unsigned full=FADE_FRAMES*samples,in=before*samples+i,out=after*samples+samples-1-i;
    const int64_t g=in<out?in:out;
    return g>=full?x:(int)(x*g*g*(3*(int)full-2*g)/((int64_t)full*full*full));
}
static inline bool sco_quiet(const struct sco_stats *a){
    if(!a->received || a->air)return true;
    if(a->live)return live_quiet(&a->live->play,240);
    unsigned frame=a->sent-a->first_rx;
    if(a->second || a->edges)return second_quiet(frame);
    if(a->echo)return echo_quiet(echo_time(a->echo,frame));
    return a->mix?mix_quiet(frame,a->clip,a->clip_length):talk_quiet(frame);
}
// The sound of one frame, encoded.
static inline void sco_octets(struct sco_stats *a,unsigned samples,uint8_t octets[30]){
    int16_t pcm[30]={0};
    // Two short, quiet 1 kHz bursts at -36 dBFS. No microphone loopback.
    static const int16_t tone[8]={0,362,512,362,0,-362,-512,-362};
    if(a->live){
        if(a->received)live_play(a->live,pcm,samples);
    }else if(a->talk && a->echo){
        if(a->received && samples==30)echo_generate(a->echo,a->sent-a->first_rx,pcm);
    }else if(a->talk && a->mix){
        for(unsigned i=0;a->received && i<samples;i++)
            pcm[i]=mix_sample((a->sent-a->first_rx)*samples+i,a->clip,a->clip_length);
    }
    unsigned period=a->talk && !a->live && !a->mix && !a->echo && a->received?sco_tone(a,a->sent-a->first_rx):0;
    if(a->talk){
        // -24 dBFS triangle. Keep the headset off your ears.
        for(unsigned i=0;period && i<samples;i++){
            int x=((a->sent*samples+i)%period)*4*2048/period;
            x=x<2048?x:x<3*2048?2*2048-x:x-4*2048;
            pcm[i]=fade_sample(a,a->sent-a->first_rx,x,i,samples);
        }
    }else if((a->sent>=344 && a->sent<408) || (a->sent>=472 && a->sent<536))
        for(unsigned i=0;i<samples;i++)pcm[i]=tone[(a->sent*samples+i)%8];
    if(a->air)air_frame(a->sent%AIR_PERIOD,octets);
    else cvsd_encode(&a->tx,pcm,octets,samples);
}
static inline void sco_codec(struct sco_stats *a,bool wideband){
    a->wideband=wideband;
    if(wideband){
        memset(&a->pack,0,sizeof a->pack);memset(&a->unpack,0,sizeof a->unpack);
        a->first_good=false;
    }else{memset(&a->tx,0,sizeof a->tx);memset(&a->rx,0,sizeof a->rx);memset(&a->repair,0,sizeof a->repair);}
    if(a->live)live_rate(a->live,wideband?16000:8000);
}
// Two of them in one packet, or one wideband frame. The caller has the header sent at 1 Mbit/s and this at 2.
static inline bool wide_generate(struct sco_stats *a,const struct acl_security *sec,uint32_t lap,uint8_t uap,uint32_t clk,
                                 struct bt_header *h,uint8_t *bits,uint8_t *out){
    if(sec->phase!=ENC_VERIFIED)return false;
    h->type=WIDE_TYPE;h->lt_addr=VOICE_ADDR;h->seqn=a->sequence&1;h->arqn=a->ack;
    if(bt_encode_packet(lap,uap,(clk>>1)&63,h,NULL,0,NULL,0,bits)!=126)return false;
    if(a->wideband){
        int16_t pcm[MSBC_SAMPLES]={0};
        if(a->live && a->received)live_play(a->live,pcm,MSBC_SAMPLES);
        msbc_pack(&a->pack,a->sent/2,pcm,a->wide_last);
        ssp_clear(pcm,sizeof pcm);
    }else for(unsigned half=0;half<2;half++){
        sco_octets(a,30,a->wide_last+30*half);
        a->sent++;
    }
    a->sent+=a->wideband?2:0;
    for(unsigned i=0;i<WIDE_BYTES*8;i++)out[i]=(a->wide_last[i/8]>>(i%8))&1;
    a->ack=false;a->copy=SECOND_GOOD;
    bt_crc16(out,WIDE_BYTES*8,uap,out+WIDE_BYTES*8);
    if(!br_crypt_payload(sec->key,sec->addr,clk,out,WIDE_BITS))return false;
    acl_whiten(out,WIDE_BITS,clk);
    return true;
}
// Once more, for the clock of another slot. The payload can be prepared before it is known whether it is needed.
static inline bool wide_repeat(const struct sco_stats *a,const struct acl_security *sec,uint8_t uap,uint32_t clk,uint8_t *out){
    for(unsigned i=0;i<WIDE_BYTES*8;i++)out[i]=(a->wide_last[i/8]>>(i%8))&1;
    bt_crc16(out,WIDE_BYTES*8,uap,out+WIDE_BYTES*8);
    if(sec->phase!=ENC_VERIFIED || !br_crypt_payload(sec->key,sec->addr,clk,out,WIDE_BITS))return false;
    acl_whiten(out,WIDE_BITS,clk);
    return true;
}
static inline bool wide_repeat_head(const struct sco_stats *a,uint32_t lap,uint8_t uap,uint32_t clk,bool ack,struct bt_header *h,uint8_t *bits){
    *h=(struct bt_header){.type=WIDE_TYPE,.lt_addr=VOICE_ADDR,.flow=1,.arqn=ack,.seqn=a->sequence&1};
    return bt_encode_packet(lap,uap,(clk>>1)&63,h,NULL,0,NULL,0,bits)==126;
}
// The same, encrypted and whitened for the clock of its slot. Returns the bits written.
static inline unsigned sco_payload(struct sco_stats *a,const struct acl_security *sec,uint8_t uap,uint32_t clk,uint8_t *out){
    const unsigned samples=a->hv2 || (a->ev && a->short_ev)?20:30;
    uint8_t octets[30];
    sco_octets(a,samples,octets);
    if(a->ev)memcpy(a->last,octets,30);
    a->copy=a->second && a->ev && a->received?second_mode(a->sent-a->first_rx,a->air):SECOND_GOOD;
    if(a->copy!=SECOND_GOOD)memset(octets,0x55,sizeof octets);
    for(unsigned i=0;i<samples*8;i++)out[i]=(octets[i/8]>>(i%8))&1;
    unsigned width=samples*8+(a->ev?16:0);
    if(a->ev)bt_crc16(out,samples*8,uap,out+samples*8);
    if(a->copy!=SECOND_GOOD)for(unsigned i=0;i<16;i++)out[samples*8+i]^=1;
    if(!br_crypt_payload(sec->key,sec->addr,clk,out,width))return 0;
    acl_whiten(out,width,clk);
    if(a->hv2){
        uint8_t coded[240];
        bt_fec23_encode(out,160,coded);
        memcpy(out,coded,sizeof coded);
        width=240;
    }
    return width;
}
// Do that work ahead, for the next voice frame, while there is time. Another frame in its place drops it.
static inline void sco_prepare(struct sco_stats *a,const struct acl_security *sec,uint8_t uap,uint32_t clk){
    if(sec->phase!=ENC_VERIFIED || !a->ev || a->short_ev)return;
    a->ahead_clk=clk;a->ahead_sent=a->sent;
    a->ahead_width=sco_payload(a,sec,uap,clk,a->ahead);
}
static inline size_t sco_generate(struct sco_stats *a,const struct acl_security *sec,
                     uint32_t lap,uint8_t uap,uint32_t clk,struct bt_header *h,uint8_t *bits){
    if(sec->phase!=ENC_VERIFIED || (a->ev && a->hv2))return 0;
    h->type=a->hv2?6:7;
    if(a->ev){h->lt_addr=VOICE_ADDR;h->seqn=a->sequence&1;h->arqn=a->ack && !a->late;}
    if(bt_encode_packet(lap,uap,(clk>>1)&63,h,NULL,0,NULL,0,bits)!=126)return 0;
    unsigned width=a->ahead_sent==a->sent && a->ahead_clk==clk?a->ahead_width:0;
    if(width)memcpy(bits+126,a->ahead,width);
    else width=sco_payload(a,sec,uap,clk,bits+126);
    a->ahead_width=0;
    if(!width)return 0;
    a->ack=false;
    a->sent++;
    return 126+width;
}
// One damaged header in 256 passes its check. On an eSCO link its type often gives it away: the voice slots
// carry voice or NULL, the others never voice. Such a header is damaged, and no reason to end the call.
static inline bool sco_type_fits(bool extended,bool voice_slot,unsigned voice_type,unsigned type){
    return !extended || (voice_slot?type==voice_type || type==BT_TYPE_NULL:type!=voice_type);
}
// The last EV3 frame once more, in the retransmission window. The same sequence bit and sound,
// but whitened and encrypted for the clock of its new slot.
enum { ESCO_WINDOW=4, ESCO_AGAIN=8 };       // slots after the reserved pair, ticks after the first try
enum { ESCO_WINDOW_FAST=2, ESCO_AGAIN_FAST=4 };     // a repeat that follows the reply at once, sent without reading it
static inline unsigned esco_again(unsigned window){
    return window>=ESCO_WINDOW?ESCO_AGAIN:window>=ESCO_WINDOW_FAST?ESCO_AGAIN_FAST:0;
}
// The payload can be prepared before the peer answers. This sets the acknowledgement afterwards.
static inline size_t esco_repeat_ack(const struct sco_stats *a,uint32_t lap,uint8_t uap,uint32_t clk,bool ack,uint8_t *bits){
    struct bt_header h={.type=7,.lt_addr=VOICE_ADDR,.flow=1,.arqn=ack,.seqn=a->sequence&1};
    return bt_encode_packet(lap,uap,(clk>>1)&63,&h,NULL,0,NULL,0,bits)==126?382:0;
}
static inline size_t esco_repeat(const struct sco_stats *a,const struct acl_security *sec,uint32_t lap,uint8_t uap,
                                 uint32_t clk,bool ack,uint8_t *bits){
    if(sec->phase!=ENC_VERIFIED || !a->ev || a->short_ev)return 0;
    if(!esco_repeat_ack(a,lap,uap,clk,ack,bits))return 0;
    for(unsigned i=0;i<240;i++)bits[126+i]=(a->last[i/8]>>(i%8))&1;
    bt_crc16(bits+126,240,uap,bits+366);
    if(!br_crypt_payload(sec->key,sec->addr,clk,bits+126,256))return 0;
    acl_whiten(bits+126,256,clk);
    return 382;
}
// Slots from a voice frame to a control poll. A peer with a short window may ignore other
// addresses inside it, so poll in the slot pair that follows.
static inline unsigned esco_poll_slot(unsigned window){ return window>=ESCO_WINDOW?2:4; }
// With its audio open a headset may stop answering there. Try each place a few times and keep the
// best. Slot 0 takes the place of one voice frame. The others cost two.
enum { ESCO_PLACES=3, ESCO_TRIES=4 };
struct esco_polls { uint16_t tries[ESCO_PLACES],answers[ESCO_PLACES]; };
static inline unsigned esco_poll_place(const struct esco_polls *p){
    unsigned best=0;
    for(unsigned i=0;i<ESCO_PLACES;i++)if(p->tries[i]<ESCO_TRIES){
        // Already good enough: do not spend voice on the rest.
        if(i && 4*p->answers[best]>=3*p->tries[best])return best;
        return i;
    }else if(p->answers[i]*p->tries[best]>p->answers[best]*p->tries[i])best=i;
    return best;
}
static inline void esco_polled(struct esco_polls *p,unsigned place,bool answered){
    if(place>=ESCO_PLACES)return;
    p->tries[place]++;p->answers[place]+=answered;
}
// The agreed slot is kept for the whole call, however long the peer takes to open its audio. Trying other slots
// lands in its retransmission window: a headset that opens late then answers there, and repeats miss it.

// Voice frames between two attempts to deliver a control message.
static inline unsigned esco_poll_rest(bool quiet){ return quiet?3:8; }
// Half a wideband frame length. The second half completes it.
static inline void sco_wideband(struct sco_stats *a,unsigned at,const uint8_t octets[MSBC_PIECE],bool good){
    if(!(at&1)){memcpy(a->first,octets,MSBC_PIECE);a->first_good=good;return;}
    uint8_t in[MSBC_FRAME];
    int16_t pcm[MSBC_SAMPLES];
    memcpy(in,a->first,MSBC_PIECE);memcpy(in+MSBC_PIECE,octets,MSBC_PIECE);
    msbc_receive(&a->unpack,in,a->first_good,good,pcm);
    a->first_good=false;
    if(a->live)live_record(a->live,pcm,MSBC_SAMPLES);
    ssp_clear(pcm,sizeof pcm);ssp_clear(in,sizeof in);
}
// Decode one incoming frame of a call, and any that were skipped before it.
static inline void sco_decode(struct sco_stats *a,const struct sco_sound *in){
    static const uint8_t none[30];
    const unsigned at=in->at,slot=at/TALK_BLOCK;
    int16_t pcm[30];
    if(at-a->next>4)a->next=at;
    if(a->wideband){
        while(a->next<at)sco_wideband(a,a->next++,none,false);
        sco_wideband(a,at,in->octets,!in->bad);
        a->next=at+1;
        return;
    }
    while(a->next<at){
        repair_frame(&a->repair,&a->rx,none,REPAIR_ALL,pcm);
        if(a->live)live_record(a->live,pcm,30);
        if(a->echo)echo_store(a->echo,a->next,pcm);
        a->next++;
    }
    repair_frame(&a->repair,&a->rx,in->octets,in->bad,pcm);
    if(a->live)live_record(a->live,pcm,30);
    if(a->echo)echo_store(a->echo,at,pcm);
    a->next=at+1;
    if(in->bad!=REPAIR_ALL && slot<TALK_FRAMES/TALK_BLOCK){
        a->heard[slot]++;
        for(unsigned i=0;i<30;i++){
            const unsigned magnitude=pcm[i]<0?-pcm[i]:pcm[i];
            a->level[slot]+=magnitude;
            if(magnitude>a->peak)a->peak=magnitude;
        }
    }
    ssp_clear(pcm,sizeof pcm);
}
static inline void sco_voice(struct sco_stats *a,const uint8_t *octets,uint32_t bad){
    struct sco_sound in={.at=a->sent-a->first_rx,.bad=bad};
    memcpy(in.octets,octets,30);
    if(a->post)a->post(&in);
    else sco_decode(a,&in);
    ssp_clear(&in,sizeof in);
}
static inline void sco_kept(struct sco_stats *a,unsigned how,const uint8_t *octets,uint32_t bad){
    if(bad==REPAIR_ALL){a->lost_frames++;return;}
    a->kept_frames[how]++;
    for(unsigned i=0;i<30;i++)if(!(bad>>i&1)){
        a->kept_samples[how]++;
        const unsigned wrong=a->air?__builtin_popcount(octets[i]^AIR_REPLY):0,group=__builtin_popcount(bad)/4;
        a->kept_wrong[how]+=wrong;a->trust[how][group][0]++;a->trust[how][group][1]+=wrong;
    }
}
// A voice slot of a running call without a valid header. The link is known, so the payload can
// still be read. how: 1 without the header, 2 without the access code. All bad: nothing was read.
static inline bool sco_partial(struct sco_stats *a,const struct acl_security *sec,uint32_t clk,
                               uint8_t *bits,uint32_t bad,unsigned how){
    if(sec->phase!=ENC_VERIFIED || !a->talk || a->short_ev || a->hv2 || !a->received || how<1 || how>2)return false;
    uint8_t octets[30]={0};
    // Nothing vouches for this frame but its own signal. Measured with the bench peer, a fifth of
    // the bits are wrong in what is left once 8 samples are damaged, and 1 to 2% with less than 4.
    if(__builtin_popcount(bad)>=8)bad=REPAIR_ALL;
    if(bad!=REPAIR_ALL){
        acl_whiten(bits,240,clk);
        if(!br_crypt_payload(sec->key,sec->addr,clk,bits,240))return false;
        for(unsigned i=0;i<240;i++)octets[i/8]|=bits[i]<<(i%8);
        ssp_clear(bits,240);
    }
    sco_kept(a,how,octets,bad);
    sco_voice(a,octets,bad);
    ssp_clear(octets,sizeof octets);
    return true;
}
// What a payload of this slot is combined with, worked out before it arrives.
static inline bool wide_mask(const struct acl_security *sec,uint32_t clk,uint8_t mask[WIDE_BITS]){
    memset(mask,0,WIDE_BITS);
    if(sec->phase!=ENC_VERIFIED)return false;
    acl_whiten(mask,WIDE_BITS,clk);
    return br_crypt_payload(sec->key,sec->addr,clk,mask,WIDE_BITS);
}
// Decrypts a payload in place. True if it is undamaged.
static inline bool wide_open(const uint8_t mask[WIDE_BITS],uint8_t uap,uint8_t *bits){
    for(unsigned i=0;i<WIDE_BITS;i++)bits[i]^=mask[i];
    return bt_crc16_check(bits,WIDE_BYTES*8,bits+WIDE_BYTES*8,uap);
}
// Both frames of an opened packet, or of one that never came: then bits is NULL. doubt has a count for every byte.
// sure: its header was read. Otherwise the peer may have sent nothing, and only the CRC can vouch for much.
static inline void wide_deliver(struct sco_stats *a,uint8_t *bits,const uint8_t *doubt,bool good,bool sure){
    if(!a->talk || a->sent<2)return;
    a->crc_errors+=bits && sure && !good;
    a->ack|=good;
    if(!a->received){
        if(!good)return;
        a->first_rx=a->sent-1;
    }
    for(unsigned half=0;half<2;half++){
        uint8_t octets[30]={0};
        uint32_t bad=good?0:bits && !a->wideband?repair_mask(doubt+30*half):REPAIR_ALL;
        if(!sure && __builtin_popcount(bad)>=8)bad=REPAIR_ALL;
        for(unsigned i=0;bits && i<240;i++)octets[i/8]|=bits[240*half+i]<<(i%8);
        if(a->air && bits && (sure || good)){
            const unsigned wrong=air_errors(octets);
            if(wrong>60)a->air_filler++;
            else{a->air_frames++;a->air_clean+=!wrong;a->air_bits+=wrong;}
        }
        sco_kept(a,0,octets,bad);
        a->sent-=1-half;            // the frame's own place, as if it had come alone
        sco_voice(a,octets,bad);
        a->sent+=1-half;
        a->received+=bits && (sure || good);
        ssp_clear(octets,sizeof octets);
    }
    if(bits)ssp_clear(bits,WIDE_BITS);
}
// What came of the first exchange, while the second may still bring something better.
struct wide_wait { bool waiting,any,sure,good; uint8_t bits[WIDE_BITS],doubt[WIDE_BYTES+2]; };
static inline void wide_settle(struct sco_stats *a,struct wide_wait *w){
    if(w->waiting)wide_deliver(a,w->any?w->bits:NULL,w->doubt,w->good,w->sure);
    ssp_clear(w,sizeof *w);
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
        a->crc_errors++;
        // Damaged, but not lost: a call uses what is left of it, like an HV3 frame.
        if(!a->talk || !a->received || samples!=30){ssp_clear(bits,width);return true;}
    }else a->ack=true;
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
    if(a->talk && samples==30){
        sco_kept(a,0,octets,a->bad);
        sco_voice(a,octets,a->bad);
        a->received++;
        ssp_clear(octets,sizeof octets);ssp_clear(bits,width);
        return true;
    }
    cvsd_decode(&a->rx,octets,pcm,samples);
    unsigned block=a->sent?(a->sent-1)/160:0;
    if(a->sent && a->sent<=640)a->bins[(a->sent-1)/80]++;
    if(block>3)block=3;
    a->frames[block]++;
    for(unsigned i=0;i<samples;i++){
        unsigned magnitude=pcm[i]<0?-pcm[i]:pcm[i];
        a->sum[block]+=magnitude;
        if(magnitude>a->peak)a->peak=magnitude;
    }
    a->received++;
    ssp_clear(pcm,sizeof pcm);ssp_clear(octets,sizeof octets);ssp_clear(bits,width);
    return true;
}
