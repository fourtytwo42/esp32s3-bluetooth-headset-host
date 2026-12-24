// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "br_headset.h"
#include "live_audio.h"
// One attempt to call the saved headset, and the call. Returns when it is over, an enum br_headset_end.
int headset_call(struct live_audio *live);
bool headset_call_reserve(void);        // the task for incoming sound
