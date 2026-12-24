// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "auth_link.h"
#include "br_headset.h"
struct br_proof *auth_session(void);
bool bond_prepare(void);
bool bond_known(void);
uint64_t bond_address(void);
bool bond_resume(struct ssp *s,uint64_t own,uint64_t peer);
bool bond_commit(const struct ssp *s);
// Until the next restart, use this test peer instead of the saved headset. Without a key the peer
// must pair first. Nothing is read from or written to flash after this call.
void bond_bench(uint64_t address,const uint8_t key[16]);
bool bond_is_bench(void);
// Up to BR_HEADSET_MOST headsets are saved, each sealed in a record of its own. One is chosen, and all calls go to it.
// bond_new() comes after bond_prepare() and before pairing: bond_commit() then replaces the record of that address, or
// adds one, and chooses it. False if there is no room.
bool bond_new(uint64_t address,const char *name);
// From any task, while no call or pairing runs.
unsigned bond_list(struct br_headset_device *out,unsigned most);
bool bond_use(uint64_t address);
bool bond_forget(uint64_t address);
// The saved peer's clock, less a clock that outlives a restart: the access point's. Both in units of 312.5 us, modulo
// 2^17. It has a namespace of its own, so that the bond is never rewritten for it. Not kept for a test peer.
bool clock_load(uint32_t *base);
bool clock_save(uint32_t base);
void bond_clear_ram(void);
