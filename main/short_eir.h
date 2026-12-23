// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_bb.h"
#include <string.h>

// Only a complete, CRC-checked name can qualify a discovered audio device.
// Longer DM3/DH3/DM5/DH5 packets are reported as unsupported.
static inline bool short_eir_name(const uint8_t *bits,size_t n,uint8_t seed,
                                  char *out,size_t cap) {
    uint8_t llid,data[27],ac[72];
    struct bt_header h;
    size_t size=0;
    bool ok=false;
    if(!out || !cap)return false;
    *out=0;
    if(!bits || n<126 || n>400)return false;
    bt_access_code(BT_LAP_GIAC,ac);
    if(memcmp(bits,ac,sizeof(ac)))return false;
    bt_decode_header(bits+72,seed,BT_DCI,&h,&ok,NULL);
    if(!ok || h.lt_addr || !bt_decode_acl(bits+72,n-72,&h,BT_DCI,seed,
        &llid,data,&size,&ok) || !ok || llid!=2 || size>sizeof(data))return false;
    const uint8_t *name=NULL;
    size_t length=0;
    for(size_t i=0;i<size && data[i];){
        unsigned span=data[i++];
        if(span>size-i)return false;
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
