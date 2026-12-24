// SPDX-License-Identifier: AGPL-3.0-or-later
// Trials on a bench, driven by console commands. Included once, at the end of headset_call.c, whose switches they set.
#pragma once
#include "bond_store.h"
#include "br_headset_bench.h"
int pairing_check(void);
static int prepare(bool wifi,unsigned options){
    if(pairing_check())return -9;
    if(wifi){
        int rc=wifi_link_start(options);
        P("RAW wifi rc=%d mhz=%u rssi=%d\n",rc,(unsigned)wifi_link_mhz(),wifi_link_rssi());
        if(rc)return -8;
    }
    return radio_start(wifi);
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
    if((n==2 || n==3) && !strcmp(w[0],"bench") && ready && !used){
        if(!br_headset_bench(w[1],n==3?w[2]:NULL))return false;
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
bool br_headset_lab_run(char **w,int n){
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
