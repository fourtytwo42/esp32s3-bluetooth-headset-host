// SPDX-License-Identifier: AGPL-3.0-or-later
#include "wifi_link.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "ping/ping_sock.h"
#include "nvs.h"
#include "sdr_os.h"

#define SPACE "br_wifi"
enum { UP=1, FAILED=2 };
static EventGroupHandle_t events;
static volatile bool wanted,up;
static volatile unsigned drops;
static uint32_t gateway;
// Beacons are due whenever the access point's clock is a multiple of the interval.
enum { BEACON_US=102400 };
static volatile int beacon_phase=-1;
static uint8_t home[6];
static volatile unsigned beacons,quiet,first=BEACON_US,after,timed;
static volatile uint32_t heard_ms;

static void on_clock(void *arg){
    const int64_t tsf=esp_wifi_get_tsf_time(WIFI_IF_STA),now=esp_timer_get_time();
    beacon_phase=up && tsf>0?(int)(((tsf-now)%BEACON_US+BEACON_US)%BEACON_US):-1;
}
const uint8_t *wifi_link_home(void){return home;}
int wifi_link_beacon(int64_t us){
    const int phase=beacon_phase;
    return phase<0?-1:(int)((us+phase)%BEACON_US);
}
// Most access points put a vendor element, such as WMM, into each beacon.
static void on_beacon(void *arg,wifi_vendor_ie_type_t type,const uint8_t from[6],const vendor_ie_data_t *ie,int rssi){
    if(type!=WIFI_VND_IE_TYPE_BEACON || memcmp(from,home,6))return;
    const int64_t us=esp_timer_get_time();
    const uint32_t now=(uint32_t)(us/1000),since=now-heard_ms;
    const int late=wifi_link_beacon(us);
    if(since<50)return;                 // another element of the same beacon
    if(heard_ms && since>quiet)quiet=since;
    heard_ms=now;beacons++;
    if(late>=0 && late<20000){timed++;after+=late;if((unsigned)late<first)first=late;}
}

static void on_event(void *arg,esp_event_base_t base,int32_t id,void *data){
    if(base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED){
        if(up)drops++;
        up=false;
        if(wanted)esp_wifi_connect();
        else xEventGroupSetBits(events,FAILED);
    }else if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP){
        gateway=((ip_event_got_ip_t *)data)->ip_info.gw.addr;
        wifi_ap_record_t ap;
        if(esp_wifi_sta_get_ap_info(&ap)==ESP_OK)memcpy(home,ap.bssid,6);
        up=true;
        xEventGroupSetBits(events,UP);
    }
}
static bool load(nvs_handle_t h,int i,wifi_config_t *c){
    char key[12];
    size_t n=sizeof c->sta.ssid;
    char name[33],pass[65];
    memset(c,0,sizeof *c);
    snprintf(key,sizeof key,i?"ssid%d":"ssid",i);
    n=sizeof name;
    if(nvs_get_str(h,key,name,&n)!=ESP_OK || n<2)return false;
    snprintf(key,sizeof key,i?"password%d":"password",i);
    n=sizeof pass;
    if(nvs_get_str(h,key,pass,&n)!=ESP_OK)return false;
    memcpy(c->sta.ssid,name,strnlen(name,32));
    memcpy(c->sta.password,pass,strnlen(pass,64));
    memset(pass,0,sizeof pass);
    return true;
}
int wifi_link_save(const char *ssid,const char *password){
    nvs_handle_t h;
    size_t n=0;
    if(!*ssid || strlen(ssid)>32 || strlen(password)>64)return -EINVAL;
    if(nvs_open(SPACE,NVS_READWRITE,&h)!=ESP_OK)return -EIO;
    // Never replace a network that is already there.
    int rc=nvs_get_str(h,"ssid",NULL,&n)==ESP_ERR_NVS_NOT_FOUND?0:-EEXIST;
    if(!rc && (nvs_set_str(h,"ssid",ssid)!=ESP_OK || nvs_set_str(h,"password",password)!=ESP_OK ||
       nvs_commit(h)!=ESP_OK))rc=-EIO;
    nvs_close(h);
    return rc;
}
// Replaces the Wi-Fi library's writer of the Supported Rates element. esp_wifi_config_11b_rate() only covers
// what we send. An access point that loses frames to Bluetooth falls back to 1 Mbit/s, where a frame no
// longer fits between voice slots, and stays there. It cannot if we do not claim the 802.11b rates.
static bool no_11b;
uint8_t *ieee80211_add_rates(uint8_t *to,const uint8_t *rates,bool hash_to_element){
    unsigned n=0;
    for(unsigned i=0;i<rates[0] && i<8;i++){
        const uint8_t rate=rates[1+i]&0x7f;
        if(no_11b && (rate==2 || rate==4 || rate==11 || rate==22))continue;
        to[2+n++]=rates[1+i];
    }
    if(hash_to_element && n<8)to[2+n++]=0xfb;
    if(!n)return to;
    to[0]=1;to[1]=n;
    return to+2+n;
}
int wifi_link_start(unsigned options){
    no_11b=options&4;
    nvs_handle_t h;
    if(nvs_open(SPACE,NVS_READONLY,&h)!=ESP_OK)return -ENOENT;
    int rc=-ENOTCONN;
    events=xEventGroupCreate();
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable=0;      // leave the driver's own NVS records alone
    if(options&2)init.ampdu_rx_enable=init.ampdu_tx_enable=0;
    if(!events || esp_netif_init()!=ESP_OK || esp_event_loop_create_default()!=ESP_OK ||
       !esp_netif_create_default_wifi_sta() || esp_wifi_init(&init)!=ESP_OK ||
       esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK ||
       esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,on_event,NULL)!=ESP_OK ||
       esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,on_event,NULL)!=ESP_OK ||
       esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK ||
       esp_wifi_config_80211_tx_rate(WIFI_IF_STA,WIFI_PHY_RATE_24M)!=ESP_OK ||      // for wifi_hold.c
       ((options&1) && esp_wifi_config_11b_rate(WIFI_IF_STA,true)!=ESP_OK) || esp_wifi_start()!=ESP_OK ||
       esp_wifi_set_bandwidth(WIFI_IF_STA,WIFI_BW20)!=ESP_OK ||
       esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK){
        nvs_close(h);
        return -EIO;
    }
    for(int i=0;i<10 && rc;i++){
        wifi_config_t c;
        if(!load(h,i,&c))continue;
        xEventGroupClearBits(events,UP|FAILED);
        if(esp_wifi_set_config(WIFI_IF_STA,&c)==ESP_OK && esp_wifi_connect()==ESP_OK &&
           (xEventGroupWaitBits(events,UP|FAILED,pdFALSE,pdFALSE,pdMS_TO_TICKS(12000))&UP))rc=0;
        else esp_wifi_disconnect();
        memset(&c,0,sizeof c);
    }
    nvs_close(h);
    wanted=!rc;
    static esp_timer_handle_t clock_timer;
    if(wanted && !clock_timer){
        const esp_timer_create_args_t t={.callback=on_clock,.name="tsf"};
        if(esp_wifi_set_vendor_ie_cb(on_beacon,NULL)!=ESP_OK || esp_timer_create(&t,&clock_timer)!=ESP_OK ||
           esp_timer_start_periodic(clock_timer,500000)!=ESP_OK)return -EIO;
    }
    return rc;
}
uint32_t wifi_link_mhz(void){
    uint8_t first=0;
    wifi_second_chan_t second;
    if(esp_wifi_get_channel(&first,&second)!=ESP_OK || !first)return 0;
    return first==14?2484:2407+5*first;
}
bool wifi_link_up(void){return up;}
int wifi_link_rssi(void){
    int rssi=0;
    return esp_wifi_sta_get_rssi(&rssi)==ESP_OK?rssi:0;
}

static volatile int load_mode;
static volatile unsigned moved[2],sent,got,sum,longest;
static volatile unsigned echo_max;
static struct sockaddr_in peer;
static void ping_ok(esp_ping_handle_t h,void *arg){
    uint32_t ms=0;
    esp_ping_get_profile(h,ESP_PING_PROF_TIMEGAP,&ms,sizeof ms);
    sent++;got++;sum+=ms;
    if(ms>longest)longest=ms;
}
static void ping_lost(esp_ping_handle_t h,void *arg){sent++;}
// One connection per direction. The peer reads the first byte to choose.
static void stream(void *arg){
    static uint8_t space[2][1460];
    int up_dir=(int)(intptr_t)arg;
    for(;;){
        if(load_mode!=1+up_dir){vTaskDelay(pdMS_TO_TICKS(20));continue;}
        int s=socket(AF_INET,SOCK_STREAM,0);
        struct timeval wait={.tv_sec=1};
        if(s<0){vTaskDelay(pdMS_TO_TICKS(200));continue;}
        setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait);
        setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait);
        if(!connect(s,(struct sockaddr *)&peer,sizeof peer) && send(s,up_dir?"U":"D",1,0)==1){
            while(load_mode==1+up_dir){
                int n=up_dir?send(s,space[1],sizeof space[1],0):recv(s,space[0],sizeof space[0],0);
                if(n>0)moved[up_dir]+=n;
                else if(n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK))break;
            }
        }else vTaskDelay(pdMS_TO_TICKS(200));
        close(s);
    }
}
// 160 bytes every 20 ms. Each block starts with its send time.
static void echo(void *arg){
    static uint8_t out[160],in[160];
    for(;;){
        if(load_mode!=3){vTaskDelay(pdMS_TO_TICKS(20));continue;}
        int s=socket(AF_INET,SOCK_STREAM,0),one=1;
        unsigned have=0;
        struct timeval wait={.tv_sec=1};
        if(s<0){vTaskDelay(pdMS_TO_TICKS(200));continue;}
        setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);
        setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait);
        if(!connect(s,(struct sockaddr *)&peer,sizeof peer) && send(s,"E",1,0)==1){
            TickType_t last=xTaskGetTickCount();
            while(load_mode==3){
                uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
                memcpy(out,&now,4);
                int n=send(s,out,sizeof out,0);
                if(n!=sizeof out)break;
                moved[1]+=n;
                while((n=recv(s,in+have,sizeof in-have,MSG_DONTWAIT))>0){
                    moved[0]+=n;have+=n;
                    if(have==sizeof in){
                        uint32_t then;
                        memcpy(&then,in,4);
                        now=(uint32_t)(esp_timer_get_time()/1000)-then;
                        if(now>echo_max)echo_max=now;
                        have=0;
                    }
                }
                if(n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK))break;
                vTaskDelayUntil(&last,pdMS_TO_TICKS(20));
            }
        }else vTaskDelay(pdMS_TO_TICKS(200));
        close(s);
    }
}
// 24 kbit/s in 60 ms packets, the size of compressed speech. We ask for 3 s. The peer thinks for 1 s and
// answers for 6 s: five packets at once and then one every 60 ms. The microphone never stops, so that the
// user can interrupt. Packets are 180 bytes: kind, reply number, then our clock.
enum { CHAT_BYTES=180, CHAT_MS=60, CHAT_ASK=50, CHAT_REPLY=100, CHAT_THINK=1000, CHAT_PATIENCE=15000 };
static struct chat_counts chat_log;
static bool chat_take(int s,uint8_t *in,unsigned *have){
    int n=recv(s,in+*have,CHAT_BYTES-*have,MSG_DONTWAIT);
    if(n==0 || (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK))return false;
    if(n>0){moved[0]+=n;*have+=n;}
    return true;
}
static void chat(void *arg){
    static uint8_t out[CHAT_BYTES],in[CHAT_BYTES];
    for(;;){
        if(load_mode!=4){vTaskDelay(pdMS_TO_TICKS(20));continue;}
        int s=socket(AF_INET,SOCK_STREAM,0),one=1;
        struct timeval wait={.tv_sec=1};
        if(s<0){vTaskDelay(pdMS_TO_TICKS(200));continue;}
        setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);
        setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait);
        bool ok=!connect(s,(struct sockaddr *)&peer,sizeof peer) && send(s,"C",1,0)==1;
        unsigned have=0,said=0,got_n=0;
        uint32_t next=(uint32_t)(esp_timer_get_time()/1000),asked=0,first=0,need=0;
        while(ok && load_mode==4){
            const uint32_t now=(uint32_t)(esp_timer_get_time()/1000);
            if((int32_t)(now-next)>=0){
                next+=CHAT_MS;
                if(said<CHAT_ASK)said++;
                const bool last=said==CHAT_ASK && !asked;
                if(last){asked=now;first=need=got_n=0;}
                out[0]=last;                    // 1: the question is complete
                memcpy(out+4,&now,4);
                // A full queue means Wi-Fi is far behind. Then this packet is lost, not the connection.
                int n=send(s,out,sizeof out,MSG_DONTWAIT);
                if(n>0)moved[1]+=n;
                if(n>0 && n<(int)sizeof out)ok=send(s,out+n,sizeof out-n,0)==(int)sizeof out-n;
                else if(n<0 && last){asked=0;said--;}
                else if(n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK)ok=false;
            }
            for(int i=0;ok && i<8;i++){
                const unsigned before=have;
                ok=chat_take(s,in,&have);
                if(have<CHAT_BYTES){if(have==before)break;continue;}
                have=0;
                if(!asked)continue;
                const uint32_t t=(uint32_t)(esp_timer_get_time()/1000);
                const unsigned at=chat_log.turns<CHAT_TURNS?chat_log.turns:CHAT_TURNS-1;
                if(!got_n){
                    first=t;
                    chat_log.wait[at]=t-asked>CHAT_THINK?t-asked-CHAT_THINK:0;
                }
                const int32_t late=(int32_t)(t-first-got_n*CHAT_MS);
                if(late>(int32_t)need)need=late;
                if(++got_n==CHAT_REPLY){
                    chat_log.need[at]=need;chat_log.turns++;asked=0;said=0;
                }
            }
            if(asked && now-asked>CHAT_THINK+CHAT_REPLY*CHAT_MS+CHAT_PATIENCE){
                chat_log.missing+=CHAT_REPLY-got_n;ok=false;        // give up and connect again
            }
            vTaskDelay(1);
        }
        close(s);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
void wifi_chat_read(struct chat_counts *o){*o=chat_log;memset(&chat_log,0,sizeof chat_log);}
void wifi_load_mode(int mode){load_mode=mode;}
void wifi_load_start(const char *host){
    esp_ping_config_t c=ESP_PING_DEFAULT_CONFIG();
    c.count=ESP_PING_COUNT_INFINITE;
    c.interval_ms=50;
    c.timeout_ms=1000;
    c.interface=0;
    ip_addr_set_ip4_u32(&c.target_addr,gateway);
    esp_ping_callbacks_t cb={.on_ping_success=ping_ok,.on_ping_timeout=ping_lost};
    esp_ping_handle_t h;
    if(esp_ping_new_session(&c,&cb,&h)==ESP_OK)esp_ping_start(h);
    peer=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons(5201)};
    if(host && inet_aton(host,&peer.sin_addr)){
        xTaskCreatePinnedToCore(stream,"down",4096,(void *)0,5,NULL,0);
        xTaskCreatePinnedToCore(stream,"up",4096,(void *)1,5,NULL,0);
        xTaskCreatePinnedToCore(echo,"echo",4096,NULL,5,NULL,0);
        xTaskCreatePinnedToCore(chat,"chat",4096,NULL,5,NULL,0);
    }
}
void wifi_load_read(struct wifi_counts *o){
    static unsigned old[3];
    const uint32_t since=heard_ms?(uint32_t)(esp_timer_get_time()/1000)-heard_ms:0;
    *o=(struct wifi_counts){.drops=drops-old[0],.pings=sent,.replies=got,.ping_sum=sum,.ping_max=longest,
        .down=moved[0]-old[1],.up=moved[1]-old[2],.echo_max=echo_max,
        .beacons=beacons,.quiet=quiet>since?quiet:since,
        .first=timed?first:0,.mean=timed?after/timed:0};
    old[0]+=o->drops;old[1]+=o->down;old[2]+=o->up;
    sent=got=sum=longest=echo_max=beacons=quiet=after=timed=0;first=BEACON_US;
}
