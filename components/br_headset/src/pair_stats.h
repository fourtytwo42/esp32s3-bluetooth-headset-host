// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ssp.h"
#include "bt_br/bt_bb.h"
// Counts only. No packet bodies, peer identifiers, public keys or nonces.
struct pair_stats {
    unsigned polls,requests,base_ack,ack_waiting,no_reply,nulls,invalid;
    unsigned duplicates,fresh,seq[2],arqn[2],accepted,rejected;
    unsigned first_tx,first_ack,last_rx;
};
static inline void pair_observe(struct pair_stats *d,unsigned round,bool tx,
        bool delivered,const struct bt_header *h,unsigned last,
        size_t bytes,unsigned opcode,unsigned reference){
    if(tx){
        d->requests++;
        if(!d->first_tx)d->first_tx=round;
    }else d->polls++;
    if(!h || h->lt_addr!=1){d->no_reply++;return;}
    d->last_rx=round;
    d->arqn[h->arqn&1]++;
    if(tx && !delivered){
        if(h->arqn){
            d->base_ack++;
            if(!d->first_ack)d->first_ack=round;
        }else d->ack_waiting++;
    }
    if(h->type==BT_TYPE_NULL){d->nulls++;return;}
    if(!bytes){d->invalid++;return;}
    d->seq[h->seqn&1]++;
    if(last==h->seqn)d->duplicates++;
    else d->fresh++;
    if(reference==65){
        if(opcode==3 && bytes==2)d->accepted++;
        if(opcode==4 && bytes==3)d->rejected++;
    }
}
