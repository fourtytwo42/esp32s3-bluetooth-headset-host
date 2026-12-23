// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "central.h"
// Simulated peer only. Return the first failed source line or zero.
typedef bool (*br_loop)(uint8_t *bits,size_t n);
int central_trial(uint32_t clk,unsigned index,unsigned drops,br_loop loop);
