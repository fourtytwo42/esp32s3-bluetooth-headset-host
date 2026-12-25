// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ssp.h"
#include "headset_rf.h"
#include "music_link.h"
// Bounded, encrypted L2CAP basic-mode channels for SDP and RFCOMM.
enum { SDP_QUEUE=20 };
struct sdp_client {
    bool started,local_ok,remote_ok,queried,failed;
    uint16_t cid,received,needed;
    uint8_t service,signal,reason,pending,head;
    struct lmp_packet queue[SDP_QUEUE];
    uint8_t llid[SDP_QUEUE],rx[676];
    unsigned frames;
    unsigned wait,features,attempt;
    uint16_t peer_psm[6];
    unsigned incoming;
    uint16_t inbound;
    uint8_t inbound_stage,search_type,searches;
    bool inbound_conf,inbound_req;
    uint16_t rf_cid;
    bool rf_requested,rf_conf,rf_req,closing,closed,verified_resume;
    struct rf_link rf;
    bool assistant,local_call,stay;
    uint8_t as;                             // enum br_headset_as
    uint8_t again_wait;                     // polls until the next step of a new call
    bool echo;
    uint8_t list[256],parts;                // a service answer that came in pieces
    uint16_t listed;
    struct music_link music;
    uint8_t early[12];                      // a connection request to answer once started
};
bool rf_local_event(struct sdp_client *c,bool end);
bool rf_speaker(struct sdp_client *c,unsigned value);
bool rf_send(struct sdp_client *c,const uint8_t *frame,unsigned n);
// False if the queue has no room for it.
bool sdp_send(struct sdp_client *c,unsigned cid,const uint8_t *p,unsigned n);
bool sdp_signal(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n);
bool sdp_start(struct sdp_client *c);
bool sdp_poll(struct sdp_client *c);
bool sdp_receive(struct sdp_client *c,unsigned llid,const uint8_t *data,size_t count);
// Data from the peer before sdp_start. `secure`: it came encrypted. Never opens anything.
void sdp_early(struct sdp_client *c,bool secure,unsigned llid,const uint8_t *data,size_t count);
unsigned sdp_next(struct sdp_client *c,struct lmp_packet *packet);
