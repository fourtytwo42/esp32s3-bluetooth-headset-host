// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// One BR payload, unpacked bits in air order, before whitening or FEC.
// Accept only a full-size locally negotiated session key and central clock.
bool br_crypt_payload(const uint8_t key[16],const uint8_t addr[6],uint32_t clk,
                      uint8_t *bits,size_t count);
bool br_cipher_kat(void);
