// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "br_headset.h"
enum ag_stage { AG_LOCKED,AG_FEATURES,AG_INDICATORS,AG_STATUS,AG_EVENTS,AG_READY };
enum { AG_NOTES=8 };
struct hfp_ag {
    enum ag_stage stage;
    bool events,discard,assistant;
    bool negotiate,cvsd,selecting,selected;
    bool local_call,hangup,speaker_known;
    uint8_t call_step;
    uint8_t requests;
    uint16_t hf_features;
    uint8_t codec;              // the one asked for with ag_choose()
    uint16_t codecs;            // what the headset offers: bit 0 for codec 1 (CVSD), bit 1 for codec 2 (mSBC)
    uint8_t speaker,mic,used;
    char line[96];
    bool stay;                  // a hang-up ends that call only, and the next one begins on the same connection
    uint8_t as;                 // enum br_headset_as
    bool again;                 // the next one is due: ag_local_event() until it is open
    uint8_t noted;              // for the caller to take, and set to 0
    struct br_headset_sign notes[AG_NOTES];
};
// Revoke before processing any more bytes on security loss or disconnect.
void ag_close(struct hfp_ag *ag);
bool ag_open(struct hfp_ag *ag,bool authenticated,bool encrypted,bool owner_approved);
// Deliver only complete response records. Callback must copy or consume before returning.
typedef bool (*ag_emit)(void *,const char *);
bool ag_local_event(struct hfp_ag *a,bool end,ag_emit emit,void *ctx);
bool ag_set_speaker(struct hfp_ag *a,unsigned value,ag_emit emit,void *ctx);
// The +BCS record that asks for a codec the headset offers: wideband if both can, else CVSD. Also asks again after a
// link with the first choice came to nothing. The headset confirms, and `selected` is set.
const char *ag_choose(struct hfp_ag *a,bool wideband);
bool ag_feed(struct hfp_ag *ag,const uint8_t *p,size_t n,ag_emit emit,void *ctx);
