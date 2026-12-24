// SPDX-License-Identifier: AGPL-3.0-or-later
#include "wifi_air.h"
#include "esp_wifi.h"
static bool connected(void){
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
}
uint32_t wifi_air_mhz(void){
    uint8_t first=0;
    wifi_second_chan_t second;
    if(!connected() || esp_wifi_get_channel(&first,&second)!=ESP_OK || !first)return 0;
    return first==14?2484:2407+5*first;
}
bool wifi_air_clock(uint32_t *ticks){
    const int64_t tsf=connected()?esp_wifi_get_tsf_time(WIFI_IF_STA):0;
    if(tsf<=0)return false;
    *ticks=(uint32_t)((uint64_t)tsf*2/625)&0x1ffff;
    return true;
}
