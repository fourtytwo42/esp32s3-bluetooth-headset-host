// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_bb.h"

// Controller clock units are 312.5 us. All scheduled rounds begin at CLK[1:0]=0.
// Each round has one or two ID opportunities, or a single normal packet.
enum br_state { BR_IDLE, BR_INQUIRY, BR_FOUND, BR_PAGE, BR_FHS, BR_POLL,
                BR_FEATURES, BR_FEATURE_ACK, BR_NEEDS_SECURITY, BR_TIMEOUT, BR_STOPPED };
struct br_round {
    uint32_t tick;                  // relative to the start of this operation
    uint8_t count, tx[2], rx[2];    // 0..78, plus 2402 MHz
    uint16_t length;
    uint8_t bits[400];              // repeated when count == 2
};
struct br_rx {
    uint32_t tick;
    uint8_t channel;
    const uint8_t *bits;
    size_t length;
};
struct br_central {
    enum br_state state;
    struct bt_fhs local, peer;
    uint32_t start, offset, elapsed, timeout, attempts;
    uint8_t frozen, remote_features[8], remote_seq;
    bool request_acked, response_ok;
    bool focus;         // the peer clock comes from a fresh inquiry. Set after br_page().
    bool raw_voice;     // also offer transparent SCO data. Set after br_page().
};
bool br_inquiry(struct br_central *c,uint32_t clock,uint32_t timeout_slots);
// Explicit selection of a previously discovered peer. Never page by display name.
bool br_page(struct br_central *c,const struct bt_fhs *local,const struct bt_fhs *peer,
             uint32_t clock,uint32_t estimated_peer_clock,uint32_t timeout_slots);
bool br_plan(const struct br_central *c,struct br_round *r);
// Predict FHS for either possible ID response before receiving it. This
// never advances the link. Only br_finish can accept a matching reply.
bool br_predict_fhs(const struct br_central *c,unsigned half,struct br_round *r);
// Call exactly once for each planned round. NULL means no response.
// 'sent' must be false if the radio could not be granted for this round.
bool br_finish(struct br_central *c,bool sent,const struct br_rx *rx);
void br_cancel(struct br_central *c);
// Leave Wi-Fi 20 ms in every 86.25 while nobody has answered. Peers listen every 1.28 s or
// 2.56 s. A period of 80 ms divides both, so one pause over a peer's window covered them all.
// Which of the 32 inquiry frequencies to send in a slot pair of 1.25 ms, counted from boot. A peer listens for
// 9 slot pairs every 1.28 or 2.56 s and then moves up one frequency. A pattern that repeats in step with that
// covers the same 9 each time and can miss it for half a minute. This one moves on by 9 per 1.28 s instead.
static inline unsigned br_inquiry_step(uint32_t pair){return (pair+(pair>>10)*24)&31;}
// 62.5 ms of inquiry, then 23.75 ms for Wi-Fi. Not a divisor of 1.28 s, for the same reason.
static inline bool br_inquiry_pause(uint32_t pair){return pair%69>=50;}
static inline bool br_page_pause(uint32_t elapsed){return elapsed%276>=212;}
// With one ID per slot pair, half a train per 10 ms. Swap the halves every 2.56 s, so that a
// window that missed its frequency gets the other half when the same train comes round.
static inline unsigned br_page_half(uint32_t elapsed){return ((elapsed>>5)^(elapsed>>13))&1;}
