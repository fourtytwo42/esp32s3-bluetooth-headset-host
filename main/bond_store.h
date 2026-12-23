// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "auth_link.h"
struct br_proof *auth_session(void);
bool bond_prepare(void);
bool bond_known(void);
uint64_t bond_address(void);
bool bond_resume(struct ssp *s,uint64_t own,uint64_t peer);
bool bond_commit(const struct ssp *s);
void bond_clear_ram(void);
