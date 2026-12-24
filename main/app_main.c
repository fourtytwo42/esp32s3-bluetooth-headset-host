// SPDX-License-Identifier: AGPL-3.0-or-later
// Dedicated ESP32-S3 test. Only explicit pair and repair commands may store an
// authenticated bond. Wi-Fi starts only on wifiprepare.
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "repeat_risk.h"
#include <stdint.h>
#include <stdbool.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_sdr/esp_sdr.h"
#include "esp_sdr/esp_sdr_share.h"
#include "wifi_link.h"
#include "wifi_turn.h"
#include "wifi_hold.h"
#include "esp_timer.h"
#include "sdr_os.h"
#include "bt_br/bt_bb.h"
#include "bt_br/bt_tx.h"
#include "scheduled_rx.h"
#include "central.h"
#include "link_setup.h"
#include "ssp.h"
#include "pair_stats.h"
#include "filtered_rx.h"
#include "edr_rx.h"
#include "esp_system.h"
#include "headset_sdp.h"
#include "headset_sco.h"
#include "sco_trace.h"
#include "channel_map.h"
#include "short_eir.h"
#include <strings.h>
#include <math.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lab_shell.h"

#define P sdr_console_printf
static uint16_t tx[32],rx[32];
static uint8_t id[68];
static bool ready,used,persist,resume,refresh;
static bool air;            // bench peer with a known bit pattern. Its key is never stored.
static int air_fixed;       // one transmit step for the whole run, or 0 to alternate
static bool voice,calltest,scotest;
#include "rx_gain.h"
static int gain=30;
static unsigned discovery_level;
// Only explicit SCO trials use these RF steps. PCM and HFP volume are unchanged.
// Start at the driver's cap. A headset can only ask for more in a control slot, about
// twice a second during voice, so a climb from a low step spends seconds in bit errors.
// It can still ask for less, down to SCO_RF_STEP_MIN.
enum { SCO_RF_STEP_MIN=3, SCO_RF_STEP_MAX=BT_TX_MAX_POWER_STEP };
static int sco_step=SCO_RF_STEP_MAX;
static int expected_step(void){return scotest || persist?sco_step:0;}
static bool select_sco_power(void){
    return !bt_tx_set_power(expected_step()) && bt_tx_get_power()==expected_step();
}
static struct bt_fhs audio;
static uint64_t observed;
static uint64_t wanted_peer;    // the address a search looks for
static bool linked;             // the last page reached a connection
// The peer's clock against the access point's, from an earlier call.
static bool clock_recalled,clock_heard;
static uint32_t page_answer;           // when the peer last answered a page, and on which of its 32 channels
static unsigned page_x;
static uint32_t clock_base;
static unsigned pace_on,pace_period;     // `pace`: ticks of paging in each period, once the first windows have passed
static bool page_map;           // record the answers to 15 s of paging, and never connect
static struct answer {uint32_t tick;uint8_t channel,level;} few_answers[24],*answers=few_answers;
static unsigned answer_n;
static bool sweep_only;         // page without using the clock a search found
static bool paged;
static void connect_trial(void);
static uint64_t addr48(const struct bt_fhs *f){
    return ((uint64_t)f->nap<<32)|((uint64_t)f->uap<<24)|f->lap;
}

extern int pairing_check(void);
static void wifi_report(const struct wifi_counts *n,unsigned ms){
    P(" ms=%u drops=%u up=%d rssi=%d ping=%u/%u avg=%u max=%u down_kbps=%u up_kbps=%u echo_max=%u beacons=%u quiet=%u first=%u mean=%u\n",
      ms,n->drops,wifi_link_up(),wifi_link_rssi(),n->replies,n->pings,
      n->replies?n->ping_sum/n->replies:0,n->ping_max,n->down*8/ms,n->up*8/ms,n->echo_max,n->beacons,n->quiet,n->first,n->mean);
}
// Counts are kept during timed work and printed afterwards.
static struct wifi_counts wifi_saved[2];
static unsigned wifi_ms[2];
static uint64_t wifi_from;
static struct chat_counts chat_saved,chat_search;
static struct rate_counts rates_saved;
static struct hold_counts hold_saved;
static void wifi_mark(int phase){
    if(!esp_sdr_share_active())return;
    struct wifi_counts n;
    wifi_load_read(&n);
    uint64_t now=sdr_cycles64();
    struct chat_counts talk;
    wifi_chat_read(&talk);
    wifi_rates_read(&rates_saved);wifi_hold_read(&hold_saved);
    if(phase==1)chat_saved=talk;
    if(phase==0)chat_search=talk;
    if(phase>=0){wifi_saved[phase]=n;wifi_ms[phase]=(unsigned)((now-wifi_from)/240000);}
    wifi_from=now;
}
static void rates_print(const struct rate_counts *r){
    P("RAW RATES frames=%u repeats=%u 1M=%u 2-11M=%u 6-12M=%u 18-54M=%u ht",r->frames,r->repeats,r->slow,r->old,r->low,r->high);
    for(int i=0;i<8;i++)P(" %u",r->ht[i]);
    P("\n");
}
static void hold_print(const struct hold_counts *h){
    P(" release=%u/%u us=%u/%u hold=%u/%u us=%u/%u refused=%u kept=%u full=%u\n",h->sent[0],h->failed[0],h->mean[0],h->longest[0],
      h->sent[1],h->failed[1],h->mean[1],h->longest[1],h->refused,h->kept,h->full);
}
static void wifi_print(void){
    if(wifi_ms[1]){rates_print(&rates_saved);P("RAW NOTICES");hold_print(&hold_saved);}
    static const char *const names[]={"search","link"};
    P("RAW MEMORY free=%u least=%u stack=%u\n",(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned)uxTaskGetStackHighWaterMark(NULL));
    if(wifi_ms[1]>5000 && wifi_saved[1].pings && !wifi_saved[1].replies)esp_wifi_statis_dump(WIFI_STATIS_ALL);
    for(int i=0;i<2;i++)if(wifi_ms[i]){P("RAW WIFI %s",names[i]);wifi_report(&wifi_saved[i],wifi_ms[i]);wifi_ms[i]=0;}
    if(chat_search.turns || chat_search.missing){
        P("RAW CHAT SEARCH replies=%u missing=%u need",chat_search.turns,chat_search.missing);
        for(unsigned i=0;i<chat_search.turns && i<CHAT_TURNS;i++)P(" %u",(unsigned)chat_search.need[i]);
        P("\n");
        memset(&chat_search,0,sizeof chat_search);
    }
    if(chat_saved.turns || chat_saved.missing){
        P("RAW CHAT replies=%u missing=%u wait",chat_saved.turns,chat_saved.missing);
        for(unsigned i=0;i<chat_saved.turns && i<CHAT_TURNS;i++)P(" %u",chat_saved.wait[i]);
        P(" need");
        for(unsigned i=0;i<chat_saved.turns && i<CHAT_TURNS;i++)P(" %u",chat_saved.need[i]);
        P("\n");
        chat_saved=(struct chat_counts){0};
    }
}
static int prepare(bool wifi,unsigned options) {
    if(pairing_check())return -9;
    if(wifi){
        int rc=wifi_link_start(options);
        P("RAW wifi rc=%d mhz=%u rssi=%d\n",rc,(unsigned)wifi_link_mhz(),wifi_link_rssi());
        if(rc || esp_sdr_share_begin(wifi_link_mhz()))return -8;
    }
    if(sdr_cycles_per_sec()!=240000000 || bt_id_packet(BT_LAP_GIAC,id)!=68)
        return -10;
    if(esp_sdr_init() || esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_MAX) || esp_sdr_rx_set_gain(gain) ||
       esp_sdr_set_freq(2402) || bt_tx_init() || bt_tx_set_power(0))return -11;
    esp_sdr_fastlock_reset();
    esp_sdr_fastlock_enable(1);
    esp_sdr_fastlock_set_settle(50);
    for(unsigned k=0;k<32;k++){
        tx[k]=2402+bt_hop_inquiry_scan(k<<12);
        rx[k]=2402+bt_hop_inquiry_response(k<<12,0);
        if(tx[k]>2480 || rx[k]>2480 || esp_sdr_set_freq(tx[k]) ||
           esp_sdr_set_freq(rx[k]))return -12;
    }
    struct bt_tx_report t={0};
    size_t cap=0;
    if((uintptr_t)esp_sdr_tx_loop_buf(0,&cap)!=0x3fcd0000 ||
       (uintptr_t)esp_sdr_tx_loop_buf(1,&cap)!=0 ||
       (uintptr_t)esp_sdr_tx_loop_buf(2,&cap)!=0)return -14;
    if(bt_tx_stage(id,68,tx[0],&t) || t.power_step || !t.air_cycles ||
       t.air_cycles>100*240 || tx[7]!=2402 || rx[7]!=2452)return -13;
    P("RAW staged samples=%u air_cycles=%u step=0\n",(unsigned)t.total_samples,(unsigned)t.air_cycles);
    if(wifi){
        // Learn every channel now. Later retunes only restore PLL registers.
        for(unsigned mhz=2402;mhz<=2480;mhz++)if(esp_sdr_set_freq(mhz))return -12;
        esp_sdr_fastlock_set_settle(18);
        esp_sdr_share_give();
    }
    return 0;
}

// Wi-Fi alone, then reception and transmission in slots that repeat every
// 3.75 ms as HV3 does. The last mode waits longer for Wi-Fi's own frame to end.
static void share_trial(const char *host){
    static const char *const names[]={"wifi","receive","exchange","shared"};
    enum { LEAD=230, PERIOD=3750 };
    uint8_t a[6],own[68];
    if(esp_read_mac(a,ESP_MAC_BT)!=ESP_OK)return;
    bt_id_packet((a[3]<<16)|(a[4]<<8)|a[5],own);    // our own address. Nobody answers it.
    wifi_load_start(host);
    sdr_sleep_ms(500);
    for(unsigned mode=0;mode<4;mode+=3)for(int way=0;way<4;way++){
        const unsigned lead=LEAD+(mode==3?ESP_SDR_SHARE_GUARD_US:0);
        unsigned slots=0,late=0,errors=0,strong=0,tune=0,give=0,level=0;
        struct wifi_counts n;
        wifi_load_mode(way);
        sdr_sleep_ms(300);
        wifi_load_read(&n);
        uint64_t begin=sdr_cycles64(),at=begin+5000*240;
        for(;sdr_cycles64()-begin<3000000ULL*240;at+=PERIOD*240){
            unsigned mhz=2402+(slots*37)%79;
            struct bt_tx_report t={0};
            slots++;
            if(!mode){while(sdr_cycles64()<at)sdr_sleep_ms(1);continue;}
            if(mode>1 && bt_tx_stage(own,68,mhz,&t)){errors++;continue;}
            while(sdr_cycles64()+lead*240<at){}
            esp_sdr_share_take();
            while(sdr_cycles64()+LEAD*240<at){}
            if(sdr_cycles64()+(LEAD-20)*240>at){late++;esp_sdr_share_give();continue;}
            uint64_t s=sdr_cycles64();
            int rc=mode>1?bt_tx_send((uint32_t)at,2402+(slots*23)%79,&t):esp_sdr_set_freq(mhz);
            if(rc || t.watchdog_fired)errors++;
            unsigned us=(unsigned)((sdr_cycles64()-s)/240);
            if(us>tune)tune=us;
            struct esp_sdr_rx_burst b;
            uint64_t armed=0;
            if(esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,8960,&b,at+569*240,650,&armed))errors++;
            else{
                if(armed>at+575*240)late++;
                unsigned m=br_magnitude(b.words,240);
                level+=m;strong+=m>60;
            }
            s=sdr_cycles64();
            esp_sdr_share_give();
            us=(unsigned)((sdr_cycles64()-s)/240);
            if(us>give)give=us;
        }
        unsigned ms=(unsigned)((sdr_cycles64()-begin)/240000);
        wifi_load_read(&n);
        P("RAW SHARE %s load=%d",names[mode],way);
        wifi_report(&n,ms);
        if(mode)P("RAW SHARE slots=%u late=%u errors=%u strong=%u level=%u tune_us=%u give_us=%u\n",
          slots,late,errors,strong,level/slots,tune,give);
    }
    wifi_load_mode(0);
}

static void hold_report(const char *name){
    struct hold_counts h;
    struct stream_counts s;
    wifi_hold_read(&h);wifi_stream_read(&s);
    P("RAW HOLD %s stream=%u/%u twice=%u held=%u latest_ms=%u",name,s.received,s.expected,s.twice,s.while_held,s.latest);
    hold_print(&h);
    struct rate_counts r;
    wifi_rates_read(&r);
    rates_print(&r);
}
// Does the access point keep frames when asked, and does that save them from Bluetooth?
static void hold_trial(const char *host,unsigned runs){
    enum { LEAD=230, PERIOD=3750, MS=6000 };
    static const char *const names[]={"alone","voice","hold/64","voice","hold/32","turn/32","hold/64","voice","hold/32","hold/16"};
    static const unsigned turn[]={0,0,64,0,32,32,64,0,32,16};       // skip one slot in so many
    uint8_t a[6],own[68];
    struct stream_counts s;
    if(esp_read_mac(a,ESP_MAC_BT)!=ESP_OK || !wifi_hold_start(wifi_link_home()) || !wifi_rates_start())return;
    bt_id_packet((a[3]<<16)|(a[4]<<8)|a[5],own);    // our own address. Nobody answers it.
    for(unsigned mode=0;mode<runs;mode++){
        struct hold_counts none;
        sdr_sleep_ms(20);            // let a notice of the last run out first
        wifi_hold_default(false);
        sdr_sleep_ms(200);
        wifi_hold_read(&none);
        struct rate_counts before;
        wifi_rates_read(&before);
        const bool hold=strstr(names[mode],"hold");
        wifi_hold_default(hold);
        wifi_stream_start(host,MS,20,true);
        uint64_t at=sdr_cycles64()+5000*240;
        for(unsigned slot=0;wifi_stream_read(&s),!s.done;slot++,at+=PERIOD*240){
            if(!mode){
                sdr_sleep_ms(20);
                continue;
            }
            struct bt_tx_report t={0};
            struct esp_sdr_rx_burst b;
            uint64_t armed=0;
            if(bt_tx_stage(own,68,2402+(slot*37)%79,&t))continue;
            while(sdr_cycles64()+(LEAD+ESP_SDR_SHARE_GUARD_US)*240<at){}
            esp_sdr_share_take();
            while(sdr_cycles64()+LEAD*240<at){}
            if(sdr_cycles64()+(LEAD-20)*240<=at &&
               !bt_tx_send((uint32_t)at,2402+(slot*23)%79,&t))
                esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,8960,&b,at+569*240,650,&armed);
            esp_sdr_share_give();
            if(!turn[mode] || slot%turn[mode]!=turn[mode]-1)continue;
            at+=PERIOD*240;             // a longer turn for Wi-Fi
            const uint64_t next=at+(PERIOD-LEAD-ESP_SDR_SHARE_GUARD_US)*240,now=sdr_cycles64();
            if(hold && next>now)wifi_hold_gap((unsigned)((next-now)/240),1500);
        }
        hold_report(names[mode]);
    }
    wifi_hold_default(false);
}

// One 68-bit inquiry per slot pair. Use the other half of the TX slot
// to retune. Each 40 ms sweep visits all 32 scan frequencies. The step
// between sweeps moves the time of a visit relative to periodic scanners.
// The averages of a capture, and room for a raw copy that turns into averages in place. A call with double packets
// makes no such copy, and keeps its transmit table there, behind the averages.
enum { FAST_WORDS=6480 };
static union {
    struct br_iq iq;
    struct { _Alignas(16) uint8_t before[offsetof(struct br_iq,i)]; uint32_t words[FAST_WORDS]; } raw;
} rx_memory;
#define rx_iq (rx_memory.iq)
#define fast_words (rx_memory.raw.words)
#define WIDE_TABLE (fast_words+(sizeof(struct br_iq)-offsetof(struct br_iq,i))/4)
_Static_assert(offsetof(struct br_iq,i)%16==0 && sizeof(struct br_iq)%16==0,"for the vector code");
_Static_assert(sizeof(struct br_iq)-offsetof(struct br_iq,i)+BT_TX_EDR_WORDS*4<=FAST_WORDS*4,"room for double packets");
// Run the plain decoder on the same captures and count what each one reads.
static bool compare_rx;
static struct {unsigned n,plain,filtered,both,us,peak;} rx_count[3];     // search, page, connected
enum {RX_SEARCH,RX_PAGE,RX_SETUP};
static bool read_reply(unsigned kind,const struct esp_sdr_rx_burst *b,const uint8_t *ac,unsigned n,
                       uint8_t *out,size_t capacity,unsigned *sample){
    const uint64_t begin=sdr_cycles64();
    const bool ok=br_channel_rx(b->words,b->count,20,ac,n,out,capacity,sample,&rx_iq);
    const unsigned us=(unsigned)((sdr_cycles64()-begin)/240);
    rx_count[kind].us+=us;
    if(us>rx_count[kind].peak)rx_count[kind].peak=us;
    return ok;
}
static void rx_report(void){
    static const char *const names[]={"search","page","setup"};
    for(unsigned i=0;i<3;i++)if(rx_count[i].n)
        P("RAW READ %s n=%u filtered=%u plain=%u both=%u avg_us=%u peak_us=%u\n",names[i],rx_count[i].n,rx_count[i].filtered,
          rx_count[i].plain,rx_count[i].both,rx_count[i].us/rx_count[i].n,rx_count[i].peak);
    memset(rx_count,0,sizeof rx_count);
}
static unsigned eir_late,eir_missed,eir_unheard,eir_header,eir_types[16];   // why names went unread
static bool eir(uint64_t when,uint8_t seed,const char *wanted) {
    uint8_t bits[400];
    char name[28];
    uint64_t armed=0;
    struct esp_sdr_rx_burst b;
    if(sdr_cycles64()>=when-10*240){eir_late++;return false;}
    if(esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,6752,&b,when-10*240,1400,&armed) ||
       armed>when){eir_missed++;return false;}
    if(!br_channel_rx(b.words,b.count,20,id,400,bits,sizeof(bits),NULL,&rx_iq)){eir_unheard++;return false;}
    struct bt_header h;
    bool ok=false;
    bt_decode_header(bits+72,seed,BT_DCI,&h,&ok,NULL);
    if(ok)eir_types[h.type&15]++;
    else eir_header++;
    return short_eir_name(bits,sizeof(bits),seed,name,sizeof(name)) && !strcasecmp(name,wanted);
}
enum {SEARCHES=6};
static void probe(uint32_t wanted_class,const char *wanted) {
    unsigned sent=0,late=0,captured=0,sync=0,valid=0,verified=0,peak=0,lag=0;
    uint8_t bits[366];
    int rc=0;
    esp_sdr_share_take();
    sdr_busy_wait_us(ESP_SDR_SHARE_GUARD_US);
    uint64_t start=sdr_cycles64();
    bool named=false;
    unsigned extended=0,audioHits=0;
    for(unsigned j=0;j<8192 && !(wanted_class?named:verified!=0);j++){
        if((wanted_class || refresh) && j && !(j%1024)){
            static const int gains[]={30,40,30,40,20,40,30,40};
            gain=gains[j/1024];
            if(esp_sdr_rx_set_gain(gain)){rc=-24;break;}
        }
        uint32_t turn=(uint32_t)(sdr_cycles64()/BR_INQUIRY_TURN_CYCLES)+1;
        if(esp_sdr_share_active() && br_inquiry_pause(turn)){
            esp_sdr_share_give();
            while(br_inquiry_pause(turn))turn++;
            while(sdr_cycles64()+(ESP_SDR_SHARE_GUARD_US+300)*240<(uint64_t)turn*BR_INQUIRY_TURN_CYCLES){}
            esp_sdr_share_take();
            sdr_busy_wait_us(ESP_SDR_SHARE_GUARD_US);
        }
        const unsigned x=br_inquiry_step(turn);
        struct bt_tx_report t={0};
        if(bt_tx_stage(id,68,tx[x],&t) || t.power_step!=expected_step() || t.air_cycles>100*240){rc=-20;break;}
        while(sdr_cycles64()<(uint64_t)turn*BR_INQUIRY_TURN_CYCLES){}
        uint64_t now=sdr_cycles64();
        if(now-start>=10240000ULL*240)break;
        rc=bt_tx_send(0,rx[x],&t);
        if(t.session_us>peak)peak=t.session_us;
        if(rc || t.watchdog_fired || t.session_over_limit || !t.t_front_off ||
           t.t_front_off<t.t_front_on || t.session_us>500){
            P("RAW stop send=%d watchdog=%d session=%u\n",rc,(int)t.watchdog_fired,(unsigned)t.session_us);
            rc=-21;break;
        }
        sent++;
        // Subtract modulo 2^32 so a CCOUNT wrap can't move the receive slot.
        const uint64_t target=t.t_end_done-(uint32_t)(t.t_end_done-t.target_cycle);
        unsigned us=(unsigned)((t.t_end_done-target)/240);
        if(us>lag)lag=us;
        if(us>=615){rc=-22;break;}
        struct esp_sdr_rx_burst b;
        uint64_t armed=0;
        rc=esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,6208,&b,target+615*240,650,&armed);
        if(rc)break;
        if(armed>target+625*240){late++;continue;}
        captured++;
        // Decoding can run past the next slot. Inquiry has no clock to keep, so that only delays it.
        struct bt_header h;
        struct bt_fhs f;
        uint8_t uap,seed;
        bool plain=compare_rx && br_scheduled_rx(b.words,b.count,20,id,366,bits,sizeof(bits)) &&
                   bt_decode_fhs(bits+72,294,&h,&f,&uap,&seed) && uap==BT_DCI;
        bool hit=read_reply(RX_SEARCH,&b,id,366,bits,sizeof(bits),NULL);
        bool good=hit && bt_decode_fhs(bits+72,294,&h,&f,&uap,&seed) && uap==BT_DCI;
        rx_count[RX_SEARCH].n++;rx_count[RX_SEARCH].plain+=plain;
        rx_count[RX_SEARCH].filtered+=good;rx_count[RX_SEARCH].both+=plain && good;
        if(!hit)continue;
        sync++;
        if(!good || h.lt_addr || f.lt_addr)continue;       // decode once: the name follows closely
        valid++;
        // The EIR capture reuses the FHS sample buffer.
        unsigned level=br_magnitude(b.words,20);
        if(refresh){
            if(addr48(&f)!=wanted_peer)continue;
            discovery_level=level;
            audio=f;
            observed=target+625*240;
            verified=1;
            break;
        }
        if(wanted_class && (f.class_of_device&0x1f00)==0x0400 && addr48(&f) &&
           (!bond_known() || addr48(&f)==bond_address())){
            audioHits++;
            if(f.eir){
                extended++;
                named=eir(target+1875*240,seed,wanted);
            }
            if(named || f.class_of_device==wanted_class){
                discovery_level=level;
                audio=f;
                observed=target+625*240;
                if(named)break;
            }
        }
    }
    P("RAW done rc=%d sent=%u captured=%u late=%u peak_us=%u ready_us=%u sync=%u valid=%u saved_match=%u\n",
        rc,sent,captured,late,peak,lag,sync,valid,verified);
    rx_report();
    if(wanted_class){
        P("RAW audio=%u extended=%u name_match=%d\n",audioHits,extended,named);
        P("RAW EIR late=%u missed=%u unheard=%u header=%u types",eir_late,eir_missed,eir_unheard,eir_header);
        for(unsigned i=0;i<16;i++)if(eir_types[i])P(" %u:%u",i,eir_types[i]);
        P("\n");
    }
    if(observed && ((refresh && addr48(&audio)==wanted_peer) ||
       (named && audio.class_of_device==wanted_class)) && !rc && !paged){
        paged=true;
        connect_trial();
    }
}

// Only the voice diagnostics can request a bounded encrypted synchronous test.
static bool max_trial,hv2_trial,long_trial,talk_trial,mix_trial;
#ifdef BRLAB_VOICE_CLIP
extern const uint8_t clip_start[] asm("_binary_voice_clip_raw_start");
extern const uint8_t clip_end[] asm("_binary_voice_clip_raw_end");
#endif
static struct sco_trace trace;
static struct channel_map channels;
// Compare receive filter settings within one call, 64 voice frames at a time.
// 63 is the narrowest and the default. A wide filter lets transmitters on far channels in.
static bool lpf_trial;
static bool lpf_wide;           // connect with the widest filter, then narrow it for voice
static const uint8_t lpf_codes[]={0,8,16,24,32,48,63};
enum { LPF_CODES=sizeof lpf_codes };
// The same for the receive gain.
static bool gain_trial;
// How often does the headset hear us? It answers a POLL only then, but sends its voice frames
// regardless. Two voice frames, then a POLL, at three transmit steps up to the cap.
static bool hear_trial;
static unsigned esco_shift;      // `shift 2`: leave the agreed slot on purpose, to see what that does
static bool esco_once;          // `once`: acknowledged, but never sent again, for comparison
static uint8_t esco_window=ESCO_WINDOW;    // slots to ask for
static bool esco_trial;         // `esco`: use EV3 frames, which carry a CRC and are acknowledged
enum { HEAR_STEPS=3 };
static const uint8_t hear_steps[HEAR_STEPS]={SCO_RF_STEP_MAX,SCO_RF_STEP_MAX-2,SCO_RF_STEP_MAX-4};
static struct {uint16_t polls,answers,frames,replies;} (*hear)[79];
static bool gain_fixed;          // `fixgain`: keep the setup gain for the whole call
static const uint8_t gain_codes[LPF_CODES]={40,44,48,52,56,60,64};
static struct {unsigned n,valid,clean,wrong,busy,head,idle,weak,kept,missed;} lpf_stats[LPF_CODES];
static struct echo echo;            // holds speech: echo_wipe() before the command returns
static void echo_wipe(void){
    for(unsigned i=0;i<ECHO_BLOCKS;i++)if(echo.block[i]){
        ssp_clear(echo.block[i],sizeof *echo.block[i]);free(echo.block[i]);
    }
    ssp_clear(&echo,sizeof echo);
}
static bool echo_begin(void){
    // Wi-Fi leaves no single free block of 32 KB.
    for(unsigned i=0;i<ECHO_BLOCKS;i++)if(!(echo.block[i]=malloc(sizeof *echo.block[i]))){echo_wipe();return false;}
    return echo.ready=true;
}
// The bench peer gets known bits, unless the trial sends CVSD audio.
static bool pattern;             // `pattern`: send the known bits of air_pattern.h in a headset call too
static bool lost_first;          // `lostfirst`: act as if the first page answer led nowhere
static bool lost_id;             // `lostid`: act as if every answer to our FHS were lost
static bool brief;               // `brief`: end the call after 6 s of audio
static unsigned minutes;         // `minutes`: or after this many
static int fixed_step=-1;        // `step`: transmit at this step whatever the peer asks
static struct wifi_turn turns;   // `turns`: leave out a voice frame now and then for Wi-Fi
static bool turn_hold;           // and have the access point keep its frames until then
static unsigned talk_frames(void){return minutes?minutes*16000:brief?1600:TALK_FRAMES;}
static bool air_raw(void){return (air || pattern) && !mix_trial && !echo.ready;}
static void trace_window(struct sco_event *e,const uint32_t *iq,unsigned words){
    uint16_t bin[112];
    unsigned n=words/128,quiet=65535;
    if(n>112)n=112;
    for(unsigned i=0;i<n;i++){
        unsigned sum=0;
        for(unsigned j=0;j<8;j++){
            uint32_t v=iq[i*128+j*16+5];
            int x=bt_rx_word_i(v),y=bt_rx_word_q(v);
            sum+=(x<0?-x:x)+(y<0?-y:y);
        }
        bin[i]=sum/8;
        if(bin[i]<quiet)quiet=bin[i];
    }
    sco_edges(bin,n,2*quiet+6,&e->begin,&e->end);
}
// A transmitter much stronger than the headset: when it starts and stops in this
// window, and how far from the tuned channel it is. usual is 16 times the headset's level.
__attribute__((optimize("O2"))) static void trace_strong(struct sco_event *e,const uint32_t *iq,unsigned words,unsigned usual){
    uint16_t bin[70];
    if(words<sizeof bin/sizeof *bin*128 || !usual)return;
    for(unsigned i=0;i<70;i++){
        unsigned sum=0;
        for(unsigned j=0;j<8;j+=2){
            const uint32_t v=iq[i*128+j*16+5];
            const int x=bt_rx_word_i(v),y=bt_rx_word_q(v);
            sum+=(x<0?-x:x)+(y<0?-y:y);
        }
        bin[i]=sum/4;
    }
    sco_edges(bin,70,usual*5/32,&e->begin,&e->end);
    if(e->end<=e->begin+2)return;
    // Mean phase step at 16 MS/s, over the middle of the burst.
    int64_t re=0,im=0;
    const uint32_t *p=iq+(e->begin+1)*128;
    for(unsigned n=1;n<128;n++){
        const int a=bt_rx_word_i(p[n-1]),b=bt_rx_word_q(p[n-1]),c=bt_rx_word_i(p[n]),d=bt_rx_word_q(p[n]);
        re+=a*c+b*d;im+=a*d-b*c;
    }
    e->offset=(int8_t)(atan2f((float)im,(float)re)*(160/6.2831853f));
}
// Printed after the radio stops. Raw rows can expose the hop sequence, so
// keep the complete console output private. The tables are safe to publish.
// The log takes 32 KB. `echo` needs that memory itself, and its call goes without.
static void trace_begin(void){
    if(trace.event || echo.ready)return;
    for(unsigned n=SCO_TRACE_MAX;n>=400 && !trace.event;n-=200)
        if((trace.event=malloc(n*sizeof *trace.event)))trace.room=n;
}
static void print_trace(unsigned anchor){
    if(!trace.count)return;
    static const unsigned cut[]={0,320,640,960,1280,SCO_TRACE_MAX};
    P("RAW TRACE events=%u dropped=%u anchor=%u\n",trace.count,trace.dropped,anchor);
    for(unsigned b=0;b<5;b++){
        struct sco_cell c[3][6];
        // Cut by outgoing voice frames, so control polls don't move a block.
        unsigned voice=0,from=trace.count,to=trace.count;
        for(unsigned i=0;i<trace.count;i++){
            if(voice>=cut[b] && from==trace.count)from=i;
            if(voice>=cut[b+1]){to=i;break;}
            voice+=trace.event[i].kind==SCO_EV_VOICE;
        }
        sco_tabulate(&trace,from,to,c);
        for(unsigned k=0;k<3;k++)for(unsigned s=0;s<6;s++)if(c[k][s].n)
            P("RAW TAB from=%u kind=%u slot=%u n=%u sync=%u valid=%u voice=%u null=%u ack=%u long=%u dark=%u\n",
              cut[b],k,s,c[k][s].n,c[k][s].sync,c[k][s].valid,c[k][s].voice,c[k][s].null,c[k][s].ack,c[k][s].lengthy,c[k][s].dark);
    }
    for(unsigned i=0;i<trace.count;i++){
        const struct sco_event *e=&trace.event[i];
        P("T %u %u %u %u %u %x %u %u %u %u %u %u %u %u %d\n",(unsigned)e->tick,e->sample,e->channel,e->slot,
          e->kind,e->flags,e->type,e->lt,e->head,e->tail,e->noise,e->begin,e->end,e->weak,e->offset);
        if(i%64==63)sdr_sleep_ms(20);
    }
}
// Wi-Fi on the other core sometimes delays transmit setup. Start earlier then.
static unsigned tx_lead(unsigned alone){ return alone+(esp_sdr_share_active()?200:0); }
// Setup ran past the start time and nothing went out. The transmitter is off again.
static bool tx_skipped(int rc,const struct bt_tx_report *t){
    return rc==-ETIME && t->rc_fire==-ETIME && !t->rc_end && !t->watchdog_fired &&
           !t->session_over_limit && t->t_front_off>=t->t_front_on;
}
// An eSCO frame staged a second time, waiting for its slot in the retransmission window.
enum {AGAIN_LOG=400};
struct esco_again {
    uint64_t at,from;                   // slot, and when Wi-Fi was told to stop
    uint32_t freq;
    unsigned frame,sent,late;
    bool held;                          // the radio was not handed back
    uint16_t log[AGAIN_LOG];            // frames sent twice, to compare with what the peer received
};
static int esco_send(struct esco_again *a){
    const uint64_t slot=a->at,now=sdr_cycles64();
    struct bt_tx_report t={0};
    int rc=-ETIME;
    uint64_t begin=slot-tx_lead(180)*240;
    const uint64_t clear=a->from+(esp_sdr_share_active()?ESP_SDR_SHARE_GUARD_US:0)*240;
    if(clear>begin)begin=clear;
    a->at=0;a->held=esp_sdr_share_active();
    if(now<slot && begin+110*240<slot){
        while(sdr_cycles64()<begin){}
        if(sdr_cycles64()+110*240<slot)rc=bt_tx_send((uint32_t)slot,a->freq,&t);
    }
    if(!rc){
        if(a->sent<AGAIN_LOG)a->log[a->sent]=(uint16_t)a->frame;
        a->sent++;
        return t.watchdog_fired || t.session_over_limit?-57:0;
    }
    if(rc!=-ETIME || (t.t_begin_start && !tx_skipped(rc,&t)))return -58;
    a->late++;
    return 0;
}
// A peer with a window of two slots takes a repeat only 1.25 ms after the frame, 240 us after its own reply ends.
// That is too soon to read the reply first. So send every frame twice while there is sound, and read the reply,
// copied out of the radio's memory, while the second one is on the air.
// Times in us from the start of the capture, 16 samples each. If Wi-Fi delays that, it is shorter by as much.
enum { FAST_FROM=45, FAST_COUNT=FAST_FROM*16+FAST_WORDS, FAST_USUAL=57, FAST_SIDE=8, FAST_DELAY=40, FAST_SLIP=14 };
// `late N`: every Nth voice frame leaves its reserved slots empty and goes out in the retransmission window,
// 1.25 ms later. No sound is lost, and Wi-Fi gets over 3 ms in one piece instead of 2.
static unsigned late_every,late_close=1000;     // the access point is told to stop this many us before the gap ends
struct next_frame { struct sco_stats *stats; const struct acl_security *sec; uint32_t clk; uint8_t uap; };
static void next_prepare(void *arg){ struct next_frame *n=arg; sco_prepare(n->stats,n->sec,n->uap,n->clk); }
static struct repeat_risk risk;
struct wide_next { const struct sco_stats *stats; const struct acl_security *sec; uint32_t clk; uint8_t uap,*bits; bool ready; };
// A first reply without a header, still to be read from the samples in rx_iq. There is time for that while the
// second packet is on the air.
enum { REDO_NEEDS=570 };        // us from the decision to the start of the second exchange
struct wide_look { struct wide_wait *to; const uint8_t *key; int match; uint8_t uap; bool due; };
static void wide_read_late(void *arg);
static void wide_prepare(void *arg){ struct wide_next *n=arg; n->ready=wide_repeat(n->stats,n->sec,n->uap,n->clk,n->bits); }
static bool wide_trial;         // `double`: two frames of sound in one packet at 2 Mbit/s, if the headset can
static unsigned wide_close=1000;
static struct edr_filter wide_filter;
static struct { unsigned n,found,good,rescued,again,again_acked,again_heard,mic_lost,slow,decided,decided_peak,stage_us,weak,prep_us,read_us,offset[5]; int turn; } wide_log;
static bool edges_trial;        // `edges`: abrupt beeps, then faded ones
static bool second_trial;       // `second`: beeps that depend on the second copy
static bool repeat_all;         // `always`: every frame twice, even while Wi-Fi shares the radio
static struct {
    const uint8_t *ac;
    uint8_t *reply;
    size_t capacity;
    unsigned from,first,count,sample,head,tail;
    bool done,average,hit;
    struct br_read read;
    unsigned prep_n,prep_us,prep_peak,want,off,ends[5],delays[5],waits[5];
    unsigned sent,late,unready,slow,copied,staged,begun;        // the last three are the longest, in us from the frame
} fast;
extern void bt_tx_copy_symbols(uint32_t *to,const uint32_t **symbols,unsigned count);
static void fast_copy(const uint32_t *words,unsigned from){
    const uint32_t *symbols[FAST_WORDS/40];
    for(unsigned i=0;i<FAST_WORDS/40;i++)symbols[i]=words+from+i*40;
    bt_tx_copy_symbols(fast_words,symbols,FAST_WORDS/40);
}
// Runs while the first frame is on the air.
struct fast_frame { const struct sco_stats *stats; const struct acl_security *sec; uint32_t lap,clk; uint8_t uap,*bits; bool ready; };
static void fast_prepare(void *arg){
    struct fast_frame *f=arg;
    const uint64_t begin=sdr_cycles64();
    f->ready=esco_repeat(f->stats,f->sec,f->lap,f->uap,f->clk,true,f->bits) && !bt_tx_prepare(f->bits,382);
    const unsigned us=(unsigned)((sdr_cycles64()-begin)/240);
    fast.prep_n++;fast.prep_us+=us;if(us>fast.prep_peak)fast.prep_peak=us;
}
static void fast_read(void *arg){
    (void)arg;
    fast.head=br_magnitude(fast_words-fast.from,72);fast.tail=br_magnitude(fast_words-fast.from,260);  // before the averages replace it
    fast.average=br_average(fast_words+fast.first*16-fast.from,fast.count-fast.first*16,4*(2*FAST_SIDE+382)+4,&rx_iq);
    fast.hit=fast.average && br_filtered_rx(&rx_iq,2*FAST_SIDE,fast.ac,382,fast.reply,fast.capacity,&fast.sample,&fast.read);
    fast.done=true;
}
static void wide_read_late(void *arg){
    struct wide_look *l=arg;
    if(!l->due)return;
    l->due=false;
    l->to->any=edr_rx(&wide_filter,&rx_iq,l->match,l->to->bits,WIDE_BITS,l->to->doubt,NULL);
    l->to->good=l->to->any && wide_open(l->key,l->uap,l->to->bits);
}
// Incoming sound goes to the core that runs Wi-Fi. This one only has time for the radio.
enum { SOUND_QUEUE=32 };
static struct {
    struct sco_sound frame[SOUND_QUEUE];
    atomic_uint in,out;
    atomic_bool stop;
    unsigned dropped,deepest;
    struct sco_stats *stats;
    TaskHandle_t task,owner;
} sound;
static void sound_task(void *arg){
    (void)arg;
    for(;;){
        const unsigned at=atomic_load(&sound.out);
        if(at!=atomic_load(&sound.in)){
            struct sco_sound *f=&sound.frame[at%SOUND_QUEUE];
            sco_decode(sound.stats,f);
            ssp_clear(f,sizeof *f);
            atomic_store(&sound.out,at+1);
        }else if(atomic_load(&sound.stop))break;
        else ulTaskNotifyTake(pdTRUE,1);
    }
    xTaskNotifyGive(sound.owner);
    vTaskDelete(NULL);
}
static void sound_post(const struct sco_sound *f){
    const unsigned at=atomic_load(&sound.in),depth=at-atomic_load(&sound.out);
    if(depth>=SOUND_QUEUE){sound.dropped++;return;}
    if(depth>sound.deepest)sound.deepest=depth;
    sound.frame[at%SOUND_QUEUE]=*f;
    atomic_store(&sound.in,at+1);
}
static bool sound_start(struct sco_stats *stats){
    memset(&sound,0,sizeof sound);
    sound.stats=stats;sound.owner=xTaskGetCurrentTaskHandle();
    if(xTaskCreatePinnedToCore(sound_task,"sound",4096,NULL,6,&sound.task,0)!=pdPASS)return false;
    stats->post=sound_post;
    return true;
}
static void sound_stop(struct sco_stats *stats){
    if(!stats->post)return;
    atomic_store(&sound.stop,true);
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    stats->post=NULL;
    ssp_clear(sound.frame,sizeof sound.frame);
}
static void cadence(const struct br_central *c,uint64_t start,const uint8_t *ac) {
    unsigned sent=0,ok=0,miss=0,worst=0,firstData=0,detach=0,peak=0;
    const uint32_t addr=((c->local.uap&15u)<<24)|c->local.lap;
    int rc=0;
    wifi_mark(0);
    bool done=false;
    uint8_t bits[400],reply[382],data[27];
    struct lm_setup lm;
    lm_start(&lm,c->remote_features[7]&128,c->remote_seq);
    lm.raw_voice=air_raw();
    bool wide=wide_trial && esco_trial && talk_trial && (c->remote_features[5]&32);
    const bool wide_asked=wide;
    memset(&wide_log,0,sizeof wide_log);
    static struct wide_wait wide_first;
    memset(&wide_first,0,sizeof wide_first);
    static uint8_t wide_twice[WIDE_BITS],wide_key[WIDE_BITS];
    uint64_t redo_from=0;
    struct wide_look look={.to=&wide_first,.key=wide_key,.uap=c->local.uap};
    bool redo_due=false,redo_ready=false,map_due=false,map_change=false;
    uint8_t map_next[10];
    static uint8_t wide_out[WIDE_BITS],wide_in[WIDE_BITS],wide_doubt[WIDE_BYTES+2];
    lm.power=expected_step();
    lm.power_min=lm.power_max=lm.power;
    if(scotest || persist){lm.power_min=SCO_RF_STEP_MIN;lm.power_max=SCO_RF_STEP_MAX;}
    if(fixed_step>=0)lm.power_min=lm.power_max=lm.power;
    struct { uint16_t frame; uint8_t step; } steps[24];      // when a headset moved the power
    unsigned step_n=0;
    struct ssp *s=pairing_session();
    s->local_auth=persist?2:0;
    struct br_proof *proof=auth_session();
    struct acl_security *sec=&lm.security;
    memcpy(sec->random,proof->enc_random,16);
    unsigned secure_rx=0,secure_bad=0,secure_tx=0;
    struct sdp_client sd={0};
    struct sco_stats stats_sco={0};
    struct br_window windows[4]={0};
    unsigned voice_types[16]={0},voice_start=0,pre_voice=0,voice_ack=0;
    bool ack_slot=false;
    struct esco_polls places={0};
    unsigned poll_place=ESCO_PLACES;
    unsigned acl_checks=0,acl_returns=0,voice_miss=0;
    unsigned listen_hits[3]={0},listen_voice[3]={0},control_phase=0;
    bool echo_sent=false;
    unsigned acl_acks=0,post_data=0,remove_wait=0,remove_ack=0;
    unsigned ev_polls=0,ev_poll_rx=0,ev_packets=0,ev_bad=0,first_ev=0;
    bool ev=(!scotest || esco_trial) && (c->remote_features[3]&128)!=0;
    unsigned anchor=0,off_slot=0,shift=0,last_poll=0,polls_in_sound=0,late_tx=0,late_begin=0,late_entry=0,late_sound=0,late_redo=0,late_voice=0,late_run=0,slowest_begin=0;
    bool afh_peer=(c->remote_features[4]&8)!=0,afh_ack=false,adapted=false;
    unsigned switch_tick=0,adapted_tx=0,adapted_rx=0;
    struct channel_plan plan={0};
    enum {MAPS=16};
    struct { unsigned frame,percent; bool voice; uint8_t map[10]; } maps[MAPS];
    unsigned map_n=0,map_split=0,heard_n=0;
    uint8_t heard[40];      // percent of voice replies in each window
    channel_start(&channels);
    if(wide_asked)channels.every=CHANNEL_WINDOW/2;
    unsigned scan_n=0,scan_busy=0,scan_used=79;     // heard while connecting, before the first map
    unsigned sco_init=0,accepted_tick=0,first_tick=0,last_tick=0,gaps=0;
    unsigned ack_tx=0,ack_rx=0,first_ack=0,longest=0,run=0;
    unsigned first_null=0,first_other=0,first_empty=0;
    unsigned data_llid[4]={0},first_control=0,first_cid=0;
    unsigned voice_mask=hv2_trial?0x18:0x28;
    bool can_voice=voice && (resume || air || (persist && scotest && bond_known())) &&
                   (ev || (c->remote_features[1]&voice_mask)==voice_mask) && (c->remote_features[2]&1);
    stats_sco.hv2=hv2_trial;
    stats_sco.talk=talk_trial;
    stats_sco.second=second_trial;
    stats_sco.edges=edges_trial;
    stats_sco.mix=mix_trial;
    stats_sco.air=air_raw();     // after `mix` or `echo`, send real CVSD audio
    stats_sco.echo=echo.ready?&echo:NULL;
    if(talk_trial && !sound_start(&stats_sco))P("RAW sound task failed\n");
#ifdef BRLAB_VOICE_CLIP
    stats_sco.clip=(const int16_t *)clip_start;
    stats_sco.clip_length=(size_t)(clip_end-clip_start)/2;
#endif
    unsigned voice_type=hv2_trial || wide?6:7;
    unsigned voice_refused=0,voice_again=0;     // see voice_refuse
    const bool can_sco=(c->remote_features[1]&voice_mask)==voice_mask;
    lm.extended_voice=stats_sco.ev=can_voice && ev;
    sd.assistant=can_voice && !calltest;
    sd.local_call=can_voice && calltest;
    unsigned call_events=0;
    unsigned call_ready=0,previous_gain=0,volume_step=0;
    unsigned ctrl_n[4]={0},ctrl_ok[4]={0};
    bool announced=false;
    unsigned finish_polls=0;
    unsigned connected=0,bad=0,empty=0,unmatched=0,peak_loss=0;
    unsigned parks=0,slowest=0,least=3750,loss_at=0;
    unsigned arm_counts[2]={0},arm_good[2]={0},late_capture=0,other_header=0;
    // Fades of 45 ms are routine on this radio, and a weak headset can stay silent much longer.
    // Hang up after 6 s without a reply. The specification default for link supervision is 20 s.
    // Working calls opened their voice link within about 700 exchanges. Setup polls every 15 ms.
    enum { MAX_ROUNDS=10000, LINK_LOSS=1600, LOSS_TICKS=6*3200, SETUP_ROUNDS=3000, CODEC_POLLS=600 };
    uint32_t heard_tick=c->elapsed;
    unsigned block_loss[(MAX_ROUNDS+31)/32]={0};
    const unsigned limit=can_voice?(long_trial?MAX_ROUNDS+minutes*16000:max_trial?1952:scotest?1280:1024):384;
    int32_t extra=0;
    unsigned reached[18]={0};
    struct pair_stats stats={0};
    unsigned late_by[5]={0},late_read=0;
    int32_t reply_at=0;             // where voice replies start after our slot, in cycles
    int reply_ratio=0;              // and the peer's frequency offset, as mean/swing in 1/256
    unsigned repaired=0,repair_us=0,repair_peak=0,predicted[2][9]={{0}};
    unsigned unfit=0;               // headers that passed their check but cannot be right
    unsigned filtered=0,filter_us=0,filter_peak=0,delayed=0,too_late=0,astray=0;
    int start_min=0,start_max=0;
    int call_gain=gain;
    unsigned gain_wait=0,gain_changes=0;
    // Where the time went before a transmission that left late, in us after the previous one.
    struct {uint16_t frame,armed,captured,next,ready,begin;} late_at[24];
    bool hear_gap=false;
    risk_init(&risk);
    trace_begin();
    bool slid=false,radio_kept=false;           // the last frame went out late, and Wi-Fi did not get the radio since
    unsigned late_last=0,late_planned=0,late_forced=0,late_acked=0,late_heard=0,after_late=0,late_spare=9999;
    unsigned risk_lost=0,risk_hit=0,copies[3][4]={0},fast_before=0;
    unsigned esco_n=0,esco_acked=0,esco_nacked=0,again_peak=0,again_first=0;
    static struct esco_again again;
    memset(&again,0,sizeof again);
    static uint8_t again_bits[400];         // the repeat, prepared while waiting to send the first
    uint32_t again_clk=0;
    enum {STAGES=6};
    uint32_t stage_us[STAGES]={0},stage_peak[STAGES]={0};      // where a repeated exchange spends its time
    unsigned stage_n=0;
    #define STAGE(i) do{const uint32_t v=(uint32_t)((sdr_cycles64()-mark_at)/240);stage_us[i]+=v;if(v>stage_peak[i])stage_peak[i]=v;}while(0)
    bool again_ready=false;
    unsigned late_n=0,pace_n=0,pace_ready=0,pace_next=0,pace_peak=0;     // the same for all voice frames
    // Where the time before a second exchange goes, in us after the first one began.
    unsigned redo_us[8]={0},redo_n=0;bool redo_mark=false;
#define REDO(i) do{if(redo_mark)redo_us[i]+=(unsigned)((sdr_cycles64()-mark_at)/240);}while(0)
    uint64_t mark_at=0,mark_armed=0,mark_captured=0,mark_next=0;
    unsigned usual=0,weak_n[10]={0},weak_found[10]={0},weak_clean[10]={0},weak_bits[10]={0};
    bool was_parked=false;
    for(unsigned k=1;k<=limit+33;k++){
        mark_next=sdr_cycles64();REDO(1);
        // While waiting for the peer's SSP work, use a 15 ms interval.
        // Leave the next exchange fast whenever a control reply is queued.
        if(k>1 && s->phase>SSP_IDLE && lm.delivered && !lm.length && !done &&
           !lm.sco_pending && !lm.sco_active && (!sd.started || !sd.pending))extra+=36;
        bool observe=false;
        unsigned offset=0,slide=0;
        bool redo=false;            // the second exchange for a double packet
        // Verify control after LMP_ACCEPTED. If early EV3 attempts
        // fail, sample all three return phases without transmitting.
        if(lm.sco_active && !done){
            if(!voice_start)voice_start=k;
            if(!esco_trial)shift=long_trial && !talk_trial?sco_sweep(stats_sco.sent):0;
            else shift=esco_shift;
            // Use a single POLL to ACK SCO setup before the first HV3.
            // The separate eSCO diagnostic still probes return phases.
            unsigned pos=k-voice_start;
            if(max_trial && lm.delivered && !lm.length && !lm.removing && !sd.failed){
                if(!volume_step && stats_sco.sent>=80 && stats_sco.sent<300 &&
                   sec->phase==ENC_VERIFIED && rf_speaker(&sd,15)){
                    previous_gain=sd.rf.ag.speaker;
                    volume_step=1;
                }else if(volume_step==1 && stats_sco.sent>=540 && sec->phase==ENC_VERIFIED &&
                         rf_speaker(&sd,previous_gain))volume_step=2;
            }
            // HV3 has no payload acknowledgement. Keep a responsive SCO
            // link alive for the two quiet bursts even if it returns NULL.
            bool no_audio=!stats_sco.received && !voice_ack && (ev || !scotest || voice_types[0]<16);
            if((!air && (sd.rf.ag.hangup || sd.failed || sd.rf.ag.stage!=AG_READY)) ||
               stats_sco.sent>=(talk_trial?(stats_sco.received?stats_sco.first_rx+talk_frames():TALK_WAIT):
                               long_trial?SCO_LONG_FRAMES:640) || (!long_trial && stats_sco.sent>=96 && no_audio))lm.removing=true;
            bool probe=!esco_trial && !lm.removing && lm.extended_voice && !stats_sco.short_ev && pos>=48 && pos<144 &&
                       !stats_sco.received && !voice_ack;
            observe=probe && (pos%4!=0);
            bool poll=probe?!observe:(pos<(scotest?1u:16u) || voice_miss>=(esco_trial && stats_sco.received?64:3) || lm.removing || lm.length || sd.pending || sd.rf.used);
            // HV3 replies carry no ACL-U. Give up a frame about twice a second, in
            // silence, so the headset can still deliver volume and call commands.
            bool quiet=sco_quiet(&stats_sco);
            if(talk_trial && sco_poll_due(stats_sco.sent-last_poll,quiet || wide))poll=true;     // free with double packets
            const bool open=esco_trial && stats_sco.received && !lm.removing;
            poll_place=open?esco_poll_place(&places):ESCO_PLACES;
            const unsigned poll_slot=open?2*poll_place:esco_trial?esco_poll_slot(lm.voice_request[7]):2;
            if(open && stats_sco.sent-last_poll<=esco_poll_rest(quiet))poll=false;
            int wide_slots=0;
            if(wide){
                const uint32_t base=c->start+c->elapsed-4+12*k+extra+(int)sco_start_delay(pos)-SCO_PERIOD;
                const unsigned from=(wide_slot(base,sco_init)+2*WIDE_SLOTS-anchor-shift)%WIDE_SLOTS;
                redo=redo_due && pos && !lm.removing && from==WIDE_SLOTS/2;
                redo_due=false;
                if(redo){poll=false;wide_slots=WIDE_AGAIN/2-WIDE_SLOTS/2;}
                else wide_slots=(int)wide_wait(from,&poll,!pos || lm.removing);
                poll_place=ESCO_PLACES;
            }
            if(hear_trial && stats_sco.received && !lm.removing){
                if(hear_gap)extra+=SCO_PERIOD;      // time to filter the answer
                poll=!hear_gap && stats_sco.sent-last_poll>=2;
                hear_gap=poll;
            }
            if(poll){last_poll=stats_sco.sent;polls_in_sound+=!quiet;}
            offset=observe?(pos%4-1)*4:(poll?0:4);
            if(hv2_trial){
                uint32_t prev=c->start+c->elapsed-4+12*(k-1)+extra;
                extra+=(int)hv2_delay(prev,anchor,poll)-SCO_PERIOD;
            }else if(scotest){
                // After the tones, sample 16 sets of three response phases.
                // Interleave ACL polls to maintain the link and service control.
                if(max_trial && !lm.removing && !stats_sco.received &&
                   stats_sco.sent>=560 && pos<630 && !lm.length && !sd.pending && !sd.rf.used){
                    observe=(pos%4)!=0;
                    poll=!observe;
                    offset=observe?(pos%4-1)*4:0;
                }
                extra+=(int)sco_start_delay(pos)-SCO_PERIOD;
                unsigned current=sco_slot(c->start+c->elapsed-4+12*k+extra,sco_init);
                if(wide)extra+=2*wide_slots;
                else extra+=sco_align(current,(anchor+shift+(observe?offset/2:poll?poll_slot:0))%6);
            }else if(stats_sco.short_ev){
                // Reserve slot zero modulo four. Keep ACL on slot two.
                unsigned phase=(c->start+c->elapsed-4+12*k+extra)&7;
                if(phase!=(poll?4u:0u))extra+=k==voice_start?4:-4;
            }else{
                unsigned relative=(c->start+c->elapsed-4+12*k+extra)%12;
                if(k==voice_start)control_phase=(anchor*2+8)%12;
                unsigned phase=(control_phase+offset)%12;
                extra+=(phase+12-relative)%12;
            }
            // The skipped sound is lost rather than late: the headset hides the gap, and a call stays live.
            if(turns.every && talk_trial && !again.at && !poll && !observe && !lm.removing && stats_sco.received &&
               !stats_sco.short_ev && !hv2_trial && !hear_trial && esp_sdr_share_active()){
                const uint64_t due=start+(uint64_t)(c->elapsed-4+12*k+extra)*75000,now=sdr_cycles64();
                turns.hurry=turn_hold && wifi_slow();
                if(turn_due(&turns,stats_sco.sent,wifi_link_beacon(esp_timer_get_time()+((int64_t)(due-now))/240))){
                    extra+=SCO_PERIOD;
                    stats_sco.sent++;
                    const int64_t left=(int64_t)(due-now)/240+TURN_PERIOD-(int)tx_lead(180)-(int)ESP_SDR_SHARE_GUARD_US;
                    if(turn_hold && left>0)wifi_hold_gap((unsigned)left,1500);
                }
            }
            if(late_every && talk_trial && esco_trial && lm.extended_voice && lm.voice_request[7]>=ESCO_WINDOW_FAST && !again.at &&
               !poll && !observe && !lm.removing && stats_sco.received && !hear_trial){
                const uint64_t due=start+(uint64_t)(c->elapsed-4+12*k+extra)*75000,now=sdr_cycles64();
                // After a late frame there is only time for the next one if it was prepared.
                const unsigned left=due>now?(unsigned)((due-now)/240):0,need=tx_lead(180)+(stats_sco.ahead_width?130:520);
                const bool forced=slid && left<need;
                if(slid && left<late_spare)late_spare=left;
                if(forced || (!slid && stats_sco.sent-late_last>=late_every)){
                    slide=ESCO_AGAIN_FAST;late_last=stats_sco.sent;
                    late_planned+=!forced;late_forced+=forced;
                }
            }
            if(radio_kept && (slide || poll || observe)){esp_sdr_share_give();radio_kept=false;}
            after_late+=slid && !slide && !poll;
            slid=slide!=0;
            stats_sco.late=slid;
            ack_slot=poll;
            if(poll){acl_checks++;voice_miss=0;}
        }
        REDO(2);
        const uint32_t tick=c->elapsed-4+12*k+extra+slide;
        const uint32_t clk=(c->start+tick)&0xfffffff;
        if(switch_tick && tick>=switch_tick)adapted=true;
        const uint8_t *other=channel_due(&plan,&channels,tick,k);
        if(other)map_split++;
        const bool esco_slot=esco_trial && adapted && lm.sco_active && !ack_slot && !other;
        const uint8_t *map=other?other:esco_slot?channel_esco(&plan,&channels,tick,slide || redo):channels.used;
        const uint32_t channel=adapted?bt_hop_adapted(addr,clk,map):bt_hop_connection(addr,clk);
        const bool unsettled=esco_slot && !slide && !redo && channel_between(&plan,tick) &&
            channel!=bt_hop_adapted(addr,clk,channel_esco(&plan,&channels,tick,true));
        const uint64_t at=start+(uint64_t)tick*75000;
        REDO(3);
        if(lm.voice_refused!=voice_refused){
            voice_refused=lm.voice_refused;
            voice_again=tick+(voice_refused==2?0:1600);         // half a second for a busy headset
            if(wide){                       // ask again for ordinary frames before anything else
                wide=false;voice_type=7;channels.every=0;
                lm.voice_refused=voice_refused=0;voice_again=tick;
            }
            if(voice_refused>=2 && ev && can_sco)ev=esco_trial=lm.extended_voice=stats_sco.ev=false;
        }
        if(!done && !lm.sco_active && lm.step==LM_ACCEPTED && lm.delivered && !lm.length){
            struct lmp_packet out={0};
            if(s->phase==SSP_IDLE && connected>=8 && lm_post_setup(&lm)){
                // P-192 only for peers without Secure Connections.
                if(!(c->remote_features[6]&8) || !(lm.host[0]&1) ||
                   (lm.host[0]&8) || (!air && !bond_is_bench() && (lm.controller[1]&1)) ||
                   (resume?!bond_resume(s,addr48(&c->local),addr48(&c->peer)):
                   !ssp_begin(s,addr48(&c->local),addr48(&c->peer),&out)))done=true;
            }else if(s->phase==SSP_CALCULATE){
                pairing_result(&out);
            }else if(s->phase==SSP_KEY_READY){
                if(proof->phase==AUTH_IDLE){
                    if((!resume && !lm.final_ack) || !auth_begin(proof,s,&out))done=true;
                }else if((resume && proof->phase==AUTH_WAIT_CHALLENGE) || proof->phase==AUTH_FINISHED){
                    if(sec->phase==ENC_IDLE){
                        if(c->remote_features[0]&4)enc_request(sec,&out);
                        else done=true;
                    }else if(sec->phase==ENC_ACTIVE){
                        out=(struct lmp_packet){6,{74,4,255,255,1,0}};
                        sec->phase=ENC_VERSION;
                    }else if(sec->phase==ENC_VERIFIED && air){
                        // No services on the bench peer. Encryption is on: open the voice link.
                        lm.user_llid=0;
                        if(++finish_polls<6 || lm.sco_pending || tick<voice_again){
                        }else if(afh_peer && !switch_tick){
                            uint8_t first_map[10];
                            memcpy(first_map,channels.used,10);
                            channel_quiet(&channels,first_map);
                            channel_use(&channels,first_map);
                            for(unsigned x=scan_used=0;x<79;x++)scan_used+=channel_used(first_map,x);
                            out=sco_afh(clk,channels.used);
                            switch_tick=tick+2*AFH_DELAY;
                        }else if(!switch_tick || adapted){
                            uint32_t first=(clk+2*SCO_TURN)&0xfffffff;
                            const unsigned at=ev?4:2;       // where the flags and the offset are
                            out=ev?esco_setup(first):sco_setup(first);
                            sco_init=clk>>27?2:0;
                            if(ev)out.p[7]=esco_window;
                            out.p[at]=sco_init;
                            out.p[at+1]=sco_slot(first,sco_init);
                            if(wide)wide_setup(&out,first);
                            if(air_raw())out.p[ev?14:6]=3;   // transparent: the peer hands over the bits as received
                            anchor=out.p[at+1];
                            lm.sco_pending=true;
                        }
                    }else if(sec->phase==ENC_VERIFIED){
                        // Pairing requires mutual authentication. A reconnect has
                        // verified the saved peer's challenge response. Both paths
                        // have exchanged and verified encrypted version messages.
                        sd.verified_resume=(resume && proof->phase==AUTH_WAIT_CHALLENGE) ||
                            ((persist || resume) && proof->phase==AUTH_FINISHED);
                        if(!sd.started && !sdp_start(&sd))sd.failed=true;
                        if(!sdp_poll(&sd))sd.failed=true;
                        if(sd.assistant && !announced && sd.rf.ag.stage==AG_READY && (sd.rf.ag.hf_features&8) &&
                           !sd.pending && !sd.rf.used && finish_polls>=28){
                            static const char indication[]="\r\n+BVRA: 1\r\n";
                            memcpy(sd.rf.buffer,indication,sizeof indication-1);
                            sd.rf.used=sizeof indication-1;
                            announced=true;
                        }
                        struct hfp_ag *ag=&sd.rf.ag;
                        if(max_trial && !call_ready && ag->stage==AG_READY)call_ready=tick+6400;
                        if(sd.local_call && ag->stage==AG_READY && !sd.pending && !sd.rf.used &&
                           call_events<4 && finish_polls>=16+4*call_events){
                            if(rf_local_event(&sd,false))call_events++;
                            else sd.failed=true;
                        }
                        if(ag->hangup)sd.failed=true;
                        if(can_voice && ag->stage==AG_READY && ag->negotiate && ag->cvsd &&
                           !ag->selecting && !ag->selected && !sd.pending && !sd.rf.used && finish_polls>=32){
                            static const char codec[]="\r\n+BCS: 1\r\n";
                            memcpy(sd.rf.buffer,codec,sizeof codec-1);
                            sd.rf.used=sizeof codec-1;
                            ag->selecting=true;
                        }
                        if(sd.failed || (sd.service && !sd.verified_resume && ++finish_polls>=6))done=true;
                        else if(can_voice && calltest && afh_peer && !switch_tick && ag->stage==AG_READY &&
                                sd.verified_resume && !sd.pending && !sd.rf.used && finish_polls>=6){
                            // Stop ACL-U at a frame boundary. Reserve 300 ms for
                            // the switch at the default poll interval.
                            uint8_t first_map[10];
                            memcpy(first_map,channels.used,10);
                            channel_quiet(&channels,first_map);
                            channel_use(&channels,first_map);
                            for(unsigned x=scan_used=0;x<79;x++)scan_used+=channel_used(first_map,x);
                            out=sco_afh(clk,channels.used);
                            switch_tick=tick+2*AFH_DELAY;
                            lm.user_llid=0;
                        }
                        else if((switch_tick && !adapted) || (call_ready && tick<call_ready)){
                            // Wait on the old sequence. Still receive and ACK control.
                        }
                        else if(sd.rf.ag.stage==AG_READY && !sd.rf.used && !sd.pending &&
                                ++finish_polls>=(persist?74:36) && !lm.sco_pending && tick>=voice_again){
                            if(ag->negotiate && !ag->selected){
                                if(finish_polls>=(long_trial?CODEC_POLLS:80))done=true;
                            }else if(can_voice && sd.verified_resume && sd.rf.step==RF_DATA && sd.rf_conf && sd.rf_req){
                                uint32_t first=(clk+(scotest?2*SCO_TURN:4))&0xfffffff;
                                out=stats_sco.short_ev?esco_short_setup(first):(ev?esco_setup(first):sco_setup(first));
                                if(hv2_trial)out=hv2_setup(clk);
                                else if(scotest){
                                    sco_init=clk>>27?2:0;
                                    if(ev)out.p[7]=esco_window;
                                    if(air_raw())out.p[ev?14:6]=3;
                                    out.p[ev?4:2]=sco_init;
                                    out.p[ev?5:3]=sco_slot(first,sco_init);
                                    if(wide)wide_setup(&out,first);
                                }
                                if(ev && calltest && !esco_trial)out.p[5]=2;
                                anchor=out.p[ev?5:3];
                                lm.sco_pending=true;
                            }else done=true;
                        }
                        else lm.user_llid=sdp_next(&sd,&out);
                    }
                }else if(proof->phase==AUTH_FAILED)done=true;
            }else if(s->phase==SSP_FAILED)done=true;
            lm_queue(&lm,&out);
        }
        if(lm.sco_active && ack_slot && !lm.removing && lm.delivered && !lm.length && !done &&
           (sd.pending || sd.rf.used)){
            struct lmp_packet out={0};
            if(!sdp_poll(&sd))sd.failed=true;
            lm.user_llid=sdp_next(&sd,&out);
            lm_queue(&lm,&out);
        }
        // Choosing takes 0.6 ms. Before a double packet there is time for that, before a control message there is not.
        if(wide && adapted && afh_ack && !plan.waiting && !map_due && lm.sco_active && !ack_slot && !redo &&
           sdr_cycles64()+3000*240<at && channel_ready(&channels,stats_sco.received)){
            map_change=channel_next(&channels,map_next);
            map_due=true;
        }
        // The headset has to agree on each change, so spend a control slot on it.
        if(talk_trial && adapted && afh_ack && !plan.waiting && lm.sco_active && ack_slot &&
           !lm.removing && lm.delivered && !lm.length && !done && (wide?map_due:channel_ready(&channels,stats_sco.received))){
            uint8_t next[10];
            bool change=wide?map_change:channel_next(&channels,next);
            if(wide){memcpy(next,map_next,10);map_due=false;}
            if(heard_n<sizeof heard)heard[heard_n++]=channels.percent;
            if(change){
                struct lmp_packet out=sco_afh(clk,next);
                channel_plan(&plan,next,tick+2*AFH_DELAY);
                lm.user_llid=0;
                lm_queue(&lm,&out);
                const unsigned at=map_n<MAPS?map_n:MAPS-1;      // keep the last one of a long call
                maps[at].frame=stats_sco.sent-stats_sco.first_rx;
                maps[at].voice=stats_sco.received!=0;
                maps[at].percent=channels.percent;
                memcpy(maps[at].map,next,10);
                map_n++;
            }
        }
        if(!scotest && lm.sco_active && ack_slot && !echo_sent && lm.delivered && !lm.length && !done){
            struct lmp_packet echo={10,{6,0,1,0,8,0x70,2,0,0x41,0x47}};
            lm.user_llid=2;lm_queue(&lm,&echo);echo_sent=true;
        }
        if(lm.removing && !done){
            if(!remove_wait && !lm.length && lm.delivered){
                struct lmp_packet remove=lm.extended_voice?(struct lmp_packet){4,{254,13,1,0x13}}:
                                                        (struct lmp_packet){3,{88,1,0x13}};
                lm.user_llid=0;lm_queue(&lm,&remove);
            }
            remove_wait++;
            if(lm.removed && lm.delivered && !lm.length){
                if(sd.local_call && sd.rf.ag.call_step==4 && !sd.pending && !sd.rf.used){
                    if(rf_local_event(&sd,true))call_events++;
                }
                if(!air && !sdp_poll(&sd))done=true;
                struct lmp_packet out={0};
                lm.user_llid=air?0:sdp_next(&sd,&out);
                lm_queue(&lm,&out);
                if(!out.n && !sd.rf.used && ++remove_ack>=5)done=true;
            }
            if(remove_wait>40)done=true;
        }
        bool close=done || k==limit+33 || connected>=limit || lm.step==LM_STOP ||
                   (long_trial && !voice_start && connected>=SETUP_ROUNDS) ||
                   (connected>=(long_trial?MAX_ROUNDS:max_trial?1120:can_voice && persist?480:384) && !lm.sco_active);
        // With the encryption start pending there is no unambiguous
        // plaintext detach. Stop scheduling and let supervision expire.
        if(close && sec->phase==ENC_START)break;
        if(!reached[s->phase])reached[s->phase]=k;
        if(lm.issue==7)break;
        if(lm.step==LM_ACCEPTED && !close)connected++;
        if(observe && !close){
            if(esp_sdr_share_active())continue;     // three-phase listening is for the dedicated radio
            uint32_t rclk=(clk+2)&0xfffffff;
            if(esp_sdr_set_freq(2402+bt_hop_connection(addr,reply_hop_clock(clk,adapted)))){rc=-54;break;}
            struct esp_sdr_rx_burst probe;
            uint64_t armed=0;
            while(sdr_cycles64()<at+515*240){}
            rc=esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,8960,&probe,at+569*240,650,&armed);
            if(rc)break;
            unsigned sample=0;
            bool hit=br_timed_rx(probe.words,probe.count,144,ac,382,reply,sizeof reply,&sample);
            bool valid=false;
            if(hit){
                struct bt_header rh;
                bt_decode_header(reply+72,(rclk>>1)&63,c->local.uap,&rh,&valid,NULL);
                if(valid && (rh.lt_addr==1 || rh.lt_addr==VOICE_ADDR)){
                    listen_hits[offset/4]++;
                    if(rh.lt_addr==(lm.extended_voice?VOICE_ADDR:1) && rh.type==7)listen_voice[offset/4]++;
                }
            }
            br_measure(&windows[3],probe.words,probe.count,hit,sample,valid);
            continue;
        }
        if(air && lm.sco_active && !ack_slot && !close)lm.power=air_fixed?air_fixed:air_step(stats_sco.sent);
        if(hear_trial && lm.sco_active && !close)lm.power=hear_steps[stats_sco.sent/64%HEAR_STEPS];
        if((scotest || persist) && lm.power!=sco_step){
            if(!air && step_n<24){steps[step_n].frame=stats_sco.sent;steps[step_n++].step=lm.power;}
            sco_step=lm.power;
            if(!select_sco_power()){rc=-50;break;}
        }
        size_t n=lm_request(&lm,data);
        if(wide && lm.sco_active && !ack_slot)n=0;           // control waits for its own slot, and never takes a voice slot
        if(again.at){
            STAGE(3);
            // Too late to prepare the next frame first: send the repeat now, and prepare it afterwards.
            if(sdr_cycles64()+(300+tx_lead(180))*240>again.at){
                if((rc=esco_send(&again)))break;
                again_first++;
            }
        }
        if(close){data[0]=7<<1;data[1]=proof->phase==AUTH_FAILED?5:0x13;n=2;}
        struct bt_header h={.lt_addr=1,.type=n?BT_TYPE_DM1:BT_TYPE_POLL,
                            .flow=1,.arqn=lm.ack,.seqn=lm_tx_seq(&lm,n!=0)};
        size_t len;
        if(lm.sco_active && !ack_slot && !stats_sco.short_ev &&
           (wide?wide_slot(clk,sco_init)!=(anchor+shift+(redo?WIDE_AGAIN/2:0))%WIDE_SLOTS:(hv2_trial?((clk>>1)&3):scotest?sco_slot(clk,sco_init):((clk&0x7ffffff)>>1)%6)!=(anchor+shift+slide/2)%6)){
            off_slot++;rc=-55;break;
        }
        if(lm.sco_active && lm.extended_voice && !ack_slot){
            if(!ev_packets)first_ev=tick;
            stats_sco.sequence=(tick-first_ev)/(wide?24:stats_sco.short_ev?8:12);
        }
        bool ev_poll=!esco_trial && lm.sco_active && lm.extended_voice && !ack_slot && !close && !n &&
            !stats_sco.received && ev_polls<24 && (ev_packets%3==0) && (!calltest || ev_packets>=18);
        if(ev_poll){
            h.lt_addr=VOICE_ADDR;h.type=BT_TYPE_POLL;h.seqn=stats_sco.sequence&1;h.arqn=stats_sco.ack;
            len=bt_encode_packet(c->local.lap,c->local.uap,(clk>>1)&63,&h,NULL,0,NULL,0,bits);
            ev_polls++;
        }else if(wide && lm.sco_active && !ack_slot && !close && !n){
            const uint64_t begin=sdr_cycles64();
            REDO(4);
            if(redo){
                len=redo_ready && wide_repeat_head(&stats_sco,c->local.lap,c->local.uap,clk,!wide_first.waiting,&h,bits)?126:0;
                wide_log.again++;
            }else{
                wide_read_late(&look);          // if the second packet did not go out
                wide_log.rescued+=wide_first.good;
                wide_settle(&stats_sco,&wide_first);
                len=wide_generate(&stats_sco,sec,c->local.lap,c->local.uap,clk,&h,bits,wide_out)?126:0;
                wide_log.n++;wide_log.prep_us+=(unsigned)((sdr_cycles64()-begin)/240);
            }
        }else if(lm.sco_active && !ack_slot && !close && !n){
            len=sco_generate(&stats_sco,sec,c->local.lap,c->local.uap,clk,&h,bits);
        }else if(n && sec->phase>=ENC_ACTIVE){
            len=enc_dm1(sec,c->local.lap,c->local.uap,clk,&h,(!close && lm.user_llid)?lm.user_llid:3,data,n,bits);
            secure_tx++;
        }else len=bt_encode_packet(c->local.lap,c->local.uap,(clk>>1)&63,&h,NULL,3,
                                    n?data:NULL,n,bits);
        struct bt_tx_report t={0};
        bool holding=false;
        if(again.at){
            STAGE(4);
            // The next frame is ready but for its samples, so the repeat costs it little.
            if((rc=esco_send(&again)))break;
            STAGE(5);
        }
        holding=again.held || radio_kept;radio_kept=false;                 // no time to hand the radio over in between
        again.held=false;
        REDO(5);
        const bool wide_now=wide && h.type==WIDE_TYPE && h.lt_addr==VOICE_ADDR;
        if(!len || (wide_now?bt_tx_stage_edr(bits,redo?wide_twice:wide_out,WIDE_BITS,2402+channel,&t):bt_tx_stage(bits,len,2402+channel,&t)) ||
           t.power_step!=expected_step() || t.air_cycles>(wide_now?410:400)*240){rc=-50;break;}
        const bool can_redo=wide_now && !redo && !esco_once && !lm.removing && stats_sco.received && lm.voice_request[7]>=ESCO_WINDOW;
        if(wide_now && !redo)wide_mask(sec,(clk+2)&0xfffffff,wide_key);
        if(wide_now)wide_log.stage_us+=(unsigned)((t.t_stage_done-t.t_stage_start)/240);
        uint32_t freq=2402+(adapted?channel:bt_hop_connection(addr,reply_hop_clock(clk,false)));
        const uint64_t mark_ready=sdr_cycles64();
        REDO(6);redo_n+=redo_mark;redo_mark=false;
        if(lm.sco_active && stats_sco.received && mark_at){
            const unsigned ready=(unsigned)((mark_ready-mark_at)/240);
            pace_n++;pace_ready+=ready;pace_next+=(unsigned)((mark_next-mark_at)/240);
            if(ready>pace_peak && ready<3750)pace_peak=ready;
        }
        again_ready=false;
        const unsigned again_ticks=esco_trial && !esco_once?esco_again(lm.voice_request[7]):0;
        const unsigned sent_on=freq-2402;
        fast_before=fast.sent;
        const bool can_fast=again_ticks==ESCO_AGAIN_FAST && !late_every && lm.sco_active && lm.extended_voice && !lm.removing &&
                             h.type==7 && !ack_slot && !close && stats_sco.received &&
                             (pattern || stats_sco.copy!=SECOND_GOOD || !sco_quiet(&stats_sco));
        const bool want_fast=can_fast && (second_trial?stats_sco.copy==SECOND_ONLY:repeat_all || !esp_sdr_share_active() || risk_choose(&risk,sent_on));
        if(again_ticks==ESCO_AGAIN && lm.sco_active && !lm.removing && h.type==7 && !ack_slot &&
           sdr_cycles64()+(tx_lead(180)+ESP_SDR_SHARE_GUARD_US+350)*240<at){
            again_clk=(clk+again_ticks)&0xfffffff;
            again_ready=esco_repeat(&stats_sco,sec,c->local.lap,c->local.uap,again_clk,true,again_bits)!=0;
        }
        struct fast_frame twice={&stats_sco,sec,c->local.lap,(clk+ESCO_AGAIN_FAST)&0xfffffff,c->local.uap,again_bits,false};
        // Already past the start time here means the previous exchange ran long.
        bool entry_late=sdr_cycles64()+(tx_lead(180)+(esp_sdr_share_active() && !holding?ESP_SDR_SHARE_GUARD_US:0))*240>at;
        if(esp_sdr_share_active() && !holding){
            while(sdr_cycles64()+(tx_lead(180)+ESP_SDR_SHARE_GUARD_US)*240<at){}
            esp_sdr_share_take();
        }
        if(redo && esp_sdr_share_active())while(sdr_cycles64()<redo_from+ESP_SDR_SHARE_GUARD_US*240){}
        while(sdr_cycles64()+tx_lead(180)*240<at){}
        if(want_fast)esp_sdr_tx_during(fast_prepare,&twice);
        struct next_frame following={&stats_sco,sec,(clk+12-slide)&0xfffffff,c->local.uap};
        if(slide)esp_sdr_tx_during(next_prepare,&following);
        struct wide_next second={&stats_sco,sec,(clk+WIDE_AGAIN)&0xfffffff,c->local.uap,wide_twice,false};
        if(can_redo)esp_sdr_tx_during(wide_prepare,&second);
        if(redo && look.due)esp_sdr_tx_during(wide_read_late,&look);
        rc=sdr_cycles64()+110*240>=at?-ETIME:bt_tx_send((uint32_t)at,freq,&t);
        esp_sdr_tx_during(NULL,NULL);
        unsigned begin=(unsigned)((t.t_begin_done-t.t_begin_start)/240);
        if(begin>slowest_begin)slowest_begin=begin;
        // A late slot costs one exchange. The peer saw nothing, and control PDUs stay queued.
        if(rc==-ETIME && (!t.t_begin_start || tx_skipped(rc,&t))){
            esp_sdr_share_give();
            late_tx++;late_redo+=redo;late_voice+=!redo && h.lt_addr==VOICE_ADDR;late_entry+=entry_late;late_begin+=t.t_begin_start!=0;
            late_sound+=lm.sco_active && !sco_quiet(&stats_sco);
            if(lm.sco_active && late_n<24){
                late_at[late_n].frame=stats_sco.sent-stats_sco.first_rx;
                late_at[late_n].armed=(mark_armed-mark_at)/240;late_at[late_n].captured=(mark_captured-mark_at)/240;
                late_at[late_n].next=(mark_next-mark_at)/240;late_at[late_n].ready=(mark_ready-mark_at)/240;
                late_at[late_n++].begin=begin;
            }
            if(k==voice_start)voice_start=0;    // the first voice exchange must carry the ACK
            if(++late_run<=64){rc=0;continue;}
            rc=-51;break;
        }
        late_run=0;
        // A slow finish only spoils the reply slot. The RF limit stays 3 ms.
        if(rc || t.watchdog_fired || t.session_over_limit || !t.t_front_off ||
           t.t_front_off<t.t_front_on || (t.session_us>630 && !esp_sdr_share_active())){
            P("RAW stop rc=%d begin=%d fire=%d end=%d wd=%d session=%u\n",
              rc,t.rc_begin,t.rc_fire,t.rc_end,t.watchdog_fired,(unsigned)t.session_us);
            rc=-52;break;
        }
        if(t.session_us>peak)peak=t.session_us;
        if(close){detach=1;break;}
        if(scotest && lm.sco_active){
            if(k==voice_start)ack_tx=h.arqn && h.type==BT_TYPE_POLL;
            if(h.type==voice_type){
                if(!first_tick){first_tick=tick;first_ack=h.arqn;}
                if(redo){
                }else if(last_tick && tick-slide-last_tick!=(hv2_trial?8:wide?2*SCO_PERIOD:SCO_PERIOD)){gaps++;run=0;}
                if(!redo){last_tick=tick-slide;run++;}
                if(run>longest)longest=run;
            }
        }
        sent++;
        struct esp_sdr_rx_burst b;
        uint64_t armed=0;
        bool ev_slot=ev_poll || (lm.sco_active && lm.extended_voice && !ack_slot && h.type==voice_type);
        if(ev_slot)ev_packets++;
        unsigned width=ev_slot?(wide?126:stats_sco.short_ev?302:382):366;
        unsigned target=ev_slot?VOICE_ADDR:1;
        bool diagnostic=lm.sco_active;
        // Listen on past the reply while connecting, to start the call on quiet channels.
        bool scan=talk_trial && !diagnostic && !switch_tick;
        const uint64_t listen=at+569*240,ready_at=sdr_cycles64();
        const unsigned wait=ready_at>listen?(unsigned)((ready_at-listen)/240)+1:0;
        const bool use_fast=want_fast && twice.ready && wait<=FAST_DELAY;
        fast.unready+=want_fast && !use_fast;
        const bool short_rx=use_fast || (late_every && ev_slot && stats_sco.received && wait<=FAST_DELAY);    // up to the end of the reply
        if(want_fast){
            const unsigned end=(unsigned)((t.t_fire_return-at)/240);
            fast.want++;
            fast.ends[end<400?0:end<420?1:end<450?2:end<500?3:4]++;
            fast.waits[!wait?0:wait<10?1:wait<20?2:wait<=40?3:4]++;
        }
        fast.count=FAST_COUNT-16*wait;
        rc=esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,short_rx?fast.count:diagnostic?(long_trial && !talk_trial && h.type==voice_type?14400:8960):scan?8960:(width+22)*16,&b,
                                 at+(diagnostic?569:615)*240,650,&armed);
        fast.done=false;
        const unsigned delay_us=armed>listen?(unsigned)((armed-listen)/240):0;
        if(want_fast)fast.delays[delay_us<4?0:delay_us<10?1:delay_us<20?2:delay_us<=40?3:4]++;
        fast.off+=use_fast && !(delay_us<=wait+FAST_SLIP && delay_us+1>=wait && delay_us<=FAST_DELAY);
        if(use_fast && !rc && delay_us<=wait+FAST_SLIP && delay_us+1>=wait && delay_us<=FAST_DELAY){
            const uint64_t at2=at+ESCO_AGAIN_FAST*75000;
            const uint8_t *map2=esco_slot?channel_esco(&plan,&channels,tick+ESCO_AGAIN_FAST,true):map;
            const uint32_t f2=2402+(adapted?bt_hop_adapted(addr,twice.clk,map2):bt_hop_connection(addr,twice.clk));
            struct bt_tx_report t2={0};
            fast.from=(FAST_FROM-delay_us)*16;
            fast_copy(b.words,fast.from);
            const unsigned copied=(unsigned)((sdr_cycles64()-at)/240);
            if(copied>fast.copied)fast.copied=copied;
            b.words=fast_words-fast.from;
            if(bt_tx_stage_prepared(f2,&t2) || t2.power_step!=expected_step()){rc=-56;break;}
            const unsigned staged=(unsigned)((sdr_cycles64()-at)/240);
            if(staged>fast.staged)fast.staged=staged;
            fast.first=FAST_USUAL-FAST_SIDE-delay_us;
            fast.ac=ac;fast.reply=reply;fast.capacity=sizeof reply;
            if(sdr_cycles64()+110*240<at2){
                esp_sdr_tx_during(fast_read,NULL);
                const int r=bt_tx_send((uint32_t)at2,f2,&t2);
                esp_sdr_tx_during(NULL,NULL);
                const unsigned begun=t2.t_begin_done?(unsigned)((t2.t_begin_done-at)/240):0;
                if(begun>fast.begun)fast.begun=begun;
                if(!r)fast.sent++;
                else if(r==-ETIME && (!t2.t_begin_start || tx_skipped(r,&t2)))fast.late++;
                else{rc=-58;break;}
                if(t2.watchdog_fired || t2.session_over_limit){rc=-57;break;}
            }else fast.slow++;
        }
        if(slide)radio_kept=true;          // too little time for Wi-Fi before the next frame
        else{
            esp_sdr_share_give();
            if(wide && turn_hold && !redo && ev_slot && stats_sco.received && !lm.removing){
                const int64_t left=(int64_t)(at+2*SCO_PERIOD*75000-sdr_cycles64())/240-(int)tx_lead(180)-(int)ESP_SDR_SHARE_GUARD_US;
                if(left>(int)wide_close)wifi_hold_gap((unsigned)left,wide_close);
            }
            if(late_every && turn_hold && ev_slot && stats_sco.received && !lm.removing && stats_sco.sent-late_last>=late_every){
                // The next voice frame goes out late, so this is the start of the long gap.
                const int64_t left=(int64_t)(at+(SCO_PERIOD+ESCO_AGAIN_FAST)*75000-sdr_cycles64())/240-(int)tx_lead(180)-(int)ESP_SDR_SHARE_GUARD_US;
                if(left>(int)late_close)wifi_hold_gap((unsigned)left,late_close);
            }
        }
        mark_at=at;mark_armed=armed;mark_captured=sdr_cycles64();
        if(rc)break;
        struct bt_header hdr;
        bool checked=false;
        unsigned sample=0;
        struct br_read read={0};
        bool hit=false,blind=false,wide_read=false,summed=false,refused=false;
        if(diagnostic && h.type==voice_type && armed>at+625*240){
            // Too late for the access code, but the sound starts 126 us after it.
            too_late++;
            const int32_t from=(int32_t)(armed-at);
            const unsigned us=(unsigned)(from/240)-625;
            late_by[us<20?0:us<40?1:us<80?2:us<120?3:4]++;
            if(!wide && !ack_slot && reply_at && from<740*240){
                blind=br_average(b.words,b.count,4*(20+width)+4,&rx_iq) &&
                      br_blind_rx(&rx_iq,(reply_at-from)/60,reply_ratio,reply+126,&read);
                late_read+=blind && repair_mask(read.doubt)!=REPAIR_ALL;
            }
        }
        if(armed<=at+625*240){
            // Only a voice slot leaves time for the channel filter before the next transmission.
            if(diagnostic && (hear_trial || (!ack_slot && h.type==voice_type))){
                const uint64_t begin=sdr_cycles64();
                // Replies start 57 us into a punctual capture, and sooner into one that Wi-Fi delayed.
                // Search 20 us either side. A slot allows 10.
                enum {USUAL=FAST_USUAL};
                const unsigned SIDE=short_rx || (wide && reply_at)?FAST_SIDE:20;
                const unsigned delay=armed>at+569*240?(unsigned)((armed-at-569*240)/240):0;
                const unsigned first=USUAL>delay+SIDE?USUAL-delay-SIDE:0;
                if(delay>4)delayed++;
                if(fast.done){hit=fast.hit;sample=fast.sample;read=fast.read;}
                else hit=br_average(b.words+first*16,b.count-first*16,4*(2*SIDE+(wide?BT_EDR_HEAD+BT_EDR_GUARD+bt_edr_symbols(WIDE_BITS)+3:width))+4,&rx_iq) &&
                    br_filtered_rx(&rx_iq,2*SIDE,ac,width,reply,sizeof(reply),&sample,&read);
                // Groups of 4 samples at 16 MS/s take 60 cycles.
                const int32_t from=(int32_t)(armed-at)+(int32_t)first*240;
                const int due=(reply_at-from+30)/60;
                if(wide && reply_at){look.match=due;summed=true;}           // still in rx_iq if there is no header
                if(!wide && !hit && reply_at && !ack_slot)blind=br_blind_rx(&rx_iq,due,reply_ratio,reply+126,&read);
                if(hit){
                    struct bt_header vh;
                    bool sure=false;
                    bt_decode_header(reply+72,((clk+2)>>1)&63,c->local.uap,&vh,&sure,NULL);
                    // Refused: the second exchange is certain, so read this reply while it is on the air.
                    refused=wide && sure && vh.lt_addr==VOICE_ADDR && vh.type==voice_type && !vh.arqn && can_redo && second.ready &&
                            sdr_cycles64()+REDO_NEEDS*240<at+WIDE_AGAIN*75000;
                    if(refused){look.match=read.match;look.due=true;}
                    else if(wide && sure && vh.type==voice_type){
                        struct edr_read e={0};
                        const uint64_t from2=sdr_cycles64();
                        wide_read=edr_rx(&wide_filter,&rx_iq,read.match,wide_in,WIDE_BITS,wide_doubt,&e);
                        wide_log.read_us+=(unsigned)((sdr_cycles64()-from2)/240);
                        wide_log.found+=wide_read;wide_log.weak+=e.weak;wide_log.turn+=e.turn;
                        wide_log.offset[e.offset<-4?0:e.offset<-1?1:e.offset<=1?2:e.offset<=4?3:4]++;
                    }
                    if(sure && vh.type==voice_type && read.weak<16 && read.swing>0){
                        const int32_t start=from+60*read.match;
                        const int ratio=(int)((int64_t)read.mean*256/read.swing);
                        if(reply_at){
                            const int off=read.match-due;
                            predicted[delay>4][off<-4?0:off>4?8:off+4]++;
                            reply_at+=(start-reply_at)/4;reply_ratio+=(ratio-reply_ratio)/4;
                        }else{reply_at=start;reply_ratio=ratio;}
                    }
                    const int start=(int)(sample/16)-SIDE;
                    if(first){if(start<start_min)start_min=start;if(start>start_max)start_max=start;}
                    if(first && (start<-4 || start>4))astray++;
                    sample+=first*16;
                }
                const unsigned us=(unsigned)((sdr_cycles64()-begin)/240);
                filtered++;filter_us+=us;if(us>filter_peak)filter_peak=us;
            }else if(diagnostic)hit=br_timed_rx(b.words,b.count,144,ac,width,reply,sizeof(reply),&sample);
            else{
                // Control exchanges are at least 3.75 ms apart, so there is time for the filter.
                struct bt_header rh;
                bool plain=false,good=false;
                if(compare_rx && br_timed_rx(b.words,b.count,20,ac,width,reply,sizeof(reply),NULL))
                    bt_decode_header(reply+72,((clk+2)>>1)&63,c->local.uap,&rh,&plain,NULL);
                hit=read_reply(RX_SETUP,&b,ac,width,reply,sizeof(reply),&sample);
                if(hit)bt_decode_header(reply+72,((clk+2)>>1)&63,c->local.uap,&rh,&good,NULL);
                rx_count[RX_SETUP].n++;rx_count[RX_SETUP].plain+=plain;
                rx_count[RX_SETUP].filtered+=good;rx_count[RX_SETUP].both+=plain && good;
            }
        }
        if(wide && ev_slot && stats_sco.received && reply_at && !wide_read && !refused){
            // Without a header, or too late for one: the sound comes 131 us later, and has its own check.
            look.due=summed;
            if(!summed){
                const unsigned groups=b.count/4<BR_GROUPS?b.count/4&~3U:BR_GROUPS;
                look.match=(reply_at-(int32_t)(armed-at))/60;
                look.due=br_average(b.words,b.count,groups,&rx_iq);
            }
        }
        if(hit){
            bt_decode_header(reply+72,((clk+2)>>1)&63,c->local.uap,&hdr,&checked,NULL);
            if(checked && lm.sco_active && !sco_type_fits(lm.extended_voice,ev_slot,voice_type,hdr.type)){
                checked=false;unfit++;
            }
            if(!checked && ev_slot)ev_bad++;
        }
        else empty++;
        if(scan){
            channel_seen(&channels,freq-2402,checked && hdr.lt_addr==target);
            scan_n++;scan_busy+=channel_heard(&channels,freq-2402,br_magnitude(b.words,480));
        }
        // The peer acknowledges each EV3 frame. Without that, send it again in the window.
        bool resent=false;
        if(redo)wide_log.again_acked+=checked && hdr.lt_addr==VOICE_ADDR && hdr.arqn;
        else if(esco_trial && ev_slot && !lm.removing){
            const bool acked=checked && hdr.lt_addr==VOICE_ADDR && hdr.arqn;
            const bool known=checked && hdr.lt_addr==VOICE_ADDR;
            risk_learn(&risk,sent_on,known,known && !acked);
            if(second_trial && stats_sco.received && (pattern || stats_sco.copy!=SECOND_GOOD || !sco_quiet(&stats_sco))){
                unsigned *n=copies[stats_sco.copy];
                n[0]++;n[1]+=acked;n[2]+=known && !acked;n[3]+=fast.sent-fast_before;
            }
            if(known && !acked){risk_lost++;risk_hit+=want_fast;}
            if(slide){late_acked+=acked;late_heard+=known && hdr.type==voice_type;}
            esco_n++;esco_acked+=acked;esco_nacked+=checked && hdr.lt_addr==VOICE_ADDR && !hdr.arqn;
            // Packets of double size have their own second exchange.
            if(!acked && !wide && !esco_once && stats_sco.received && lm.voice_request[7]>=ESCO_WINDOW){     // nothing to repeat before the peer opens its audio
                const uint32_t clk2=(clk+ESCO_AGAIN)&0xfffffff;
                const uint64_t at2=at+ESCO_AGAIN*75000;
                const uint8_t *map2=esco_slot?channel_esco(&plan,&channels,tick+ESCO_AGAIN,true):map;
                const uint32_t f2=2402+(adapted?bt_hop_adapted(addr,clk2,map2):bt_hop_connection(addr,clk2));
                struct bt_tx_report t2={0};
                resent=true;            // staging overwrites the capture
                stage_n++;stage_us[0]+=(uint32_t)((mark_captured-mark_at)/240);STAGE(1);
                const size_t len2=again_ready && again_clk==clk2?
                    esco_repeat_ack(&stats_sco,c->local.lap,c->local.uap,clk2,checked,again_bits):
                    esco_repeat(&stats_sco,sec,c->local.lap,c->local.uap,clk2,checked,again_bits);
                if(!len2 || bt_tx_stage(again_bits,len2,f2,&t2)){rc=-56;break;}
                const unsigned ready2=(unsigned)((sdr_cycles64()-at)/240);
                if(ready2>again_peak)again_peak=ready2;
                STAGE(2);
                // Take the radio now: its guard time passes while the next frame is prepared.
                esp_sdr_share_take();
                again.at=at2;again.freq=f2;again.frame=stats_sco.sent-1;again.from=sdr_cycles64();
            }
        }
        if(wide && ev_slot){
            const bool known=checked && hdr.lt_addr==VOICE_ADDR;
            if(checked && !refused)look.due=false;  // a header, but no sound for us
            bool any=wide_read,good=false;
            if(redo){
                wide_log.rescued+=wide_first.good;
                if(wide_first.waiting && !wide_first.good){
                    wide_mask(sec,(clk+2)&0xfffffff,wide_key);
                    if(look.due)any=edr_rx(&wide_filter,&rx_iq,look.match,wide_in,WIDE_BITS,wide_doubt,NULL);
                    if(any && wide_open(wide_key,c->local.uap,wide_in)){
                        wide_first.waiting=false;
                        wide_deliver(&stats_sco,wide_in,wide_doubt,true,known);
                        wide_log.again_heard++;
                    }else wide_log.mic_lost++;
                }
                look.due=false;
                wide_settle(&stats_sco,&wide_first);
                ssp_clear(wide_in,sizeof wide_in);
            }else{
                const bool idle=known && hdr.type==BT_TYPE_NULL;          // it had nothing to say
                redo_ready=second.ready;
                const bool hurry=can_redo && redo_ready && (refused || sdr_cycles64()+REDO_NEEDS*240<at+WIDE_AGAIN*75000);
                if(any)good=wide_open(wide_key,c->local.uap,wide_in);
                else if(look.due && !hurry){
                    look.due=false;
                    any=edr_rx(&wide_filter,&rx_iq,look.match,wide_in,WIDE_BITS,wide_doubt,NULL);
                    good=any && wide_open(wide_key,c->local.uap,wide_in);
                }
                wide_log.good+=good && known;wide_log.rescued+=good && !known;
                redo_due=can_redo && redo_ready && (!known || !hdr.arqn || (!good && !idle));
                if(redo_due && !look.due && sdr_cycles64()+REDO_NEEDS*240>at+WIDE_AGAIN*75000){redo_due=false;wide_log.slow++;}
                if(look.due && !redo_due){          // cannot happen while a missing header asks for a repeat
                    look.due=false;
                }
                const unsigned decided=(unsigned)((sdr_cycles64()-at)/240);
                wide_log.decided+=decided;if(decided>wide_log.decided_peak)wide_log.decided_peak=decided;
                if(redo_due){
                    // Take the radio now: its guard time passes while the packet is built.
                    esp_sdr_share_take();
                    redo_from=sdr_cycles64();radio_kept=true;redo_mark=true;REDO(0);
                }
                if(redo_due && !good){
                    wide_first.waiting=true;wide_first.any=any;wide_first.sure=known;
                    if(any){memcpy(wide_first.bits,wide_in,WIDE_BITS);memcpy(wide_first.doubt,wide_doubt,sizeof wide_doubt);}
                }else{
                    wide_log.mic_lost+=stats_sco.received && !good;
                    wide_deliver(&stats_sco,any?wide_in:NULL,wide_doubt,good,known);
                }
            }
        }
        if(redo_due){
            // No time for statistics now. The second exchange does the rest.
            if(adapted && !unsettled)channel_seen(&channels,freq-2402,false);
            continue;
        }
        if(diagnostic && !resent && !short_rx)br_measure(&windows[ack_slot?0:ev_poll?1:2],b.words,b.count,hit,sample,checked);
        if(ev_slot && unsettled)channel_esco_seen(&plan,checked && hdr.lt_addr==VOICE_ADDR);
        if(resent && adapted && !unsettled)channel_seen(&channels,freq-2402,false);
        if(diagnostic && !resent){
            const bool averaged=fast.done && fast.average;
            struct sco_event event={
            .tick=tick,.sample=sample,.channel=freq-2402,.slot=(clk>>1)%6,
            .kind=(ack_slot || ev_poll)?SCO_EV_POLL:SCO_EV_VOICE,
            .flags=(hit?SCO_RX_SYNC:0)|(checked?SCO_RX_VALID:0)|
                   (checked && hdr.arqn?SCO_RX_ARQN:0)|(checked && hdr.seqn?SCO_RX_SEQN:0),
            .type=checked?hdr.type:0,.lt=checked?hdr.lt_addr:0,
            .head=sco_clip(averaged?fast.head:br_magnitude(b.words,72)),.tail=sco_clip(averaged?fast.tail:br_magnitude(b.words,260)),
            .noise=short_rx?0:sco_clip(br_magnitude(b.words,480))};
            event.weak=sco_clip(read.weak);
            if(event.kind==SCO_EV_VOICE && !talk_trial && !averaged)trace_window(&event,b.words,b.count);
            else if(event.kind==SCO_EV_VOICE && trace.count<trace.room && !short_rx)trace_strong(&event,b.words,b.count,usual);
            if(checked && hdr.type==voice_type)usual=usual?(15*usual+16*event.head)/16:16*event.head;
            sco_trace_add(&trace,&event);
            if(hear_trial && stats_sco.received && !lm.removing && armed<=at+625*240){
                const unsigned c=freq-2402,step=stats_sco.sent/64%HEAR_STEPS;
                if(sco_step!=hear_steps[step] || c>78){
                }else if(ack_slot){hear[step][c].polls++;hear[step][c].answers+=checked && hdr.lt_addr==target;}
                else{hear[step][c].frames++;hear[step][c].replies+=checked && hdr.lt_addr==target;}
            }
            if(checked && hdr.type==voice_type && !gain_trial && !gain_fixed && ++gain_wait>=RX_GAIN_FRAMES){
                gain_wait=0;
                const int next=rx_gain_next(call_gain,usual/16);
                if(next!=call_gain && !esp_sdr_rx_next_gain(next)){
                    usual=next>call_gain?usual*8/5:usual*5/8;      // expected level at the new gain
                    call_gain=next;gain_changes++;
                }
            }
            if(lpf_wide && event.kind==SCO_EV_VOICE){esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_MAX);lpf_wide=false;}
            if((lpf_trial || gain_trial) && event.kind==SCO_EV_VOICE && stats_sco.received){
                const unsigned at=stats_sco.sent/64%LPF_CODES;
                if(stats_sco.sent%64>=2){
                    lpf_stats[at].n++;lpf_stats[at].valid+=checked && hdr.type==voice_type;
                    lpf_stats[at].busy+=event.noise>20;lpf_stats[at].idle+=event.noise;
                    if(checked && hdr.type==voice_type){lpf_stats[at].head+=event.head;lpf_stats[at].weak+=read.weak>=3;}
                }
                if(stats_sco.sent%64==63){
                    if(gain_trial)esp_sdr_rx_next_gain(gain_codes[(at+1)%LPF_CODES]);
                    else esp_sdr_rx_set_lpf(lpf_codes[(at+1)%LPF_CODES]);
                }
            }
            // Before voice, silence is often the headset's choice, but it hits all channels alike.
            if(adapted && !ack_slot && h.type==voice_type && !unsettled){
                channel_seen(&channels,freq-2402,checked && hdr.lt_addr==target && (!ev_slot || hdr.arqn || !stats_sco.received));
                if(!short_rx)channel_heard(&channels,freq-2402,event.noise);
                if(ev_slot && stats_sco.received && checked && hdr.lt_addr==target && !hdr.arqn)channel_refused(&channels,freq-2402);
            }
        }
        if(adapted){adapted_tx++;adapted_rx+=checked && hdr.lt_addr==target;}
        if(scotest && diagnostic){
            if(k==voice_start)ack_rx=checked && hdr.lt_addr==1;
            if(h.type==voice_type && stats_sco.sent<=32){
                if(!checked || hdr.lt_addr!=1)first_empty++;
                else if(hdr.type==BT_TYPE_NULL)first_null++;
                else first_other++;
            }
        }
        if(diagnostic && ack_slot && esco_trial)esco_polled(&places,poll_place,checked && hdr.lt_addr==1);
        if(diagnostic && ack_slot){
            unsigned block=lm.removing?3:k-voice_start<16?0:(k-voice_start>=48 && k-voice_start<144)?1:2;
            ctrl_n[block]++;ctrl_ok[block]+=checked && hdr.lt_addr==1;
        }
        if(connected){
            arm_counts[was_parked]++;
            if(checked && hdr.lt_addr==target)arm_good[was_parked]++;
            else if(connected<=MAX_ROUNDS)block_loss[(connected-1)/32]++;
            if(armed>at+625*240)late_capture++;
            if(checked && hdr.lt_addr!=target)other_header++;
        }
        // A voice frame without a valid header still holds sound.
        if(talk_trial && lm.sco_active && !ack_slot && (!lm.extended_voice || esco_trial) && h.type==voice_type &&
           !wide && stats_sco.received && !(checked && hdr.lt_addr==target && hdr.type==voice_type)){
            const uint64_t begin=sdr_cycles64();
            const uint32_t bad=!checked && (hit || blind)?repair_mask(read.doubt):REPAIR_ALL;
            sco_partial(&stats_sco,sec,(clk+2)&0xfffffff,reply+126,bad,hit?1:2);
            const unsigned us=(unsigned)((sdr_cycles64()-begin)/240);
            repaired++;repair_us+=us;if(us>repair_peak)repair_peak=us;
        }
        if(checked && hdr.lt_addr==target){
            if(switch_tick && hdr.arqn && n==16 && !lm.user_llid && data[0]==(60<<1)){
                if(plan.waiting)plan.acked=true;
                afh_ack=true;
            }
            if(ev_poll)ev_poll_rx++;
            if(lm.sco_active){
                if(ack_slot){
                    pre_voice=hdr.type+1;acl_returns++;
                    acl_acks+=hdr.arqn;post_data+=hdr.type!=BT_TYPE_NULL;
                }
                else{voice_types[hdr.type&15]++;voice_ack+=hdr.arqn;voice_miss=0;}
            }
            ok++;miss=0;heard_tick=tick;
            uint8_t llid=0;
            size_t size=0;
            bool crc=false;
            if(lm.sco_active && hdr.type==voice_type){
                if(lm.extended_voice && !ev_slot)done=true;
                else if(!wide){
                    const unsigned kept=stats_sco.kept_samples[0],missed=stats_sco.kept_wrong[0];
                    const unsigned clean=stats_sco.air_clean,frames=stats_sco.air_frames,bits=stats_sco.air_bits;
                    stats_sco.bad=talk_trial?repair_mask(read.doubt):0;
                    if(!sco_level(&stats_sco,sec,(clk+2)&0xfffffff,c->local.uap,reply+126))done=true;
                    if((lpf_trial || gain_trial) && stats_sco.sent%64>=2){
                        lpf_stats[stats_sco.sent/64%LPF_CODES].clean+=stats_sco.air_clean-clean;
                        lpf_stats[stats_sco.sent/64%LPF_CODES].wrong+=stats_sco.air_bits-bits;
                        lpf_stats[stats_sco.sent/64%LPF_CODES].kept+=stats_sco.kept_samples[0]-kept;
                        lpf_stats[stats_sco.sent/64%LPF_CODES].missed+=stats_sco.kept_wrong[0]-missed;
                    }
                    unsigned g=0;
                    while(g<9 && read.weak>>g)g++;
                    weak_n[g]++;weak_clean[g]+=stats_sco.air_clean-clean;
                    weak_found[g]+=stats_sco.air_frames-frames;weak_bits[g]+=stats_sco.air_bits-bits;
                }
                hdr.type=BT_TYPE_NULL;
            }else if(ev_slot){
                if(hdr.type!=BT_TYPE_NULL)done=true;
            }else if(hdr.type!=BT_TYPE_NULL){
                firstData=hdr.type;
                if(sec->phase>=ENC_START){
                    crc=enc_receive(sec,c->local.uap,(clk+2)&0xfffffff,&hdr,reply+126,240,&llid,data,&size);
                    if(crc){secure_rx++;lm_encrypted(&lm,&hdr);}else secure_bad++;
                }else if(!bt_decode_acl(reply+72,294,&hdr,c->local.uap,((clk+2)>>1)&63,
                                  &llid,data,&size,&crc))crc=false;
                if(!crc){bad++;size=0;}
                else if(llid!=3 && !air && (sec->phase!=ENC_VERIFIED || !sd.started)){
                    unmatched++;
                    if(size)sdp_early(&sd,sec->phase>=ENC_ACTIVE,llid,data,size);
                }
            }
            if(s->phase==SSP_CHECK_ACK || s->phase==SSP_CHECK)
                pair_observe(&stats,k,n!=0,lm.delivered,&hdr,lm.last,size,
                    size?data[0]>>1:0,size>1?data[1]:0);
            if(crc && lm.sco_active && !ack_slot && llid<4){
                data_llid[llid]++;
                if(!first_control){
                    first_control=stats_sco.sent;
                    if(llid==2 && size>=4)first_cid=data[2]|(data[3]<<8);
                }
            }
            if(crc && llid!=3 && !done){
                struct bt_header base=hdr;
                base.type=BT_TYPE_NULL;
                lm_rx(&lm,&base,NULL,0);
                if(!air && sd.started && lm.last!=hdr.seqn && !sdp_receive(&sd,llid,data,size)){
                    sd.failed=true;done=true;lm.ack=0;
                }else{
                    lm.last=hdr.seqn;lm.ack=1;
                }
            }else{
                bool before=lm.sco_active;
                lm_rx(&lm,&hdr,data,size);
                if(!before && lm.sco_active)accepted_tick=tick;
            }
            // Default diagnostic mode never sends a final SSP acceptance.
            if(!persist && !resume && !air && s->phase==SSP_KEY_READY){
                ssp_clear(lm.queued,sizeof lm.queued);
                lm.length=0;
                done=true;
            }
        }else {
            if(ev_slot)voice_miss++;
            if(!ev_slot)lm_missed(&lm,checked);
            if(s->phase==SSP_CHECK_ACK || s->phase==SSP_CHECK)
                pair_observe(&stats,k,n!=0,lm.delivered,NULL,lm.last,0,0,0);
            if(++miss>peak_loss){peak_loss=miss;loss_at=k-miss+1;}
            if(tick-heard_tick>=LOSS_TICKS)done=true;
        }
        if(lm.step<LM_ACCEPTED && ++lm.wait>=LINK_LOSS)done=true;
        unsigned us=(unsigned)((sdr_cycles64()-at)/240);
        if(us>worst)worst=us;
        // Simulate only the tuning overhead. No Wi-Fi driver or traffic.
        // Alternate within each pair, reversing order every pair (ABBA).
        was_parked=false;
        unsigned pos=connected&3;
        if(!done && !esp_sdr_share_active() && s->phase==SSP_IDLE && lm.step==LM_ACCEPTED && us<2600 && (pos==1 || pos==2)){
            uint64_t before=sdr_cycles64();
            if(esp_sdr_set_freq(2462)){rc=-53;break;}
            uint64_t parked=sdr_cycles64();
            unsigned cost=(unsigned)((parked-before)/240);
            if(cost>slowest)slowest=cost;
            unsigned used_us=(unsigned)((parked-at)/240);
            unsigned budget=used_us<3570?3570-used_us:0;
            if(budget<least)least=budget;
            parks++;
            was_parked=true;
        }
    }
    esp_sdr_share_give();
    sound_stop(&stats_sco);
    // Nothing said in the call outlives it.
    ssp_clear(&wide_first,sizeof wide_first);ssp_clear(wide_in,sizeof wide_in);
    ssp_clear(wide_out,sizeof wide_out);ssp_clear(wide_twice,sizeof wide_twice);
    ssp_clear(wide_key,sizeof wide_key);
    ssp_clear(stats_sco.wide_last,sizeof stats_sco.wide_last);ssp_clear(stats_sco.last,sizeof stats_sco.last);
    ssp_clear(&rx_iq,sizeof rx_iq);
    wifi_mark(1);
    if(turn_hold)wifi_hold_default(false);
    print_trace(anchor);
    for(unsigned i=0;i<late_n;i++)P("RAW LATE frame=%u armed=%u captured=%u next=%u ready=%u begin=%u\n",late_at[i].frame,
        late_at[i].armed,late_at[i].captured,late_at[i].next,late_at[i].ready,late_at[i].begin);
    if(hear_trial)for(unsigned i=0;i<HEAR_STEPS;i++){
        unsigned sum[4]={0};
        for(unsigned c=0;c<79;c++){
            sum[0]+=hear[i][c].polls;sum[1]+=hear[i][c].answers;sum[2]+=hear[i][c].frames;sum[3]+=hear[i][c].replies;
            if(hear[i][c].polls)P("RAW HEARD step=%u channel=%u polls=%u answers=%u frames=%u replies=%u\n",hear_steps[i],c,
                hear[i][c].polls,hear[i][c].answers,hear[i][c].frames,hear[i][c].replies);
            if(c%16==15)sdr_sleep_ms(20);
        }
        P("RAW HEAR step=%u polls=%u answers=%u frames=%u replies=%u\n",hear_steps[i],sum[0],sum[1],sum[2],sum[3]);
    }
    if(wide_trial)P("RAW DOUBLE on=%d sent=%u found=%u good=%u rescued=%u again=%u acked=%u heard=%u mic_lost=%u slow=%u decided_us=%u/%u stage_us=%u weak=%u turn=%d offsets=%u,%u,%u,%u,%u prepare_us=%u read_us=%u\n",wide,wide_log.n,wide_log.found,
        wide_log.good,wide_log.rescued,wide_log.again,wide_log.again_acked,wide_log.again_heard,wide_log.mic_lost,wide_log.slow,wide_log.n?wide_log.decided/wide_log.n:0,wide_log.decided_peak,
        wide_log.n?wide_log.stage_us/(wide_log.n+wide_log.again):0,wide_log.weak,wide_log.found?wide_log.turn/(int)wide_log.found:0,wide_log.offset[0],wide_log.offset[1],wide_log.offset[2],wide_log.offset[3],
        wide_log.offset[4],wide_log.n?wide_log.prep_us/wide_log.n:0,wide_log.found?wide_log.read_us/wide_log.found:0);
    if(late_every)P("RAW LATER planned=%u forced=%u acked=%u heard=%u followed=%u least_us=%u\n",late_planned,late_forced,late_acked,
        late_heard,after_late,late_spare);
    if(second_trial)for(unsigned i=0;i<3;i++)P("RAW SECOND %s frames=%u acked=%u refused=%u second_sent=%u\n",
        i==SECOND_GOOD?"good":i==SECOND_ONLY?"second-only":"none",copies[i][0],copies[i][1],copies[i][2],copies[i][3]);
    if(fast.prep_n)P("RAW FASTTIME want=%u off=%u prep=%u/%u ends=%u/%u/%u/%u/%u waits=%u/%u/%u/%u/%u delays=%u/%u/%u/%u/%u\n",
        fast.want,fast.off,fast.prep_us/fast.prep_n,fast.prep_peak,fast.ends[0],fast.ends[1],fast.ends[2],fast.ends[3],fast.ends[4],
        fast.waits[0],fast.waits[1],fast.waits[2],fast.waits[3],fast.waits[4],
        fast.delays[0],fast.delays[1],fast.delays[2],fast.delays[3],fast.delays[4]);
    if(fast.sent || fast.unready)P("RAW FAST covered=%u/%u sent=%u late=%u slow=%u unready=%u copied=%u staged=%u begun=%u\n",risk_hit,risk_lost,fast.sent,fast.late,
        fast.slow,fast.unready,fast.copied,fast.staged,fast.begun);
    if(redo_n){P("RAW REDO n=%u us",redo_n);for(unsigned i=0;i<7;i++)P(" %u",redo_us[i]/redo_n);P("\n");}
    if(esco_n)P("RAW ESCO frames=%u acked=%u refused=%u no_answer=%u again=%u too_late=%u ready_peak=%u before_next=%u window=%u shift=%u polls=%u/%u %u/%u %u/%u\n",esco_n,esco_acked,
        esco_nacked,esco_n-esco_acked-esco_nacked,again.sent,again.late,again_peak,again_first,lm.voice_request[7],shift,places.answers[0],places.tries[0],
        places.answers[1],places.tries[1],places.answers[2],places.tries[2]);
    if(air)for(unsigned i=0;i<again.sent && i<AGAIN_LOG;i+=20){
        P("RAW AGAIN");
        for(unsigned j=i;j<i+20 && j<again.sent && j<AGAIN_LOG;j++)P(" %u",again.log[j]);
        P("\n");
    }
    if(stage_n){
        P("RAW STAGES captured,read,staged,looped,next,sent avg/peak");
        for(unsigned i=0;i<STAGES;i++)P(" %u/%u",(unsigned)(stage_us[i]/stage_n),(unsigned)stage_peak[i]);
        P("\n");
    }
    if(pace_n)P("RAW PACE n=%u processed_us=%u ready_us=%u ready_peak=%u\n",pace_n,pace_next/pace_n,pace_ready/pace_n,pace_peak);
    P("RAW late_tx=%u repeats=%u voice=%u entry=%u begun=%u in_sound=%u polls_in_sound=%u slowest_begin_us=%u tx_step=%u\n",
      late_tx,late_redo,late_voice,late_entry,late_begin,late_sound,polls_in_sound,slowest_begin,lm.power);
    P("RAW POWER changes=%u",step_n);
    for(unsigned i=0;i<step_n;i++)P(" %u:%u",steps[i].frame,steps[i].step);
    P("\n");
    if(long_trial && !voice_start)P("RAW stall connected=%u hfp=%u pairing=%u encryption=%u finish=%u failed=%d\n",
        connected,(unsigned)sd.rf.ag.stage,(unsigned)s->phase,(unsigned)sec->phase,finish_polls,sd.failed);
    if(talk_trial){
        P("RAW TALK late_tx=%u started_ms=%u rx=%u of %u\n",late_tx,stats_sco.first_rx*15/4,stats_sco.received,
          stats_sco.received?stats_sco.sent-stats_sco.first_rx+1:0);
        for(unsigned i=0;i<TALK_FRAMES/TALK_BLOCK;i++)if(stats_sco.heard[i])
            P("RAW LEVEL ms=%u frames=%u mean=%u tone=%u\n",i*TALK_BLOCK*15/4,stats_sco.heard[i],
              stats_sco.level[i]/(30*stats_sco.heard[i]),mix_trial || echo.ready?0:talk_tone(i*TALK_BLOCK+TALK_BLOCK/2));
    }
    if(echo.ready)P("RAW ECHO stored=%u/%u played=%u/%u of %u gain=%d/%d\n",echo.stored[0],echo.stored[1],
        echo.played[0],echo.played[1],ECHO_FRAMES,echo.gain[0],echo.gain[1]);
    if(filtered)P("RAW FILTER decodes=%u avg_us=%u peak_us=%u delayed=%u too_late=%u start_us=%d..%d astray=%u\n",
        filtered,filter_us/filtered,filter_peak,delayed,too_late,start_min,start_max,astray);
    P("RAW GAIN setup=%d call=%d changes=%u level=%u\n",gain,call_gain,gain_changes,usual/16);
    if(lpf_trial || gain_trial)for(unsigned i=0;i<LPF_CODES;i++)if(lpf_stats[i].n && lpf_stats[i].valid)
        P("RAW LPF %s=%u n=%u valid=%u clean=%u weak=%u wrong_bits=%u kept=%u missed=%u busy=%u level=%u idle=%u\n",
          gain_trial?"gain":"code",gain_trial?gain_codes[i]:lpf_codes[i],lpf_stats[i].n,
          lpf_stats[i].valid,lpf_stats[i].clean,lpf_stats[i].weak,lpf_stats[i].wrong,lpf_stats[i].kept,lpf_stats[i].missed,lpf_stats[i].busy,
          lpf_stats[i].head/lpf_stats[i].valid,lpf_stats[i].idle/lpf_stats[i].n);
    if(talk_trial){
        static const char *const names[]={"whole","no_header","no_sync"};
        for(unsigned i=0;i<3;i++)P("RAW KEPT %s frames=%u samples=%u of %u wrong_bits=%u\n",names[i],stats_sco.kept_frames[i],
            stats_sco.kept_samples[i],30*stats_sco.kept_frames[i],stats_sco.kept_wrong[i]);
        P("RAW KEPT lost=%u repairs=%u avg_us=%u peak_us=%u ratio=%d\n",stats_sco.lost_frames,repaired,
          repaired?repair_us/repaired:0,repair_peak,reply_ratio);
        P("RAW SOUND dropped=%u deepest=%u\n",sound.dropped,sound.deepest);
        P("RAW KEPT late=%u read=%u by_us 0:%u 20:%u 40:%u 80:%u 120:%u\n",too_late,late_read,
          late_by[0],late_by[1],late_by[2],late_by[3],late_by[4]);
        for(unsigned i=0;i<3;i++)for(unsigned g=0;g<8;g++)if(stats_sco.trust[i][g][0])
            P("RAW TRUST %s replaced=%u.. kept=%u wrong_bits=%u\n",names[i],4*g,stats_sco.trust[i][g][0],stats_sco.trust[i][g][1]);
        for(unsigned i=0;i<2;i++){
            P("RAW PREDICTED %s",i?"delayed":"on_time");
            for(unsigned j=0;j<9;j++)P(" %u",predicted[i][j]);
            P("\n");
        }
    }
    if(filtered)for(unsigned g=0;g<10;g++)if(weak_n[g])
        P("RAW WEAK below=%u n=%u known=%u clean=%u wrong_bits=%u\n",1u<<g,weak_n[g],weak_found[g],weak_clean[g],weak_bits[g]);
    if(air)P("RAW AIR frames=%u clean=%u wrong_bits=%u filler=%u fixed_step=%d\n",
        stats_sco.air_frames,stats_sco.air_clean,stats_sco.air_bits,stats_sco.air_filler,air_fixed);
    bool stored=persist && proof->phase==AUTH_FINISHED && lm.issue!=7 && bond_commit(s);
    P("RAW SCAN heard=%u busy=%u first_map=%u\n",scan_n,scan_busy,scan_used);
    P("RAW MAP changes=%u split=%u waiting=%d early=%d heard",map_n,map_split,plan.waiting,plan.early);
    for(unsigned i=0;i<heard_n;i++)P(" %u%%",heard[i]);
    P("\n");
    for(unsigned i=0;i<map_n && i<MAPS;i++){
        unsigned used=0;
        for(unsigned x=0;x<79;x++)used+=channel_used(maps[i].map,x);
        P("RAW MAP voice=%d frame=%u replies=%u%% used=%u map=",maps[i].voice,maps[i].frame,maps[i].percent,used);
        for(unsigned x=10;x--;)P("%02x",maps[i].map[x]);
        P("\n");
    }
    P("RAW SCO afh_peer=%d requested=%d ack=%d switched=%d replies=%u/%u\n",
      afh_peer,switch_tick!=0,afh_ack,adapted,adapted_rx,adapted_tx);
    if(hv2_trial)P("RAW SCO hv2 supported=%d fixed=%u bad=%u\n",!!(c->remote_features[1]&16),
        stats_sco.fec_fixed,stats_sco.fec_bad);
    if(max_trial)P("RAW SCO volume known=%d reported=%u previous=%u queued=%u restore_queued=%u\n",
        sd.rf.ag.speaker_known,sd.rf.ag.speaker,previous_gain,volume_step>=1,volume_step>=2);
    if(scotest)P("RAW SCO startup poll_ack=%u reply=%u first_ticks=%u arqn=%u early_null=%u other=%u lost=%u gaps=%u continuous=%u\n",
       ack_tx,ack_rx,first_tick?first_tick-accepted_tick:0,first_ack,first_null,first_other,first_empty,gaps,longest);
    for(unsigned i=0;i<4;i++){
        struct br_window *m=windows+i;
        unsigned n=m->total;
        if(n)P("RAW RF group=%u n=%u adc=%u/%u/%u strong=%u long=%u sync=%u valid=%u early=%u late=%u samples=%u..%u\n",
            i,n,m->head/n,m->tail/n,m->noise/n,m->strong,m->long_signal,m->sync,m->valid,m->early,m->late,m->first,m->last);
    }
    P("RAW SCO anchor=%u off_slot=%u call_events=%u ctl=%u/%u %u/%u %u/%u %u/%u\n",anchor,off_slot,call_events,ctrl_ok[0],ctrl_n[0],ctrl_ok[1],ctrl_n[1],ctrl_ok[2],ctrl_n[2],ctrl_ok[3],ctrl_n[3]);
    P("RAW SCO control=%u cid=%u llid=%u/%u/%u/%u request_mask=%x\n",first_control,first_cid,data_llid[0],data_llid[1],data_llid[2],data_llid[3],sd.rf.ag.requests);
    P("RAW SCO negotiate=%d cvsd=%d selecting=%d selected=%d\n",sd.rf.ag.negotiate,sd.rf.ag.cvsd,sd.rf.ag.selecting,sd.rf.ag.selected);
    P("RAW SCO echo=%d passive=%u/%u/%u voice=%u/%u/%u\n",sd.echo,listen_hits[0],listen_hits[1],listen_hits[2],listen_voice[0],listen_voice[1],listen_voice[2]);
    P("RAW SCO polls=%u/%u header_errors=%u unfit=%u acl_ack=%u data=%u removed=%u wait=%u\n",ev_poll_rx,ev_polls,ev_bad,unfit,acl_acks,post_data,lm.removed,remove_wait);
    P("RAW TURNS every=%u count=%u aimed=%u hurried=%u\n",turns.every,turns.count,turns.aimed,turns.hurried);
    P("RAW DECLINED %u last=%u\n",lm.declined,lm.declined_last);
    P("RAW VOICE refused=%u reason=%02x extended=%d\n",lm.voice_refused,lm.voice_reason,lm.extended_voice);
    P("RAW SCO hf=%x bvra=%d extended=%u offer=%u window=%u/%u counters=%u crc_errors=%u acl=%u/%u\n",sd.rf.ag.hf_features,announced,lm.extended_voice,lm.voice_offer,lm.voice_window,lm.voice_request[7],lm.voice_counters,stats_sco.crc_errors,acl_returns,acl_checks);
    P("RAW SCO start=%u pre=%u ack=%u types",voice_start,pre_voice,voice_ack);
    for(unsigned j=0;j<16;j++)if(voice_types[j])P(" %u=%u",j,voice_types[j]);
    P("\n");
    P("RAW SCO bins");
    for(unsigned j=0;j<8;j++)P(" %u",stats_sco.bins[j]);
    P("\n");
    P("RAW SCO allowed=%d pending=%d active=%d tx=%u rx=%u peak=%u runs=%u mean_abs",
       can_voice,lm.sco_pending,lm.sco_active,stats_sco.sent,stats_sco.received,stats_sco.peak,stats_sco.runs);
    for(unsigned j=0;j<4;j++)P(" %u",stats_sco.frames[j]?stats_sco.sum[j]/((hv2_trial || stats_sco.short_ev?20:30)*stats_sco.frames[j]):0);
    P("\n");
    ssp_clear(&stats_sco,sizeof stats_sco);
    P("RAW RFC closed=%d requested=%d cid=%u config=%d/%d step=%u ctrl=%x mcc=%x tx=%u rx=%u credits=%u/%u hfp=%u lines=%u pending=%u\n",
       sd.closed,sd.rf_requested,sd.rf_cid,sd.rf_conf,sd.rf_req,sd.rf.step,sd.rf.last_control,sd.rf.last_mcc,
       sd.rf.tx_frames,sd.rf.rx_frames,sd.rf.credits,sd.rf.granted,sd.rf.ag.stage,sd.rf.lines,sd.rf.used);
    ag_close(&sd.rf.ag);
    P("RAW incoming stage=%u queries=%u type=%u remaining=%u llid=%u queued=%u\n",sd.inbound_stage,sd.searches,sd.search_type,sd.pending,lm.user_llid,lm.length);
    P("RAW L2CAP features=%u connect=%u peer_psms=%u,%u,%u wait=%u\n",sd.features,sd.attempt,
       sd.peer_psm[0],sd.peer_psm[1],sd.peer_psm[2],sd.wait);
    P("RAW SDP open=%u config=%u/%u signal=%u reason=%u query=%u frames=%u fail=%u channel=%u power_requests=%u\n",
        !!sd.cid,sd.local_ok,sd.remote_ok,sd.signal,sd.reason,sd.queried,sd.frames,sd.failed,sd.service,lm.power_requests);
    P("RAW encryption stage=%u tx=%u rx=%u invalid=%u supported=%u\n",sec->phase,secure_tx,secure_rx,secure_bad,!!(c->remote_features[0]&4));
    ssp_clear(sec,sizeof *sec);
    P("RAW local_setup=%u proof=%u resume=%u finished_polls=%u stored=%u\n",
       lm.local_complete,proof->phase,resume,finish_polls,stored);
    P("RAW check tx=%u poll=%u ack=%u nack=%u missing=%u null=%u invalid=%u duplicate=%u fresh=%u seq=%u/%u arqn=%u/%u accepted=%u rejected=%u first_tx=%u first_ack=%u last_rx=%u\n",
      stats.requests,stats.polls,stats.base_ack,stats.ack_waiting,stats.no_reply,
      stats.nulls,stats.invalid,stats.duplicates,stats.fresh,stats.seq[0],stats.seq[1],
      stats.arqn[0],stats.arqn[1],stats.accepted,stats.rejected,stats.first_tx,stats.first_ack,stats.last_rx);
    P("RAW SSP rounds io=%u header=%u peer_key=%u commit=%u calculated=%u check=%u peer_check=%u ready=%u pending=%u extra_ms=%u\n",
      reached[SSP_IO],reached[SSP_HEADER],reached[SSP_RX_HEADER],reached[SSP_CONFIRM],
      reached[SSP_CALCULATE],reached[SSP_CHECK_ACK],reached[SSP_CHECK],reached[SSP_KEY_READY],
      lm.length,(unsigned)(extra*5/16));
    P("RAW SSP phase=%u last=%u io=%u auth=%u rejected_at=%u final_ack=%u\n",
      s->phase,lm.last_ssp,lm.io_mode,lm.auth,lm.failed_at,lm.final_ack);
    P("RAW setup step=%d pages=%u ssp_host=%d sc_host=%d sc_ctrl=%d opcode=%u reason=%u connected_polls=%u\n",
      lm.step,lm.pages,!!(lm.host[0]&1),!!(lm.host[0]&8),!!(lm.controller[1]&1),lm.issue,lm.reason,connected);
    P("RAW gaps empty=%u crc=%u other=%u longest=%u peer_complete=%d names=%u\n",empty,bad,unmatched,peak_loss,lm.peer_complete,lm.names);
    P("RAW ext_req=%u ext_opcode=%u tables=%u loss_at=%u\n",lm.ext_requests,lm.ext_issue,lm.tables,loss_at);
    P("RAW park_ch11=%u max_tune_us=%u min_before_tx_setup_us=%u wifi=%s\n",parks,slowest,parks?least:0,esp_sdr_share_active()?"on":"off");
    P("RAW stay=%u/%u retune=%u/%u late_capture=%u other_header=%u loss_by_32",
        arm_good[0],arm_counts[0],arm_good[1],arm_counts[1],late_capture,other_header);
    for(unsigned i=0;i<(connected+31)/32 && i<(MAX_ROUNDS+31)/32;i++)P(" %u",block_loss[i]);
    P("\n");
    P("RAW cadence rc=%d rounds=%u replies=%u data_type=%u last_us=%u peak_us=%u detach_sent=%u\n",
      rc,sent,ok,firstData,worst,peak,detach);
}

// Never page an inquiry hit by class alone. Use a fresh clock sample.
enum { DIRECT_SLOTS=64000 };         // 40 s
static void connect_trial(void) {
    uint8_t a[6],peer_id[68],my_id[68],packet[366];
    if(esp_read_mac(a,ESP_MAC_BT)!=ESP_OK)return;
    esp_sdr_share_take();
    sdr_busy_wait_us(ESP_SDR_SHARE_GUARD_US);
    const bool fresh=observed!=0;           // a search has just heard its clock and its level
    if(scotest || persist){
        if(!fresh)gain=40;
        else if(discovery_level<45 && gain<40)gain+=10;
        else if(discovery_level>300 && gain>20)gain-=10;
    }else if(!fresh || gain>30)gain=20;
    if(esp_sdr_rx_set_gain(gain))return;
    P("RAW link_gain=%d fhs_level=%u tx_step=%d\n",gain,discovery_level,expected_step());
    struct bt_fhs local={.nap=(a[0]<<8)|a[1],.uap=a[2],.lap=(a[3]<<16)|(a[4]<<8)|a[5],
                         .sr=1,.class_of_device=0x1f00};
    // Calibrate any connection channels not yet cached by inquiry.
    for(unsigned mhz=2402;mhz<=2480;mhz++)if(esp_sdr_set_freq(mhz)){P("RAW tune failed\n");return;}
    bt_id_packet(audio.lap,peer_id);
    bt_id_packet(local.lap,my_id);
    esp_sdr_fastlock_set_settle(18);
    struct br_central c;
    uint64_t start=sdr_cycles64()+1200*240;
    // Some peers listen only every 5.2 s. Aimed, 15.4 s hold two or three windows of theirs.
    const bool aimed=fresh && !sweep_only;
    uint32_t estimated=!fresh?0:((audio.clk27_2<<2)+(start-observed)/75000)&0xfffffff,home=0;
    if(!fresh && !sweep_only && !clock_recalled)clock_recalled=clock_load(&clock_base);
    const bool recall=!fresh && !sweep_only && clock_recalled && wifi_link_clock(&home);
    if(recall)estimated=(clock_base+home+(uint32_t)((start-sdr_cycles64())/75000))&0x1ffff;
    if(!br_page(&c,&local,&audio,(start/300000*4)&0xfffffff,estimated,page_map?24000:aimed?24576:fresh?16384:DIRECT_SLOTS))return;
    c.raw_voice=air_raw();
    c.wide_voice=lm_wide=wide_trial;
    c.focus=aimed || recall;c.blind=!aimed;
    unsigned sends=0,first=0,second=0,replies=0,peak=0,late=0,setup=0;
    int missed=0,min_lead=1250;
    unsigned nulls=0,requests=0,types=0;
    int rc=0;
    struct br_round plan;
    while(br_plan(&c,&plan)){
        enum br_state state=c.state;
        bool page=state==BR_PAGE;
        if(page && esp_sdr_share_active()){
            if(pace_on && c.elapsed>=BR_PAGE_KEEN?br_page_rest(c.elapsed,pace_on,pace_period,BR_PAGE_MOVE):
               c.blind?br_page_gentle(c.elapsed,c.aimed_at):br_page_pause(c.elapsed)){
                esp_sdr_share_give();
                while(sdr_cycles64()<start+(uint64_t)c.elapsed*75000){}
                br_finish(&c,false,NULL);
                continue;
            }
            esp_sdr_share_take();
        }
        if(lost_first && first==1 && !page){
            br_finish(&c,false,NULL);
            continue;
        }
        bool id_only=page || state==BR_FHS;
        // One ID per slot pair. Select alternating halves of the frequency
        // train but send at the first opportunity, leaving time for FHS.
        unsigned half=page?br_page_half(c.elapsed):0;
        uint64_t at=start+(uint64_t)c.elapsed*75000;
        struct bt_tx_report t={0};
        if(bt_tx_stage(plan.bits,plan.length,2402+plan.tx[half],&t)){
            rc=-41;break;
        }
        if(t.power_step!=expected_step() || t.air_cycles>400*240){rc=-41;break;}
        const uint8_t *expect=id_only?peer_id:my_id;
        int lead=(int32_t)(at-sdr_cycles64())/240;
        if(lead<min_lead)min_lead=lead;
        while(sdr_cycles64()+tx_lead(200)*240<at){}
        if(sdr_cycles64()+95*240>=at){
            late++;
            br_finish(&c,false,NULL);
            if(!page && !esp_sdr_share_active()){rc=-42;break;}
            continue;
        }
        rc=bt_tx_send((uint32_t)at,2402+plan.rx[half],&t);
        if(t.session_us>peak)peak=t.session_us;
        unsigned begin=(unsigned)((t.t_begin_done-t.t_begin_start)/240);
        if(begin>setup)setup=begin;
        if((page || esp_sdr_share_active()) && tx_skipped(rc,&t) && t.session_us<1500 &&
           ++missed<=(esp_sdr_share_active()?64:3)){
            br_finish(&c,false,NULL);
            continue;
        }
        if(rc || t.watchdog_fired || t.session_over_limit || !t.t_front_off ||
            t.t_front_off<t.t_front_on || (t.session_us>650 && !esp_sdr_share_active())){
            P("RAW stop rc=%d begin=%d fire=%d end=%d wd=%d session=%u\n",
              rc,t.rc_begin,t.rc_fire,t.rc_end,t.watchdog_fired,(unsigned)t.session_us);
            rc=-43;break;
        }
        sends++;
        struct esp_sdr_rx_burst b;
        uint64_t armed=0;
        // Page ID: 68. Initial POLL expects NULL: 126. The largest
        // feature exchange fits DM1 with 9 payload bytes (276 symbols).
        // Extra 22 us covers the search offsets and final slicer reads.
        unsigned width=id_only?68:(state==BR_POLL?126:276);
        rc=esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,(width+22)*16,&b,at+615*240,650,&armed);
        if(rc)break;
        bool good=armed<=at+625*240 && read_reply(RX_PAGE,&b,expect,width,packet,sizeof(packet),NULL);
        rx_count[RX_PAGE].n++;rx_count[RX_PAGE].filtered+=good;
        if(lost_id && state==BR_FHS)good=false;
        if(page_map && page){
            if(good && answer_n<128){
                answers[answer_n].tick=c.elapsed;answers[answer_n].channel=plan.tx[half];
                const unsigned level=br_magnitude(b.words,5);
                answers[answer_n++].level=level<255?level:255;
            }
            br_finish(&c,true,NULL);
            continue;
        }
        if(good && (page || state==BR_FHS) && answer_n<24){
            answers[answer_n].tick=c.elapsed;answers[answer_n].channel=plan.tx[half];
            answers[answer_n++].level=state==BR_FHS;            // 1: answered our FHS
        }
        struct br_rx response={c.elapsed+2+half,plan.rx[half],packet,width};
        if(good && !id_only){
            struct bt_header h;
            bool ok=false;
            bt_decode_header(packet+72,((c.start+c.elapsed+2)>>1)&63,local.uap,&h,&ok,NULL);
            if(ok)types|=1u<<h.type;
            if(ok && h.type==BT_TYPE_NULL){response.length=126;nulls++;}
        }
        if(br_finish(&c,true,good?&response:NULL)){
            if(page){first++;page_answer=response.tick-2-half;page_x=(c.frozen-1)&31;}
            else if(state==BR_FHS)second++;
            else replies++;
        }
        if(state==BR_FEATURES)requests++;
        // Once the new connection POLL has succeeded the central controls
        // when to poll again. Leave a spare slot pair for CRC and rendering.
        if(c.state==BR_FEATURES || c.state==BR_FEATURE_ACK)c.elapsed+=4;
        if(c.state==BR_NEEDS_SECURITY)break;
        if(replies>=2 && c.state==BR_PAGE)break;
    }
    linked=c.response_ok || page_map;
    for(unsigned i=0;i<answer_n;i++)
        P("RAW ANSWER ms=%u phase=%u channel=%u %s=%u k=%u\n",(unsigned)(answers[i].tick*5/16),
          (unsigned)((c.offset+c.start+answers[i].tick)%4096*5/16),answers[i].channel,page_map?"level":"fhs",answers[i].level,
          (unsigned)(((c.offset+c.start+answers[i].tick)>>12)&31));
    P("RAW CLOCK peer=%u offset=%u waited_ms=%u aimed=%d recalled=%d\n",(unsigned)(audio.clk27_2<<2),(unsigned)c.offset,
      fresh?(unsigned)((start-observed)/240000):0,aimed,recall);
    answer_n=0;
    clock_heard=first && c.response_ok;
    if(!rc && c.state==BR_NEEDS_SECURITY && c.response_ok)cadence(&c,start,my_id);
    if(clock_heard && wifi_link_clock(&home)){
        const uint32_t then=home-((uint32_t)((sdr_cycles64()-start)/75000)-page_answer);
        const uint32_t base=(c.start+page_answer+c.offset-then)&0x1ffff;
        P("RAW PEER clock=%u off=%d channel=%u after_ms=%u saved=%d\n",(unsigned)base,recall?(int)((base-clock_base+0x10000)&0x1ffff)-0x10000:0,
          page_x,(unsigned)(page_answer*5/16),clock_save(base));
    }
    P("RAW setup_us=%u missed=%d min_lead_us=%d nulls=%u types=%x requests=%u acked=%d\n",
      setup,missed,min_lead,nulls,types,requests,c.request_acked);
    rx_report();
    // Core Vol 2 Part C 3.3, bits 31 to 33 and 45 to 47: which eSCO packets the peer can take.
    if(c.remote_features[3]|c.remote_features[5])P("RAW voice packets ev3=%d ev4=%d ev5=%d 2ev3=%d 3ev3=%d edr3slot=%d\n",!!(c.remote_features[3]&128),
        !!(c.remote_features[4]&1),!!(c.remote_features[4]&2),!!(c.remote_features[5]&32),!!(c.remote_features[5]&64),!!(c.remote_features[5]&128));
    P("RAW link rc=%d sent=%u id=%u ack=%u acl=%u feature=%d late=%u peak_us=%u state=%u\n",
      rc,sends,first,second,replies,c.response_ok,late,peak,(unsigned)c.state);
    if(c.response_ok)P("RAW peer sco=%d cvsd=%d esco=%d ssp=%d\n",
        !!(c.remote_features[1]&8),!!(c.remote_features[2]&1),
        !!(c.remote_features[3]&128),!!(c.remote_features[6]&8));
}

// One 10 s search often hears nothing from a headset that is ready. Go on until it answers.
static void search(void){
    const bool sweep=sweep_only;
    for(unsigned i=0,pages=0;i<SEARCHES && !linked;i++,pages+=paged){
        sweep_only=sweep || pages>=2;           // in case the headset reports a wrong clock
        paged=false;observed=0;gain=30;
        if(i && esp_sdr_rx_set_gain(gain))break;
        probe(0,NULL);
    }
}
static bool command(char **w,int n){
    if(n==2 && !strcmp(w[0],"clock") && ready && !used){      // the clock a test peer had in an earlier call
        clock_base=(unsigned)atoi(w[1])&0x1ffff;clock_recalled=true;P("RAW clock\n");return true;
    }
    if(n==3 && !strcmp(w[0],"pace") && ready && !used && atoi(w[1])>=36 && atoi(w[2])>atoi(w[1]) && atoi(w[2])<=1024){
        pace_on=atoi(w[1])&~3;pace_period=atoi(w[2])&~3;P("RAW pace %u of %u\n",pace_on,pace_period);return true;
    }
    if(n==1 && !strcmp(w[0],"answers") && ready && !used && (answers=malloc(128*sizeof *answers))){page_map=true;P("RAW answers\n");return true;}
    if(n==1 && !strcmp(w[0],"sweep") && ready && !used){sweep_only=true;P("RAW sweep\n");return true;}
    if(n==1 && !strcmp(w[0],"compare") && ready && !used){compare_rx=true;P("RAW compare\n");return true;}
    if(n==1 && !strcmp(w[0],"wide") && ready && !used){
        lpf_wide=true;
        P("RAW wide rc=%d\n",esp_sdr_rx_set_lpf(0));
        return true;
    }
    if(n==1 && !strcmp(w[0],"filters") && ready && !used){lpf_trial=true;gain_trial=false;P("RAW filters\n");return true;}
    if(n==1 && !strcmp(w[0],"esco") && ready && !used){esco_trial=true;P("RAW esco\n");return true;}
    if(n==1 && !strcmp(w[0],"short") && ready && !used && esco_trial){esco_window=2;P("RAW short\n");return true;}
    if(n==1 && !strcmp(w[0],"second") && ready && !used && esco_trial){second_trial=true;P("RAW second\n");return true;}
    if(n==1 && !strcmp(w[0],"edges") && ready && !used){edges_trial=true;P("RAW edges\n");return true;}
    if(n==2 && !strcmp(w[0],"ballast") && ready && !used && atoi(w[1])>0){      // keep this much memory from Wi-Fi, to see how it copes
        const bool held=malloc((size_t)atoi(w[1]));
        P("RAW ballast held=%d free=%u\n",held,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        return held;
    }
    if(n>=1 && n<=3 && !strcmp(w[0],"double") && ready && !used && esco_trial &&
       !bt_tx_edr_init(WIDE_TABLE,BT_TX_EDR_WORDS)){
        edr_init(&wide_filter);
        wide_trial=true;
        if(n>1 && !strcmp(w[1],"hold") && esp_sdr_share_active() && wifi_hold_start(wifi_link_home()))turn_hold=true;
        if(n>2 && atoi(w[2])>=300 && atoi(w[2])<=4000)wide_close=atoi(w[2]);
        P("RAW double hold=%d close=%u\n",turn_hold,wide_close);
        return true;
    }
    if(n>=2 && n<=4 && !strcmp(w[0],"late") && ready && !used && esco_trial && atoi(w[1])>=2){
        late_every=atoi(w[1]);
        if(n>2 && !strcmp(w[2],"hold") && esp_sdr_share_active() && wifi_hold_start(wifi_link_home()))turn_hold=true;
        if(n>3 && atoi(w[3])>=300 && atoi(w[3])<=2500)late_close=atoi(w[3]);
        P("RAW late every=%u hold=%d close=%u\n",late_every,turn_hold,late_close);
        return true;
    }
    if(n==1 && !strcmp(w[0],"always") && ready && !used && esco_trial){repeat_all=true;P("RAW always\n");return true;}
    if(n==2 && !strcmp(w[0],"shift") && ready && !used && esco_trial && (atoi(w[1])==2 || atoi(w[1])==4)){
        esco_shift=atoi(w[1]);P("RAW shift %u\n",esco_shift);return true;
    }
    if(n==1 && !strcmp(w[0],"once") && ready && !used && esco_trial){esco_once=true;P("RAW once\n");return true;}
    if(n==1 && !strcmp(w[0],"pattern") && ready && !used){pattern=true;P("RAW pattern\n");return true;}
    if(n==2 && !strcmp(w[0],"minutes") && ready && !used && atoi(w[1])>=1 && atoi(w[1])<=10){
        minutes=atoi(w[1]);P("RAW minutes=%u\n",minutes);return true;
    }
    if(n==2 && !strcmp(w[0],"step") && ready && !used && atoi(w[1])>=0 && atoi(w[1])<=SCO_RF_STEP_MAX){
        fixed_step=sco_step=atoi(w[1]);P("RAW step=%d\n",sco_step);return true;
    }
    // turns <frames> [aim] [hold]: skip one voice frame in so many, if asked when a beacon is due. With hold
    // the access point keeps its frames until then.
    if(n>=2 && n<=4 && !strcmp(w[0],"turns") && ready && !used && atoi(w[1])>=8 && atoi(w[1])<=2000){
        turns=(struct wifi_turn){.every=atoi(w[1])};
        for(int i=2;i<n;i++){turns.aim|=!strcmp(w[i],"aim");turn_hold|=!strcmp(w[i],"hold");}
        if(turn_hold && (!esp_sdr_share_active() || !wifi_hold_start(wifi_link_home())))turn_hold=false;
        P("RAW turns every=%u aim=%d hold=%d\n",turns.every,turns.aim,turn_hold);return true;
    }
    if(n==1 && !strcmp(w[0],"lostfirst") && ready && !used){lost_first=true;P("RAW lostfirst\n");return true;}
    if(n==1 && !strcmp(w[0],"lostid") && ready && !used){lost_id=true;P("RAW lostid\n");return true;}
    if(n==1 && !strcmp(w[0],"brief") && ready && !used){brief=true;P("RAW brief\n");return true;}
    // bench <address> [key in HCI order]: a test peer until the next restart. The saved headset is left alone.
    if((n==2 || n==3) && !strcmp(w[0],"bench") && ready && !used && strlen(w[1])==12 &&
       strspn(w[1],"0123456789ABCDEFabcdef")==12 &&
       (n==2 || (strlen(w[2])==32 && strspn(w[2],"0123456789ABCDEFabcdef")==32))){
        uint8_t key[16];
        for(unsigned i=0;n==3 && i<16;i++){
            const char digits[3]={w[2][2*i],w[2][2*i+1],0};
            key[15-i]=strtoul(digits,NULL,16);
        }
        bond_bench(strtoull(w[1],NULL,16),n==3?key:NULL);
        ssp_clear(key,sizeof key);
        P("RAW bench known=%d\n",bond_known());
        return true;
    }
    if(n==1 && !strcmp(w[0],"hear") && ready && !used && (hear=calloc(HEAR_STEPS,sizeof *hear))){hear_trial=true;P("RAW hear\n");return true;}
    if(n==1 && !strcmp(w[0],"fixgain") && ready && !used){gain_fixed=true;P("RAW fixgain\n");return true;}
    if(n==1 && !strcmp(w[0],"gains") && ready && !used){gain_trial=true;lpf_trial=false;P("RAW gains\n");return true;}
    if(n==1 && !strcmp(w[0],"replay") && !used && echo.ready){echo.replay=true;P("RAW replay\n");return true;}
    if(n==1 && !strcmp(w[0],"echo") && !used && !mix_trial && !echo.ready){
        const bool ok=echo_begin();
        P("RAW echo ready=%d free=%u\n",ok,(unsigned)esp_get_free_heap_size());
        if(!ok)used=true;           // don't let the next command run a different trial
        return ok;
    }
    if(n==1 && !strcmp(w[0],"mix") && !used && !echo.ready){
        mix_trial=true;
#ifdef BRLAB_VOICE_CLIP
        P("RAW mix clip_ms=%u\n",(unsigned)(clip_end-clip_start)/16);
#else
        P("RAW mix clip_ms=0\n");
#endif
        return true;
    }
    if(n==1 && (!strcmp(w[0],"refresh") || !strcmp(w[0],"scofresh") || !strcmp(w[0],"freshlong") || !strcmp(w[0],"freshtalk") || !strcmp(w[0],"freshmax")) && ready && !used && bond_known()){
        max_trial=!strcmp(w[0],"freshmax");
        talk_trial=!strcmp(w[0],"freshtalk");
        long_trial=talk_trial || !strcmp(w[0],"freshlong");
        voice=calltest=scotest=max_trial || long_trial || !strcmp(w[0],"scofresh");
        if(!select_sco_power())return false;
        used=resume=refresh=true;
        wanted_peer=bond_address();
        search();
        pairing_end();
        return true;
    }
    if(n==1 && (!strcmp(w[0],"resume") || !strcmp(w[0],"voice") || !strcmp(w[0],"calltest") ||
       !strcmp(w[0],"scotest") || !strcmp(w[0],"scolong") || !strcmp(w[0],"scotalk") || !strcmp(w[0],"scomax") || !strcmp(w[0],"hv2")) && ready && !used && bond_known()){
        hv2_trial=!strcmp(w[0],"hv2");
        max_trial=!strcmp(w[0],"scomax");
        talk_trial=!strcmp(w[0],"scotalk");
        long_trial=talk_trial || !strcmp(w[0],"scolong");
        scotest=max_trial || hv2_trial || long_trial || !strcmp(w[0],"scotest");
        calltest=scotest || !strcmp(w[0],"calltest");
        voice=calltest || !strcmp(w[0],"voice");
        uint64_t peer=bond_address();
        if(!peer)return false;
        if(!select_sco_power())return false;
        audio=(struct bt_fhs){.nap=peer>>32,.uap=peer>>24,.lap=peer&0xffffff,.sr=1};
        used=resume=paged=true;
        connect_trial();
        pairing_end();
        return true;
    }
    if(n==3 && ready && !used && strlen(w[1])==6 && strlen(w[2])<=26 && strlen(w[2]) &&
       (bond_known()?(!strcmp(w[0],"repair") || !strcmp(w[0],"repairtone") || !strcmp(w[0],"repairlong") || !strcmp(w[0],"repairtalk") || !strcmp(w[0],"repairmax")):
        (!strcmp(w[0],"headset") || !strcmp(w[0],"pair")))){
        if(strspn(w[1],"0123456789ABCDEFabcdef")!=6)return false;
        unsigned long cod=strtoul(w[1],NULL,16);
        if((cod&0x1f00)!=0x0400)return false;
        persist=strcmp(w[0],"headset")!=0;
        max_trial=!strcmp(w[0],"repairmax");
        talk_trial=!strcmp(w[0],"repairtalk");
        long_trial=talk_trial || !strcmp(w[0],"repairlong");
        voice=calltest=scotest=max_trial || long_trial || !strcmp(w[0],"repairtone");
        if(!select_sco_power())return false;
        used=true;
        for(unsigned i=0;i<SEARCHES && !linked;i++){
            paged=false;observed=0;gain=30;
            if(i && esp_sdr_rx_set_gain(gain))break;
            probe(cod,w[2]);
        }
        pairing_end();
        return true;
    }
    // air <address> <step or 0>: call a bench peer directly. See tools/air_peer.py.
    // airfind does the same after searching for it, as with a headset.
    if(n==3 && (!strcmp(w[0],"air") || !strcmp(w[0],"airfind")) && ready && !used && strlen(w[1])==12 &&
       strspn(w[1],"0123456789ABCDEFabcdef")==12 && atoi(w[2])>=0 && atoi(w[2])<=SCO_RF_STEP_MAX){
        uint64_t peer=strtoull(w[1],NULL,16);
        air_fixed=atoi(w[2]);
        air=voice=calltest=scotest=long_trial=talk_trial=true;
        sco_step=air_fixed?air_fixed:8;     // the peer may sit behind a desk
        if(!select_sco_power())return false;
        audio=(struct bt_fhs){.nap=peer>>32,.uap=peer>>24,.lap=peer&0xffffff,.sr=1};
        used=paged=true;
        wanted_peer=peer;
        refresh=!strcmp(w[0],"airfind");
        if(refresh)search();
        else connect_trial();
        pairing_end();
        return true;
    }
    if(n==3 && !strcmp(w[0],"wifiset") && !used && !ready){
        P("RAW wifiset rc=%d\n",wifi_link_save(w[1],w[2]));
        return true;
    }
    if(n==3 && !strcmp(w[0],"wifiload") && ready && !used && esp_sdr_share_active()){
        wifi_load_start(w[1]);
        wifi_load_mode(atoi(w[2]));
        P("RAW rates=%d\n",wifi_rates_start());
        return true;
    }
    if(!strcmp(w[0],"hold") && n>=2 && n<=3 && ready && !used && esp_sdr_share_active()){
        used=true;
        const int runs=n==3?atoi(w[2]):10;
        hold_trial(w[1],runs>0 && runs<10?runs:10);
        return true;
    }
    if(!strcmp(w[0],"share") && n<=2 && ready && !used && esp_sdr_share_active()){
        used=true;
        share_trial(n==2?w[1]:NULL);
        return true;
    }
    bool wifi=!strcmp(w[0],"wifiprepare");
    if(((n==1 && !strcmp(w[0],"prepare")) || (n<=2 && wifi)) && !used && !ready){
        int rc=prepare(wifi,n==2?atoi(w[1]):3);
        ready=!rc;
        used=!!rc;
        P("RAW prepare rc=%d free=%u block=%u\n",rc,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        return true;
    }
    if(n!=1)return false;
    if(!strcmp(w[0],"inquire") && ready && !used){
        used=true;
        probe(0,NULL);
        return true;
    }
    return false;
}
static bool run(char **w,int n){
    bool known=command(w,n);
    if(used)echo_wipe();
    if(esp_sdr_share_active()){
        esp_sdr_share_give();
        if(!wifi_ms[1])wifi_mark(0);
        wifi_print();
        wifi_mark(-1);
    }
    return known;
}
static void worker(void *arg) {
    static const struct lab_shell lab={"Classic-Headset-1",run};
    lab_shell_run(&lab);
}
void app_main(void) {
    sdr_os_init();
    esp_log_set_vprintf(sdr_console_vprintf);
    if(xTaskCreatePinnedToCore(worker,"inquiry",16384,NULL,5,NULL,1)!=pdPASS)
        P("RAW allocation failed\n");
}
