// SPDX-License-Identifier: AGPL-3.0-or-later
// What the radio needs to know about a Wi-Fi station that someone else runs.
#pragma once
#include <stdbool.h>
#include <stdint.h>
uint32_t wifi_air_mhz(void);            // centre of its channel, 0 if it is not connected
// The access point's clock in units of 312.5 us, modulo 2^17. False without one.
bool wifi_air_clock(uint32_t *ticks);
