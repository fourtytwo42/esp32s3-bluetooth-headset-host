// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_bb.h"
#include <string.h>

// Only a complete, CRC-checked name can qualify a discovered audio device.
// Longer DM3/DH3/DM5/DH5 packets are reported as unsupported.
// The start of a DM3, DH3, DM5 or DH5 packet, which some controllers always use here. Its CRC lies
// beyond the capture, so this suits only an exact comparison with an expected name.
static inline size_t long_eir_start(const uint8_t *bits,size_t n,uint8_t seed,unsigned type,
                                    uint8_t *data,size_t cap){
    uint8_t info[400]={0},skip[18]={0};
    size_t have=n-126;
    if(type==10 || type==14){
        have=have/15*15;
        size_t blocks=0;
        while(15*blocks<have && !bt_fec23_decode(bits+126+15*blocks,15,info+10*blocks,NULL))blocks++;
        have=10*blocks;             // up to the first block that can't be corrected
    }else if(type==11 || type==15)memcpy(info,bits+126,have);
    else return 0;
    if(have<24)return 0;
    struct bt_whitener w;
    bt_whitener_init(&w,seed);
    bt_whitener_apply(&w,skip,18);
    bt_whitener_apply(&w,info,have);
    if(info[0]!=0 || info[1]!=1)return 0;       // LLID 2
    size_t length=0,size=have/8-2;
    for(int i=0;i<10;i++)length|=(size_t)info[3+i]<<i;
    if(size>length)size=length;
    if(size>cap)size=cap;
    for(size_t i=0;i<size;i++){
        data[i]=0;
        for(int k=0;k<8;k++)data[i]|=info[16+8*i+k]<<k;
    }
    return size;
}
static inline bool short_eir_name(const uint8_t *bits,size_t n,uint8_t seed,
                                  char *out,size_t cap) {
    uint8_t llid,data[32],ac[72];
    struct bt_header h;
    size_t size=0;
    bool ok=false;
    if(!out || !cap)return false;
    *out=0;
    if(!bits || n<126 || n>400)return false;
    bt_access_code(BT_LAP_GIAC,ac);
    if(memcmp(bits,ac,sizeof(ac)))return false;
    bt_decode_header(bits+72,seed,BT_DCI,&h,&ok,NULL);
    if(!ok || h.lt_addr)return false;
    const bool part=h.type>=10;
    if(part){
        size=long_eir_start(bits,n,seed,h.type,data,sizeof data);
        if(!size)return false;
    }else if(!bt_decode_acl(bits+72,n-72,&h,BT_DCI,seed,
        &llid,data,&size,&ok) || !ok || llid!=2 || size>sizeof(data))return false;
    const uint8_t *name=NULL;
    size_t length=0;
    for(size_t i=0;i<size && data[i];){
        unsigned span=data[i++];
        if(span>size-i){
            if(part)break;      // the rest was not captured
            return false;
        }
        if(data[i]==9){
            if(name || span<2 || span>cap)return false;
            name=data+i+1;
            length=span-1;
            if(memchr(name,0,length))return false;
        }
        i+=span;
    }
    if(!name)return false;
    memcpy(out,name,length);
    out[length]=0;
    return true;
}
