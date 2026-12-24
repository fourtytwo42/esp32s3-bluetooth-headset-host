// SPDX-License-Identifier: AGPL-3.0-or-later
// Keeps the radio loop's code in the instruction cache during a call.
#pragma once
#include <stdbool.h>
// Both cores share 32 KB of instruction cache. An application on the other core, with a display or a wake word, keeps
// pushing the loop's code out, and then replies are missed. Locked lines stay, and cost no memory. Which lines the loop
// uses depends on the headset and the compiler, so it is looked up in the cache itself.
void code_lock_begin(void);
// Once per exchange, with 100 us to spare. Looks for some exchanges, then locks a few lines each time.
void code_lock_step(void);
// Locked lines, for the log.
unsigned code_lock_end(void);
