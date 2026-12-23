// SPDX-License-Identifier: AGPL-3.0-or-later
// Receive gain during a call, from the level of the peer's voice frames. 8 steps are about 8 dB.
// Too little and the converter's own noise damages weak frames. At 72 the receiver overloads.
// Clipping a strong peer is harmless: GFSK carries nothing in its amplitude.
#pragma once
enum { RX_GAIN_CALL=40, RX_GAIN_TOP=60, RX_GAIN_STEP=4, RX_GAIN_FRAMES=32, RX_LEVEL_LOW=100, RX_LEVEL_HIGH=220 };
// level: average magnitude of the last frames, in converter units
static inline int rx_gain_next(int gain,unsigned level){
    if(level<RX_LEVEL_LOW && gain+RX_GAIN_STEP<=RX_GAIN_TOP)return gain+RX_GAIN_STEP;
    if(level>RX_LEVEL_HIGH && gain-RX_GAIN_STEP>=RX_GAIN_CALL)return gain-RX_GAIN_STEP;
    return gain;
}
