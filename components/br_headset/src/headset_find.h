// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of headset_call.c: which headsets can be paired with, and pairing with one of them.
#pragma once
enum { FOUND_MOST=8 };
static struct found { struct bt_fhs fhs; char name[32]; } found[FOUND_MOST];
static unsigned found_n;
static struct found *found_get(uint64_t address){
    for(unsigned i=0;i<found_n;i++)if(addr48(&found[i].fhs)==address)return &found[i];
    return NULL;
}
unsigned headset_found(struct br_headset_device *out,unsigned most){
    unsigned n=0;
    for(;n<most && n<found_n;n++){
        out[n]=(struct br_headset_device){.address=addr48(&found[n].fhs),.class_of_device=found[n].fhs.class_of_device};
        memcpy(out[n].name,found[n].name,sizeof out[n].name);
    }
    return n;
}
// Asks who is there, and lists the audio devices that answer. With an address it ends as soon as that one answers, and
// leaves its clock for connect_trial(). The timing is that of the lab's probe().
static int find(uint64_t wanted,unsigned seconds){
    const uint64_t start=sdr_cycles64();
    uint8_t bits[366];
    int rc=0;
    esp_sdr_share_take();
    sdr_busy_wait_us(ESP_SDR_SHARE_GUARD_US);
    for(unsigned j=1;!stopped() && sdr_cycles64()-start<seconds*240000000ULL;j++){
        if(!(j%1024)){
            static const uint8_t gains[]={30,40,20,40};
            gain=gains[j/1024%4];
            if(esp_sdr_rx_set_gain(gain))return -24;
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
        if(bt_tx_stage(id,68,tx[x],&t) || t.power_step!=expected_step() || t.air_cycles>100*240)return -20;
        while(sdr_cycles64()<(uint64_t)turn*BR_INQUIRY_TURN_CYCLES){}
        rc=bt_tx_send(0,rx[x],&t);
        if(rc || t.watchdog_fired || t.session_over_limit || !t.t_front_off || t.t_front_off<t.t_front_on)return -21;
        // Subtract modulo 2^32 so a CCOUNT wrap can't move the receive slot.
        const uint64_t target=t.t_end_done-(uint32_t)(t.t_end_done-t.target_cycle);
        if(t.t_end_done-target>=615*240)continue;       // a task or an interrupt came between
        struct esp_sdr_rx_burst b;
        uint64_t armed=0;
        if(esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS,6208,&b,target+615*240,650,&armed))return -23;
        if(armed>target+625*240)continue;
        struct bt_header h;
        struct bt_fhs f;
        uint8_t uap,seed;
        if(!read_reply(RX_SEARCH,&b,id,366,bits,sizeof bits,NULL) || !bt_decode_fhs(bits+72,294,&h,&f,&uap,&seed) ||
           uap!=BT_DCI || h.lt_addr || f.lt_addr || (f.class_of_device&0x1f00)!=0x0400 || !addr48(&f))continue;
        const unsigned level=br_magnitude(b.words,20);          // before the name reuses the buffer
        struct found *to=found_get(addr48(&f));
        if(!to){
            if(found_n==FOUND_MOST)continue;
            to=&found[found_n++];
            to->name[0]=0;
        }
        to->fhs=f;
        if(f.eir && !to->name[0]){
            char name[sizeof to->name];
            if(eir_name(target+1875*240,seed,name,sizeof name))memcpy(to->name,name,sizeof name);
        }
        if(wanted && addr48(&f)==wanted){
            discovery_level=level;
            audio=f;
            observed=target+625*240;
            return 0;
        }
    }
    return 0;
}
// The headset has to answer again, which gives a fresh clock. A few that listen rarely miss the first connection.
static void find_and_pair(struct live_audio *l){
    for(unsigned i=0;i<4 && !linked && !stopped();i++){
        observed=0;gain=30;
        if(esp_sdr_rx_set_gain(gain) || find(l->address,15)){l->end=BR_HEADSET_END_RADIO;return;}
        if(observed)connect_trial();
        else i++;
    }
}
