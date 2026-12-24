// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Classic BR/EDR non-SC authentication. Parameters in Bluetooth wire order.
void br_e1(const uint8_t key[16],const uint8_t rand[16],const uint8_t addr[6],uint8_t result[16]);
void br_e3(const uint8_t key[16],const uint8_t rand[16],const uint8_t aco[12],uint8_t result[16]);
bool br_auth_kat(void);
