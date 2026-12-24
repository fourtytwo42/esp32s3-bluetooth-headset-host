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
// Bit 0 refuses the 802.11b rates, bit 1 turns frame aggregation off.
int wifi_link_start(unsigned options);
uint32_t wifi_link_mhz(void);
bool wifi_link_up(void);
int wifi_link_rssi(void);
// Time from the access point's last beacon to the given esp_timer time, in us. Negative if unknown.
int wifi_link_beacon(int64_t us);
int wifi_link_save(const char *ssid,const char *password);
// mode 0: pings only, 1: also download, 2: also upload,
// 3: also 64 kbit/s each way, echoed by the peer, like a voice service.
void wifi_load_start(const char *host);
void wifi_load_mode(int mode);
void wifi_load_read(struct wifi_counts *out);
