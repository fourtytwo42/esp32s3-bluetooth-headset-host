// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
// A plain Wi-Fi station for radio-sharing trials. Networks come from the
// "br_wifi" namespace: ssid, password, then ssid1, password1 up to 9.
// Credentials are never printed.
struct wifi_counts {
    unsigned drops,pings,replies,ping_sum,ping_max,down,up,echo_max;
    unsigned beacons,quiet;     // beacons heard, and the longest time without one in ms
    unsigned first,mean;        // when they had been received, in us after they were due
};
// Bit 0: send no 802.11b rates. Bit 1: no frame aggregation.
int wifi_link_start(unsigned options);
uint32_t wifi_link_mhz(void);
bool wifi_link_up(void);
int wifi_link_rssi(void);
const uint8_t *wifi_link_home(void);     // address of the access point
// Time from the access point's last beacon to the given esp_timer time, in us. Negative if unknown.
int wifi_link_beacon(int64_t us);
// The access point's clock in units of 312.5 us, modulo 2^17. False without one.
bool wifi_link_clock(uint32_t *ticks);
int wifi_link_save(const char *ssid,const char *password);
// mode 0: pings only, 1: also download, 2: also upload,
// 3: also 64 kbit/s each way, echoed by the peer, like a voice service.
// 4: also a conversation with a voice service. See chat() in wifi_link.c.
void wifi_load_start(const char *host);
enum { CHAT_TURNS=12 };
struct chat_counts {
    unsigned turns,missing;             // replies heard in full, and packets short in the others
    uint16_t wait[CHAT_TURNS];          // ms from the end of a question to the first sound, without the thinking time
    uint16_t need[CHAT_TURNS];          // ms of buffer the reply would have needed to play without a gap
};
void wifi_chat_read(struct chat_counts *out);
void wifi_load_mode(int mode);
void wifi_load_read(struct wifi_counts *out);
