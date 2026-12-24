// SPDX-License-Identifier: AGPL-3.0-or-later
// Wideband speech of the Hands-Free Profile: SBC with 8 subbands, 15 blocks, mono, loudness allocation and
// bitpool 26. 120 samples at 16 kHz become 57 bytes. Whole numbers only: a FreeRTOS task that uses floating
// point is tied to the core where it first did so.
#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { MSBC_SAMPLES=120, MSBC_BYTES=57, MSBC_BANDS=8, MSBC_BLOCKS=15, MSBC_POOL=26 };
// Each direction needs its own zero-initialized state, retained between frames.
struct msbc_encoder { int16_t past[72]; };                      // newest last
struct msbc_decoder { int32_t v[10][16]; unsigned at; };
void msbc_encode(struct msbc_encoder *s,const int16_t pcm[MSBC_SAMPLES],uint8_t out[MSBC_BYTES]);
// False if this is no such frame, or its header is damaged. Then nothing was changed.
bool msbc_decode(struct msbc_decoder *s,const uint8_t in[MSBC_BYTES],int16_t pcm[MSBC_SAMPLES]);
