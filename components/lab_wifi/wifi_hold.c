// SPDX-License-Identifier: AGPL-3.0-or-later
#include "wifi_hold.h"
#include <string.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdlib.h>
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"

// IEEE 802.11 null function: no data, to the access point. The flag in the second byte says that the
// station is about to sleep, so the access point keeps its frames until one arrives without the flag.
enum { NULL_FUNCTION=0x48, TO_AP=0x01, ASLEEP=0x10, HEADER=24 };
static uint8_t frame[2][HEADER];
static bool ready;
static volatile bool held,by_default;
static TaskHandle_t speaker;
static esp_timer_handle_t closing;
static volatile unsigned gap_us,gap_lead;
static volatile uint32_t gap_from,said[2];
static struct hold_counts counts;
static unsigned total[2];

// Replaces the driver's check of esp_wifi_80211_tx(), which refuses the flag. This one is stricter: it lets
// nothing pass but the two frames above, from this station to its own access point.
int ieee80211_raw_frame_sanity_check(int32_t ifx,const void *buffer,int32_t len,bool number){
    return ready && ifx==WIFI_IF_STA && number && len==HEADER &&
           (!memcmp(buffer,frame[0],HEADER) || !memcmp(buffer,frame[1],HEADER))?ESP_OK:ESP_ERR_INVALID_ARG;
}
static void on_sent(const esp_80211_tx_info_t *t){
    if(!t->data || t->data[0]!=NULL_FUNCTION)return;
    const int hold=!!(t->data[1]&ASLEEP);
    const uint32_t us=(uint32_t)esp_timer_get_time()-said[hold];
    if(t->tx_status!=WIFI_SEND_SUCCESS){counts.failed[hold]++;return;}
    counts.sent[hold]++;total[hold]+=us;
    if(us>counts.longest[hold])counts.longest[hold]=us;
}
void wifi_hold_say(bool hold){
    if(!ready)return;
    said[hold]=(uint32_t)esp_timer_get_time();
    held=hold;
    if(esp_wifi_80211_tx(WIFI_IF_STA,frame[hold],HEADER,true)!=ESP_OK)counts.refused++;
}
// The network stack's way out. See the --wrap options in CMakeLists.txt. Anything we send tells the access
// point that we are awake, and it would answer into the next voice slot. So keep our frames too until the gap.
int __real_esp_wifi_internal_tx(wifi_interface_t ifx,void *buffer,uint16_t len);
esp_err_t __real_esp_wifi_internal_tx_by_ref(wifi_interface_t ifx,void *buffer,size_t len,void *netstack);
struct waiting { wifi_interface_t ifx; uint16_t len; uint8_t data[]; };
enum { WAITING=16 };
static QueueHandle_t outgoing;
static bool keep(wifi_interface_t ifx,const void *buffer,size_t len){
    if(!by_default || !held || !outgoing || len>1600)return false;
    struct waiting *w=malloc(sizeof *w+len);
    if(!w)return false;
    w->ifx=ifx;w->len=len;
    memcpy(w->data,buffer,len);
    if(xQueueSend(outgoing,&w,0)==pdTRUE)return true;
    free(w);
    counts.full++;
    return false;
}
static void let_out(void){
    struct waiting *w;
    while(outgoing && xQueueReceive(outgoing,&w,0)==pdTRUE){
        __real_esp_wifi_internal_tx(w->ifx,w->data,w->len);
        free(w);
        counts.kept++;
    }
}
int __wrap_esp_wifi_internal_tx(wifi_interface_t ifx,void *buffer,uint16_t len){
    return keep(ifx,buffer,len)?ESP_OK:__real_esp_wifi_internal_tx(ifx,buffer,len);
}
esp_err_t __wrap_esp_wifi_internal_tx_by_ref(wifi_interface_t ifx,void *buffer,size_t len,void *netstack){
    return keep(ifx,buffer,len)?ESP_OK:__real_esp_wifi_internal_tx_by_ref(ifx,buffer,len,netstack);
}
void wifi_hold_default(bool hold){
    by_default=hold;
    wifi_hold_say(hold);
    if(!hold)let_out();
}
static void on_close(void *arg){wifi_hold_say(by_default);}
static void speak(void *arg){
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        wifi_hold_say(false);
        let_out();
        const int left=(int)(gap_us-gap_lead)-(int)((uint32_t)esp_timer_get_time()-gap_from);
        if(left>50)esp_timer_start_once(closing,left);
        else wifi_hold_say(by_default);
    }
}
bool wifi_hold_start(const uint8_t ap[6]){
    if(ready)return true;
    uint8_t own[6];
    if(esp_read_mac(own,ESP_MAC_WIFI_STA)!=ESP_OK || esp_wifi_register_80211_tx_cb(on_sent)!=ESP_OK)return false;
    for(int i=0;i<2;i++){
        frame[i][0]=NULL_FUNCTION;frame[i][1]=TO_AP|(i?ASLEEP:0);
        memcpy(frame[i]+4,ap,6);memcpy(frame[i]+10,own,6);memcpy(frame[i]+16,ap,6);
    }
    outgoing=xQueueCreate(WAITING,sizeof(struct waiting *));
    if(!outgoing)return false;
    const esp_timer_create_args_t t={.callback=on_close,.name="hold"};
    if(esp_timer_create(&t,&closing)!=ESP_OK ||
       xTaskCreatePinnedToCore(speak,"hold",3072,NULL,21,&speaker,0)!=pdPASS)return false;
    return ready=true;
}
void wifi_hold_gap(unsigned us,unsigned lead){
    if(!ready)return;
    by_default=true;
    gap_us=us;gap_lead=lead;gap_from=(uint32_t)esp_timer_get_time();
    xTaskNotifyGive(speaker);
}
bool wifi_held(void){return held;}
void wifi_hold_read(struct hold_counts *o){
    for(int i=0;i<2;i++)counts.mean[i]=counts.sent[i]?total[i]/counts.sent[i]:0;
    *o=counts;
    memset(&counts,0,sizeof counts);
    total[0]=total[1]=0;
}

static struct rate_counts rates;
static volatile uint32_t slow_at;
static volatile bool slow_seen;
bool wifi_slow(void){return slow_seen && (uint32_t)esp_timer_get_time()-slow_at<500000;}
static uint8_t self[6];
static void on_frame(void *buffer,wifi_promiscuous_pkt_type_t type){
    const wifi_promiscuous_pkt_t *p=buffer;
    if(type!=WIFI_PKT_DATA || memcmp(p->payload+4,self,6))return;
    rates.frames++;rates.repeats+=p->payload[1]>>3&1;
    if(p->rx_ctrl.sig_mode){rates.ht[p->rx_ctrl.mcs&7]++;return;}
    // Legacy rate codes: 0 to 7 are 802.11b, 8 to 15 are 48, 24, 12, 6, 54, 36, 18 and 9 Mbit/s.
    const unsigned r=p->rx_ctrl.rate;
    if(r<8){slow_at=(uint32_t)esp_timer_get_time();slow_seen=true;}
    if(!r)rates.slow++;
    else if(r<8)rates.old++;
    else if(r==10 || r==11 || r==15)rates.low++;
    else rates.high++;
}
bool wifi_rates_start(void){
    const wifi_promiscuous_filter_t only={.filter_mask=WIFI_PROMIS_FILTER_MASK_DATA};
    return esp_read_mac(self,ESP_MAC_WIFI_STA)==ESP_OK && esp_wifi_set_promiscuous_filter(&only)==ESP_OK &&
           esp_wifi_set_promiscuous_rx_cb(on_frame)==ESP_OK && esp_wifi_set_promiscuous(true)==ESP_OK;
}
void wifi_rates_read(struct rate_counts *o){*o=rates;memset(&rates,0,sizeof rates);}

enum { STREAM_MAX=4096, TALK_MS=60, TALK_BYTES=180 };
static struct stream_counts stream;
static struct sockaddr_in source;
static unsigned stream_ms,stream_every;
static bool stream_talk;
static void listen_stream(void *arg){
    static uint8_t seen[STREAM_MAX/8],in[256];
    memset(seen,0,sizeof seen);
    int s=socket(AF_INET,SOCK_DGRAM,0);
    struct timeval wait={.tv_usec=20000};
    static uint8_t speech[TALK_BYTES];
    const uint32_t ask[3]={0x4d525453,stream_ms/stream_every,stream_every};
    if(s>=0 && !setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait) &&
       sendto(s,ask,sizeof ask,0,(struct sockaddr *)&source,sizeof source)==sizeof ask){
        int64_t first=0,begin=esp_timer_get_time(),end=begin+2000000,said_at=begin,asked=begin;
        while(esp_timer_get_time()<end){
            uint32_t n;
            const int64_t t=esp_timer_get_time();
            if(!first && t-asked>300000){       // the request itself can get lost
                asked=t;
                sendto(s,ask,sizeof ask,0,(struct sockaddr *)&source,sizeof source);
            }
            if(first && stream_talk && t-said_at>=TALK_MS*1000){
                said_at=t;
                sendto(s,speech,sizeof speech,0,(struct sockaddr *)&source,sizeof source);
            }
            if(recv(s,in,sizeof in,0)<4)continue;
            memcpy(&n,in,4);
            if(n>=stream.expected)continue;
            const int64_t now=esp_timer_get_time();
            if(!first){first=now-(int64_t)n*stream_every*1000;end=first+(int64_t)stream_ms*1000+500000;}
            if(seen[n/8]>>(n%8)&1){stream.twice++;continue;}
            seen[n/8]|=1<<(n%8);
            stream.received++;stream.while_held+=held;
            const int64_t late=(now-first)/1000-(int64_t)n*stream_every;
            if(late>(int64_t)stream.latest)stream.latest=(unsigned)late;
        }
    }
    if(s>=0)close(s);
    stream.done=true;
    vTaskDelete(NULL);
}
void wifi_stream_start(const char *host,unsigned ms,unsigned every_ms,bool talk){
    stream_every=every_ms?every_ms:20;stream_talk=talk;
    stream_ms=ms/stream_every<STREAM_MAX?ms:(STREAM_MAX-1)*stream_every;
    stream=(struct stream_counts){.expected=stream_ms/stream_every};
    source=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons(5201)};
    if(!inet_aton(host,&source.sin_addr) ||
       xTaskCreatePinnedToCore(listen_stream,"stream",4096,NULL,6,NULL,0)!=pdPASS)stream.done=true;
}
void wifi_stream_read(struct stream_counts *o){*o=stream;}
