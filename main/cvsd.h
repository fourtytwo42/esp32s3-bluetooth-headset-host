// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stddef.h>

// Each direction needs its own zero-initialized state, retained between packets.
struct cvsd {
    int32_t estimate, step;
    unsigned history, count;
    int16_t previous, ring[97];
    unsigned pos;
};
// Narrowband mono. One byte for every 8 kHz sample, first bit in bit zero.
void cvsd_encode(struct cvsd *s, const int16_t *pcm, uint8_t *bytes, size_t n);
void cvsd_decode(struct cvsd *s, const uint8_t *bytes, int16_t *pcm, size_t n);
