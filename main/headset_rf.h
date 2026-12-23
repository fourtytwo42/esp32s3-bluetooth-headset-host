// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "hfp_ag.h"
struct sdp_client;
enum rf_step { RF_IDLE,RF_MUX,RF_PN,RF_DLC,RF_MSC,RF_DATA };
struct rf_link {
    struct hfp_ag ag;
    enum rf_step step;
    uint8_t dlci,mtu,credits,granted,last_control,last_mcc,lines,rx_frames,tx_frames;
    uint8_t buffer[320];
    unsigned used;
};
bool rf_open(struct sdp_client *c);
bool rf_input(struct sdp_client *c,const uint8_t *p,unsigned n);
bool rf_drain(struct sdp_client *c);
