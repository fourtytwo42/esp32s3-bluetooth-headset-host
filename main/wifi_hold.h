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
// Hold whenever no gap is open, and keep our own frames for the gap as well.
void wifi_hold_default(bool hold);
bool wifi_held(void);
struct hold_counts { unsigned kept,full,refused,sent[2],failed[2],mean[2],longest[2]; };     // 0 release, 1 hold. Times in us
void wifi_hold_read(struct hold_counts *out);
// Data frames the access point sent to us: how many at 1, 2 to 11, 6 to 12, 18 to 54 Mbit/s and at each HT
// rate, and how many of all were repeats.
struct rate_counts { unsigned slow,old,low,high,ht[8],repeats,frames; };
bool wifi_rates_start(void);
bool wifi_slow(void);           // an 802.11b frame came for us within the last half second
void wifi_rates_read(struct rate_counts *out);
// Numbered datagrams from tools/wifi_peer.py. With `talk`, ours go out every 60 ms as speech would.
struct stream_counts { unsigned expected,received,twice,while_held,latest; bool done; };
void wifi_stream_start(const char *host,unsigned ms,unsigned every_ms,bool talk);
void wifi_stream_read(struct stream_counts *out);
