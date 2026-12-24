// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
// Ask the access point to keep our frames while Bluetooth has the radio, with the power management
// flag that a sleeping station uses. Experimental. Wi-Fi's own power saving has to be off.
bool wifi_hold_start(const uint8_t ap[6]);
// The radio is free for Wi-Fi for the next `us`. Announces that, and the end `lead` us before it.
void wifi_hold_gap(unsigned us,unsigned lead);
void wifi_hold_say(bool hold);
bool wifi_held(void);
struct hold_counts { unsigned refused,sent[2],failed[2],mean[2],longest[2]; };     // 0 release, 1 hold. Times in us
void wifi_hold_read(struct hold_counts *out);
// Numbered datagrams from tools/wifi_peer.py, 5 ms apart. Nothing is sent back, so each loss shows.
struct stream_counts { unsigned expected,received,twice,while_held,latest; bool done; };
void wifi_stream_start(const char *host,unsigned ms);
void wifi_stream_read(struct stream_counts *out);
