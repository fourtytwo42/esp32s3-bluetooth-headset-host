// SPDX-License-Identifier: AGPL-3.0-or-later
// How an application uses br_headset.h. On the console:
//   wifi                  join the network saved with the lab's `wifiset`
//   load <address> <n>    traffic with tools/wifi_peer.py, as in the lab
//   connect, disconnect, status
//   echo | beep | mute    what the headset hears: itself, beeps, or nothing
//   talk <seconds>        connect, wait for the call, hang up after so long, and report
//   bench <address> [key]  call a test device until the next restart, not the saved headset
#include "sdkconfig.h"
#include "example.h"
#ifndef CONFIG_BR_HEADSET_LAB
#include "br_headset.h"
#include "br_headset_bench.h"
#include "lab_shell.h"
#include "wifi_link.h"
#include "sdr_os.h"
#include "nvs_flash.h"
#include <stdlib.h>
#include <string.h>
#define P sdr_console_printf
static enum { ECHO,BEEP,MUTE } volatile mode;
static volatile int loudest;

// Moves sound every 10 ms, as an application's audio task would.
static void sound(void *arg){
    static int16_t pcm[320];
    unsigned n=0;
    for(;;){
        struct br_headset_status s;
        br_headset_status(&s);
        const unsigned rate=s.rate?s.rate:8000,part=rate/50;
        const size_t got=br_headset_record(pcm,part);
        for(size_t i=0;i<got;i++)if(abs(pcm[i])>loudest)loudest=abs(pcm[i]);
        if(mode==ECHO)br_headset_play(pcm,got);
        else if(mode==BEEP){                    // 1 kHz, half of each second, quiet
            static const int8_t wave[8]={0,45,64,45,0,-45,-64,-45};
            for(unsigned i=0;i<part;i++)pcm[i]=(n+i)%rate<rate/2?16*wave[(n+i)/(rate/8000)%8]:0;
            n+=br_headset_play(pcm,part);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static void report(void){
    static const char *const states[]={"off","idle","connecting","talking","searching","pairing"};
    static const char *const ends[]={"none","us","peer","lost","silent","refused","unknown","wifi","radio","gone","paired","full"};
    struct br_headset_status s;
    br_headset_status(&s);
    P("BLOCK state=%s end=%s sent=%u confirmed=%u due=%u heard=%u missed=%u lost=%u codecs=%u rate=%u loudest=%d free=%u least=%u\n",states[s.state],ends[s.end],
      s.sent,s.confirmed,s.due,s.heard,s.play_missed,s.record_lost,s.codecs,s.rate,loudest,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    loudest=0;
}
static enum br_headset_state state(void){
    struct br_headset_status s;
    br_headset_status(&s);
    return s.state;
}
static void talk(unsigned seconds){
    const int64_t from=esp_timer_get_time();
    if(!br_headset_connect()){P("BLOCK busy\n");return;}
    while(state()==BR_HEADSET_CONNECTING)vTaskDelay(1);
    P("BLOCK open=%d after_ms=%u\n",state()==BR_HEADSET_TALKING,(unsigned)((esp_timer_get_time()-from)/1000));
    for(unsigned i=0;i<100*seconds && state()==BR_HEADSET_TALKING;i++)vTaskDelay(pdMS_TO_TICKS(10));
    const int64_t end=esp_timer_get_time();
    br_headset_disconnect();
    while(state()!=BR_HEADSET_IDLE)vTaskDelay(1);
    P("BLOCK closed after_ms=%u\n",(unsigned)((esp_timer_get_time()-end)/1000));
    report();
}
static void list(const char *what,const struct br_headset_device *d,unsigned n){
    P("BLOCK %s=%u\n",what,n);
    for(unsigned i=0;i<n;i++)P("BLOCK %s %u chosen=%d class=%06x name=%.31s\n",what,i,d[i].chosen,(unsigned)d[i].class_of_device,d[i].name);
}
// Numbers are places in the last list.
static bool manage(const char *what,unsigned at){
    struct br_headset_device d[8];
    const bool pair=!strcmp(what,"pair");
    const unsigned n=pair?br_headset_found(d,8):br_headset_saved(d,8);
    if(at>=n)return false;
    return pair?br_headset_pair(d[at].address):!strcmp(what,"use")?br_headset_use(d[at].address):br_headset_forget(d[at].address);
}
static bool run(char **w,int n){
    struct br_headset_device d[8];
    if(n==1 && !strcmp(w[0],"wifi"))P("BLOCK wifi rc=%d\n",wifi_link_start(3));
    else if(n==3 && !strcmp(w[0],"load")){wifi_load_start(w[1]);wifi_load_mode(atoi(w[2]));}
    else if(n==1 && !strcmp(w[0],"connect"))P("BLOCK connect=%d\n",br_headset_connect());
    else if(n==2 && !strcmp(w[0],"search"))P("BLOCK search=%d\n",br_headset_search(atoi(w[1])));
    else if(n==1 && !strcmp(w[0],"found"))list("found",d,br_headset_found(d,8));
    else if(n==1 && !strcmp(w[0],"saved"))list("saved",d,br_headset_saved(d,8));
    else if(n==2 && (!strcmp(w[0],"pair") || !strcmp(w[0],"use") || !strcmp(w[0],"forget")))P("BLOCK %s=%d\n",w[0],manage(w[0],atoi(w[1])));
    else if(n==1 && !strcmp(w[0],"disconnect"))br_headset_disconnect();
    else if(n==1 && !strcmp(w[0],"status"))report();
    else if(n==1 && !strcmp(w[0],"echo"))mode=ECHO;
    else if(n==1 && !strcmp(w[0],"beep"))mode=BEEP;
    else if(n==1 && !strcmp(w[0],"mute"))mode=MUTE;
    else if(n==2 && !strcmp(w[0],"wait"))vTaskDelay(pdMS_TO_TICKS(100*(unsigned)atoi(w[1])));
    else if(n==2 && !strcmp(w[0],"talk") && atoi(w[1])>0)talk(atoi(w[1]));
    else if((n==2 || n==3) && !strcmp(w[0],"bench"))P("BLOCK bench=%d\n",br_headset_bench(w[1],n==3?w[2]:NULL));
    else return false;
    return true;
}
void example_run(void){
    static const struct lab_shell shell={"Headset-example-1",run};
    if(nvs_flash_init()!=ESP_OK || !br_headset_start() || xTaskCreatePinnedToCore(sound,"app sound",3072,NULL,4,NULL,0)!=pdPASS)
        P("BLOCK not started\n");
    lab_shell_run(&shell);
}
#else
void example_run(void){}
#endif
