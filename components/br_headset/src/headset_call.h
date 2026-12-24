// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "br_headset.h"
#include "live_audio.h"
// One attempt to call the saved headset, and the call. Or a search, or pairing, as live->job says. Returns when it is over, an enum br_headset_end.
int headset_call(struct live_audio *live);
unsigned headset_found(struct br_headset_device *out,unsigned most);   // by the last search
bool headset_call_reserve(void);        // the task for incoming sound
