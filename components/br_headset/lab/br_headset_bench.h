// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdbool.h>
// Until the next restart, call this test device instead of the saved headset, which is left alone. Address and link key
// in hex, the key in HCI order. Without a key it has to be paired first, and that key is lost at the restart. Only
// while idle.
bool br_headset_bench(const char *address,const char *key);
