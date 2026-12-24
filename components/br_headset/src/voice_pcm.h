// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "cvsd.h"

// Fixed 3.75 ms CVSD interval. One direction per state, initialized to
// zero on connection and cleared on disconnect. No buffering across peers.
enum { PCM24_SAMPLES = 90, CVSD_BYTES = 30 };
struct voice_output {
    struct cvsd codec;
    int16_t previous[96];
};
struct voice_input {
    struct cvsd codec;
    int16_t previous[32], last;
    unsigned missing;
};
#ifdef __cplusplus
extern "C" {
#endif
// Board playback to headset. A null source encodes silence during underrun.
void voice_output_frame(struct voice_output *s, const int16_t *samples, uint8_t *packet);
// Headset mic to board PCM. Pass null for a lost or rejected frame.
void voice_input_frame(struct voice_input *s, const uint8_t *packet, int16_t *samples);
#ifdef __cplusplus
}
#endif
