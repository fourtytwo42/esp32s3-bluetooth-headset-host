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
    bool blind;         // nothing is known of the peer clock. Set after br_page().
                        // Both: the clock is remembered, and may be wrong if the peer was restarted since.
    uint32_t aimed_at;  // when a page answer last gave the peer's clock
    bool wide_voice;    // and double-size voice frames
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
// Which of the 32 inquiry frequencies to send in a turn of the search, counted from boot. Sending, listening and
// decoding take 1.4 ms, so 896 turns fill 1.28 s. A peer listens for 8 turns every 1.28 or 2.56 s and then moves up
// one frequency. A pattern in step with that covers the same few each time and can miss it for half a minute.
// This one moves on in each 1.28 s, so that successive windows cover different frequencies.
enum { BR_INQUIRY_TURN_CYCLES=342857 };      // 1428.6 us at 240 MHz
static inline unsigned br_inquiry_step(uint32_t turn){return (turn+turn/896*20)&31;}
// 61.4 ms of inquiry, then 24.3 ms for Wi-Fi. Not a divisor of 1.28 s, for the same reason.
static inline bool br_inquiry_pause(uint32_t turn){return turn%60>=43;}
// The pause moves in each 1.28 s. At a fixed place it could cover the same peer's window every time: one adapter
// listened every 2.58 s, 30 whole pauses.
static inline bool br_page_pause(uint32_t elapsed){return (elapsed+(elapsed>>12)*234)%276>=212;}
// The same with a choice of lengths, and of how far the pattern moves in each 1.28 s.
static inline bool br_page_rest(uint32_t elapsed,unsigned on,unsigned period,unsigned move){
    return (elapsed+(elapsed>>12)*move)%period>=on;
}
// Some headsets listen only every 5.12 s, so 20 s hold three or four windows. They get the most of the radio. In a longer
// search Wi-Fi has half of it after that, in turns of about 22 ms. Stop the search for a conversation.
// Waiting for a call. The headset sends an ID on 16 of 32 channels in turn, on each every 10 ms, and changes to the other 16
// every 1.28 s or later. The board listens for 22 ms on one channel, then on one of the other half.
enum { BR_CALL_SLACK=144, BR_CALL_SAMPLES=(68+BR_CALL_SLACK+2)*16 };
static inline unsigned br_call_step(unsigned turn){return (turn&1)<<4|(turn>>1&15);}
enum { BR_PAGE_KEEN=20*3200, BR_PAGE_ON=72, BR_PAGE_PERIOD=136, BR_PAGE_MOVE=108 };
static inline bool br_page_gentle(uint32_t elapsed,uint32_t aimed_at){
    return elapsed-aimed_at<BR_PAGE_KEEN?br_page_pause(elapsed):br_page_rest(elapsed,BR_PAGE_ON,BR_PAGE_PERIOD,BR_PAGE_MOVE);
}
// The move and the step were chosen together: with others some peers go unheard for much longer.
enum { BR_PAGE_STEP=10 };
// Paging without a clock is a search too: 1024 turns of 1.25 ms fill 1.28 s, and each 1.28 s covers other frequencies.
static inline unsigned br_page_step(uint32_t elapsed){return ((elapsed>>2)+(elapsed>>12)*BR_PAGE_STEP)&31;}
// A remembered clock gets every other turn for the first windows of a peer. The turns between, and all later ones,
// search as if nothing were known.
enum { BR_RECALL_FOR=4*4096+512 };
static inline bool br_recall_turn(uint32_t elapsed,uint32_t aimed_at){return elapsed-aimed_at<BR_RECALL_FOR && !(elapsed>>2&1);}
// A peer that listens on channel x has 'x' in bits 16 to 12 of its clock. That corrects an estimate, or gives a first
// one that is at most 0.64 s off. Then the channel next to the expected one is the worst case.
static inline uint32_t br_clock_heard(uint32_t estimate,bool known,unsigned x){
    enum { STEP=4096, ALL=32*STEP, EDGE=256 };
    const uint32_t from=x*STEP;
    const uint32_t in=(estimate-from)&(ALL-1);          // how far into its 1.28 s
    if(!known || (in>=2*STEP && in<ALL-STEP))return from+STEP/2;
    if(in<STEP)return estimate&(ALL-1);
    return in<2*STEP?from+STEP-EDGE:from+EDGE;
}
// With one ID per slot pair, half a train per 10 ms. Swap the halves every 2.56 s, so that a
// window that missed its frequency gets the other half when the same train comes round.
static inline unsigned br_page_half(uint32_t elapsed){return ((elapsed>>5)^(elapsed>>13))&1;}
