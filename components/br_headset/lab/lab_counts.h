// SPDX-License-Identifier: AGPL-3.0-or-later
// What Wi-Fi did meanwhile. Included once, by headset_call.c.
#pragma once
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
