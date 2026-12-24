/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "voice_packet.h"
#include <string.h>

enum { VOICE_TYPE=7, ACCESS_BITS=72, HEADER_BITS=54, CHECK_BITS=16 };
static bool valid(const struct voice_link *l) {
    return l && l->lap<=0xffffff && l->lt_addr>=1 && l->lt_addr<=7 &&
        ((l->kind==VOICE_HV3 && l->octets==30) ||
        (l->kind==VOICE_EV3 && l->octets>=1 && l->octets<=30));
}
static size_t body_size(const struct voice_link *l) {
    return l->octets*8u+(l->kind==VOICE_EV3?CHECK_BITS:0);
}
static void whiten(uint8_t seed, uint8_t *bits, size_t count) {
    struct bt_whitener w;
    bt_whitener_init(&w, seed);
    // Continue after the ten header bits and eight HEC bits, before FEC.
    for(unsigned i=0;i<18;i++) (void)bt_whitener_next(&w);
    bt_whitener_apply(&w,bits,count);
}
size_t voice_pack(const struct voice_link *l, uint8_t seed,
    const struct bt_header *h, const uint8_t *payload, size_t length,
    uint8_t *packet, size_t capacity) {
    if(!valid(l) || seed>63 || !h || h->lt_addr!=l->lt_addr || h->type!=VOICE_TYPE ||
        !payload || length!=l->octets || !packet || capacity<VOICE_PACKET_CAPACITY) return 0;
    const size_t start=bt_encode_packet(l->lap,l->uap,seed,h,NULL,0,NULL,0,packet);
    if(start!=ACCESS_BITS+HEADER_BITS) return 0;
    uint8_t *body=packet+start;
    for(size_t i=0;i<length*8;i++) body[i]=(payload[i/8]>>(i%8))&1;
    if(l->kind==VOICE_EV3) bt_crc16(body,length*8,l->uap,body+length*8);
    whiten(seed,body,body_size(l));
    return start+body_size(l);
}
bool voice_unpack(const struct voice_link *l, uint8_t seed,
    const uint8_t *bits, size_t available, struct bt_header *header,
    uint8_t *payload, size_t capacity) {
    if(!valid(l) || seed>63 || !bits || !payload || !header ||
        capacity<l->octets || available<HEADER_BITS+body_size(l)) return false;
    struct bt_header h;
    bool ok=false;
    bt_decode_header(bits,seed,l->uap,&h,&ok,NULL);
    if(!ok || h.type!=VOICE_TYPE || h.lt_addr!=l->lt_addr) return false;
    uint8_t body[VOICE_MAX_OCTETS*8+CHECK_BITS];
    memcpy(body,bits+HEADER_BITS,body_size(l));
    whiten(seed,body,body_size(l));
    if(l->kind==VOICE_EV3 && !bt_crc16_check(body,l->octets*8,body+l->octets*8,l->uap)) return false;
    memset(payload,0,l->octets);
    for(size_t i=0;i<l->octets*8u;i++) payload[i/8]|=body[i]<<(i%8);
    *header=h;
    return true;
}
