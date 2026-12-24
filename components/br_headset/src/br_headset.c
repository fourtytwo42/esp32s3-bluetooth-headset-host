// SPDX-License-Identifier: AGPL-3.0-or-later
// The controls of br_headset.h. The work is in headset_call.c, on a task of its own.
#include "headset_call.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "sdr_os.h"
#include <string.h>

static struct live_audio live;
static TaskHandle_t radio;
static atomic_bool busy;

// An access point answers losses by slowing down, at worst to 1 Mbit/s. A packet of 600 bytes then takes 5 ms on the air,
// does not fit between two turns of the headset, and is repeated for seconds. Packets of 290 bytes take half that.
// TCP connections opened during the call ask the other end for such packets.
enum { CALL_MTU=290 };
static uint16_t packets_small(esp_netif_t *net){
    uint16_t usual=0;
    return net && esp_netif_get_mtu(net,&usual)==ESP_OK && usual>CALL_MTU && esp_netif_set_mtu(net,CALL_MTU)==ESP_OK?usual:0;
}

static void radio_task(void *arg){
    (void)arg;
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        if(!atomic_load(&busy))continue;
        // Wi-Fi's own power saving would let it miss its turns.
        wifi_ps_type_t saving=WIFI_PS_NONE;
        const bool wifi=esp_wifi_get_ps(&saving)==ESP_OK && saving!=WIFI_PS_NONE && esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK;
        esp_netif_t *net=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        const uint16_t usual=packets_small(net);
        live_drop(&live.play);
        live.end=headset_call(&live);
        atomic_store(&live.talking,false);
        live_drop(&live.play);
        live.last=0;
        if(usual)esp_netif_set_mtu(net,usual);
        if(wifi)esp_wifi_set_ps(saving);
        atomic_store(&busy,false);
    }
}
bool br_headset_start(void){
    if(radio)return true;
    live_init(&live);
    sdr_os_init();
    return headset_call_reserve() && xTaskCreatePinnedToCore(radio_task,"headset",16384,NULL,5,&radio,1)==pdPASS;
}
bool br_headset_connect(void){return br_headset_connect_within(40);}
bool br_headset_connect_within(unsigned seconds){
    if(!radio || atomic_load(&busy))return false;
    live.missed=live.lost=live.sent=live.confirmed=live.due=live.heard=live.codecs=0;
    live_rate(&live,8000);
    live.patience=seconds<1?1:seconds>40?40:seconds;
    atomic_store(&live.stop,false);
    atomic_store(&live.forget,false);
    atomic_store(&busy,true);
    xTaskNotifyGive(radio);
    return true;
}
void br_headset_disconnect(void){atomic_store(&live.stop,true);}
size_t br_headset_play(const int16_t *samples,size_t count){
    return atomic_load(&live.talking) && !atomic_load(&live.forget)?live_put(&live.play,samples,count):0;
}
size_t br_headset_record(int16_t *samples,size_t count){return live_get(&live.record,samples,count);}
void br_headset_play_clear(void){if(atomic_load(&live.talking))atomic_store(&live.forget,true);}
void br_headset_status(struct br_headset_status *out){
    const bool on=atomic_load(&busy);
    *out=(struct br_headset_status){
        .state=!radio?BR_HEADSET_OFF:!on?BR_HEADSET_IDLE:atomic_load(&live.talking)?BR_HEADSET_TALKING:BR_HEADSET_CONNECTING,
        .end=on?BR_HEADSET_END_NONE:live.end,.sent=live.sent,.confirmed=live.confirmed,.due=live.due,.heard=live.heard,
        .play_missed=live.missed,.record_lost=live.lost,.codecs=live.codecs,.rate=live.rate};
}
