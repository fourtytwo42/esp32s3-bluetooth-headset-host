// SPDX-License-Identifier: AGPL-3.0-or-later
// A headset that beeps and then repeats what you say. Replace sound() with your own sound.
//
// Press the button to pair the first headset, and later to start or end a call. Hold it for 2 s to pair another one.
// If the search finds several, press for the next one and hold to pair it.
#include "br_headset.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <string.h>

static const char *TAG="starter";
static volatile bool online;

static struct br_headset_status status(void){
    struct br_headset_status s;
    br_headset_status(&s);
    return s;
}

// ---- Sound: 16-bit mono samples, 8000 or 16000 a second. This is the part to replace.

static void sound(void *arg){
    static int16_t pcm[320];                    // 20 ms at 16000
    unsigned beeped=0;
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(10));
        const struct br_headset_status s=status();
        if(s.state!=BR_HEADSET_TALKING){beeped=0;continue;}
        size_t count=br_headset_record(pcm,s.rate/50);
        const unsigned length=s.rate/2,ramp=s.rate/100;
        if(beeped<length){                      // half a second of a quiet 1 kHz tone that fades in and out
            static const int8_t wave[8]={0,45,64,45,0,-45,-64,-45};
            for(count=0;count<s.rate/50 && beeped+count<length;count++){
                const unsigned at=beeped+count,left=length-at,loud=at<ramp?at:left<ramp?left:ramp;
                pcm[count]=(int16_t)(wave[at/(s.rate/8000)%8]*(int)(16*loud)/(int)ramp);
            }
            beeped+=br_headset_play(pcm,count); // takes what fits, up to 128 ms ahead
        }else br_headset_play(pcm,count);       // your voice
    }
}

// ---- Wi-Fi: an ordinary station. Join before the first call: the radio then knows the channel to share.

static void on_wifi(void *arg,esp_event_base_t base,int32_t id,void *data){
    if(base==IP_EVENT)online=true;
    else{
        online=false;
        esp_wifi_connect();
    }
}
static void wifi_join(void){
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if(!CONFIG_STARTER_WIFI_SSID[0])return;
    esp_netif_create_default_wifi_sta();
    const wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_START,on_wifi,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,on_wifi,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,on_wifi,NULL));
    wifi_config_t station={0};
    strncpy((char *)station.sta.ssid,CONFIG_STARTER_WIFI_SSID,sizeof station.sta.ssid);
    strncpy((char *)station.sta.password,CONFIG_STARTER_WIFI_PASSWORD,sizeof station.sta.password);
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA,&station));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_bandwidth(WIFI_IF_STA,WIFI_BW20));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_LOGI(TAG,"Joining Wi-Fi");
    while(!online)vTaskDelay(pdMS_TO_TICKS(100));
    ESP_LOGI(TAG,"Wi-Fi is ready");
}

// ---- The button

enum press {NOTHING,SHORT,LONG};
static enum press button(void){                 // call every 20 ms
    static unsigned held;
    if(!gpio_get_level(CONFIG_STARTER_BUTTON))return ++held==100?LONG:NOTHING;
    const unsigned was=held;
    held=0;
    return was>=2 && was<100?SHORT:NOTHING;
}

// ---- The headset

static bool saved(void){
    struct br_headset_device d;
    return br_headset_saved(&d,1)>0;
}
// A neighbour's speaker or TV may be found too. If there is more than one, you choose, so nobody else's is taken by mistake.
static struct br_headset_device found[8];
static unsigned choices,choice;
static int64_t asked;                           // when the choice was last shown

static bool pair_with(const struct br_headset_device *d){
    choices=0;
    ESP_LOGI(TAG,"Pairing with %s",d->name[0]?d->name:"the one without a name");
    return br_headset_pair(d->address);
}
static void show_choice(void){
    const struct br_headset_device *d=&found[choice];
    ESP_LOGI(TAG,"%u of %u: %s, address ending in %04x. Hold the button for 2 seconds to pair it, or press for the next.",
             choice+1,choices,d->name[0]?d->name:"(no name)",(unsigned)(d->address&0xffff));
    asked=esp_timer_get_time();
}
static bool pair_found(void){                   // true if there was only one, and pairing began
    const unsigned n=br_headset_found(found,8);
    if(n==1)return pair_with(&found[0]);
    if(!n)ESP_LOGW(TAG,"No headset found. Put it in pairing mode and hold the button for 2 seconds.");
    else{
        choices=n;
        choice=0;
        show_choice();
    }
    return false;
}
void app_main(void){
    esp_err_t nvs=nvs_flash_init();             // keeps the paired headsets
    if(nvs==ESP_ERR_NVS_NO_FREE_PAGES || nvs==ESP_ERR_NVS_NEW_VERSION_FOUND){
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs=nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs);
    const gpio_config_t pin={.pin_bit_mask=1ULL<<CONFIG_STARTER_BUTTON,.mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&pin));
    wifi_join();
    // A call holds core 1. Everything of yours belongs on core 0.
    if(!br_headset_start() || xTaskCreatePinnedToCore(sound,"sound",4096,NULL,5,NULL,0)!=pdPASS){
        ESP_LOGE(TAG,"Not enough memory");
        return;
    }
    enum br_headset_state doing=BR_HEADSET_IDLE;    // what was asked for last
    bool talked=false,again=saved();                // call the saved headset at once
    unsigned pause=5;
    int64_t when=0;
    if(!again)ESP_LOGI(TAG,"Put your headset in pairing mode and press the button");
    for(;;vTaskDelay(pdMS_TO_TICKS(20))){
        const enum press press=button();
        const struct br_headset_status s=status();
        if(s.state!=BR_HEADSET_IDLE){
            if(s.state==BR_HEADSET_TALKING && !talked){
                talked=true;
                ESP_LOGI(TAG,"Talking, %u samples a second",s.rate);
            }
            if(press==SHORT)br_headset_disconnect();    // a search too: it goes on with what was found
            continue;
        }
        if(doing==BR_HEADSET_SEARCHING){
            doing=s.end==BR_HEADSET_END_NONE && pair_found()?BR_HEADSET_PAIRING:BR_HEADSET_IDLE;
            continue;
        }
        if(doing==BR_HEADSET_PAIRING){
            again=s.end==BR_HEADSET_END_PAIRED;
            when=0;
            if(again)ESP_LOGI(TAG,"Paired");
            else ESP_LOGW(TAG,"Pairing failed (reason %d). Hold the button for 2 seconds to try again.",s.end);
        }else if(doing==BR_HEADSET_CONNECTING){
            ESP_LOGI(TAG,"%s (reason %d)",talked?"The call is over":"No call",s.end);
            if(s.end==BR_HEADSET_END_WIFI && online)esp_restart();      // Wi-Fi moved to another channel
            // Somebody ended the call: wait for the button. Otherwise try again, less and less often.
            again=s.end!=BR_HEADSET_END_US && s.end!=BR_HEADSET_END_PEER && s.end!=BR_HEADSET_END_UNKNOWN;
            pause=talked?5:pause<60?pause*2:60;
            when=esp_timer_get_time()+pause*1000000LL;
        }
        doing=BR_HEADSET_IDLE;
        if(choices){
            if(press==LONG){
                if(pair_with(&found[choice]))doing=BR_HEADSET_PAIRING;
            }else if(press==SHORT){
                choice=(choice+1)%choices;
                show_choice();
            }else if(esp_timer_get_time()-asked>60*1000000LL){
                choices=0;
                ESP_LOGI(TAG,"Nothing chosen");
            }
            continue;
        }
        if(press==LONG || (press==SHORT && !saved())){
            ESP_LOGI(TAG,"Searching for 30 seconds");
            if(br_headset_search(30))doing=BR_HEADSET_SEARCHING;
        }else if(press==SHORT || (again && esp_timer_get_time()>=when)){
            ESP_LOGI(TAG,"Calling the headset");
            talked=false;
            // An attempt takes radio time from Wi-Fi, so only one that somebody asked for gets the full 40 s.
            if(br_headset_connect_within(press==SHORT || !when?40:20))doing=BR_HEADSET_CONNECTING;
        }
    }
}
