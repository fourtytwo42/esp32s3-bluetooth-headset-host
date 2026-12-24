// SPDX-License-Identifier: AGPL-3.0-or-later
// Dedicated lab namespace. Never erase or reinitialize the user's NVS.
#include "bond_record.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "auth_link.h"
#include "bond_store.h"
#include "br_cipher.h"
#include "private_wrap.h"
#include "br_headset_bench.h"
#include <stdlib.h>

static struct bond_blob blob;
static uint8_t local[6];
static struct bond_data saved;
static bool known,bench;
static bool held;               // the record of this slot is in use, and in `saved`
static int slot;
static bool adding;
static char adding_name[sizeof ((struct br_headset_device *)0)->name];
static struct br_proof proof;
struct br_proof *auth_session(void){return &proof;}

// The first record and the namespaces have the names they had when there was one record.
static const char *const slot_key[]={"headset1","headset2","headset3","headset4"},*const slot_name[]={"name1","name2","name3","name4"};
_Static_assert(sizeof slot_key/sizeof *slot_key==BR_HEADSET_MOST,"one key each");
static esp_err_t read_slot(int i,struct bond_blob *b){
    nvs_handle_t handle;
    esp_err_t err=nvs_open("br_lab",NVS_READONLY,&handle);
    if(err!=ESP_OK)return err;
    size_t len=sizeof *b;
    err=nvs_get_blob(handle,slot_key[i],b,&len);
    nvs_close(handle);
    if(err==ESP_OK && len!=sizeof *b)return ESP_ERR_INVALID_SIZE;
    return err;
}
static bool open_slot(int i,struct bond_blob *b,struct bond_data *plain){
    return read_slot(i,b)==ESP_OK && bond_crypt(false,b,plain,bond_wrap,local);
}
static uint64_t address_of(const struct bond_data *d){
    uint64_t value=0;
    for(int i=0;i<6;i++)value=(value<<8)|d->address[i];
    return value;
}
static int chosen_slot(void){
    nvs_handle_t handle;
    uint8_t n=0;
    if(nvs_open("br_clock",NVS_READONLY,&handle)!=ESP_OK)return 0;
    if(nvs_get_u8(handle,"chosen",&n)!=ESP_OK || n>=BR_HEADSET_MOST)n=0;
    nvs_close(handle);
    return n;
}
static bool choose_slot(int i){
    nvs_handle_t handle;
    if(chosen_slot()==i)return true;
    if(nvs_open("br_clock",NVS_READWRITE,&handle)!=ESP_OK)return false;
    const bool ok=nvs_set_u8(handle,"chosen",i)==ESP_OK && nvs_commit(handle)==ESP_OK;
    nvs_close(handle);
    return ok;
}
static bool room(void){
    nvs_stats_t stats;
    return nvs_get_stats(NULL,&stats)==ESP_OK && stats.free_entries>=16;
}
// Called with the hardware entropy source enabled, before the PHY starts.
bool bond_prepare(void){
    if(!br_auth_kat() || !br_cipher_kat() || esp_read_mac(local,ESP_MAC_BT)!=ESP_OK || nvs_flash_init()!=ESP_OK)
        return false;
    esp_fill_random(proof.challenge,sizeof proof.challenge);
    esp_fill_random(proof.enc_random,sizeof proof.enc_random);
    if(bench)return true;           // a test peer stays until the restart
    adding=known=held=false;
    const int chosen=chosen_slot();
    for(int i=0,bad=0;;i++){
        slot=i?(i-1<chosen?i-1:i):chosen;           // the chosen one, then the others in order
        if(i==BR_HEADSET_MOST){
            slot=0;
            esp_fill_random(blob.nonce,sizeof blob.nonce);
            return !bad && room();
        }
        const esp_err_t r=read_slot(slot,&blob);
        if(r==ESP_ERR_NVS_NOT_FOUND)continue;
        if(r==ESP_OK && bond_crypt(false,&blob,&saved,bond_wrap,local))break;
        bad++;
    }
    // A replacement must never reuse the old AES-CCM nonce.
    esp_fill_random(blob.nonce,sizeof blob.nonce);
    known=held=true;
    return true;
}
bool bond_new(uint64_t address,const char *name){
    if(bench)return known?address==address_of(&saved):address==address_of(&saved) && address;
    int empty=-1;
    known=held=false;
    for(slot=0;slot<BR_HEADSET_MOST && !held;slot++){
        const esp_err_t r=read_slot(slot,&blob);
        if(r==ESP_ERR_NVS_NOT_FOUND){if(empty<0)empty=slot;}
        else if(r==ESP_OK && bond_crypt(false,&blob,&saved,bond_wrap,local) && address_of(&saved)==address)held=true;
    }
    if(held)slot--;
    else if(empty<0 || !room())return false;
    else{
        slot=empty;
        ssp_clear(&saved,sizeof saved);
    }
    esp_fill_random(blob.nonce,sizeof blob.nonce);
    adding=true;
    strlcpy(adding_name,name,sizeof adding_name);
    return true;
}
bool bond_known(void){return known;}
bool bond_is_bench(void){return bench;}
void bond_bench(uint64_t address,const uint8_t key[16]){
    bench=true;known=key!=NULL;
    ssp_clear(&saved,sizeof saved);
    ssp_clear(&blob,sizeof blob);
    for(int i=0;i<6;i++)saved.address[i]=address>>(40-8*i);
    if(key)memcpy(saved.key,key,16);
}
bool br_headset_bench(const char *address,const char *key){
    static const char hex[]="0123456789ABCDEFabcdef";
    if(strlen(address)!=12 || strspn(address,hex)!=12 || (key && (strlen(key)!=32 || strspn(key,hex)!=32)))return false;
    uint8_t value[16];
    for(unsigned i=0;key && i<16;i++){
        const char digits[3]={key[2*i],key[2*i+1],0};
        value[15-i]=strtoul(digits,NULL,16);
    }
    bond_bench(strtoull(address,NULL,16),key?value:NULL);
    ssp_clear(value,sizeof value);
    return true;
}
uint64_t bond_address(void){return known?address_of(&saved):0;}
bool bond_resume(struct ssp *s,uint64_t own,uint64_t peer){
    if(!known || peer!=bond_address() || s->phase!=SSP_IDLE)return false;
    uint64_t id=0;
    for(int i=0;i<6;i++)id=(id<<8)|local[i];
    if(own!=id)return false;
    memcpy(s->local,local,6);
    memcpy(s->remote,saved.address,6);
    memcpy(s->key,saved.key,16);
    s->phase=SSP_KEY_READY;
    return true;
}
// Called only after radio scheduling has stopped and peer proof verified.
bool bond_commit(const struct ssp *s){
    if(s->phase!=SSP_KEY_READY || proof.phase!=AUTH_FINISHED || s->local_auth!=2 ||
       memcmp(local,s->local,6) || (s->io[0]!=2 && s->io[0]!=4))return false;
    if(bench){                                              // never touch the saved headsets
        if(memcmp(saved.address,s->remote,6))return false;
        memcpy(saved.key,s->key,16);
        return known=true;
    }
    struct bond_blob check={0};
    if(held){
        if(memcmp(saved.address,s->remote,6) || read_slot(slot,&check)!=ESP_OK ||
           !memcmp(check.nonce,blob.nonce,sizeof blob.nonce) ||
           memcmp(check.sealed,blob.sealed,sizeof blob.sealed))return false;
    }else if(read_slot(slot,&check)!=ESP_ERR_NVS_NOT_FOUND)return false;
    struct bond_data record,verified={0};
    memcpy(record.address,s->remote,6);
    memcpy(record.key,s->key,16);
    bool ok=bond_crypt(true,&blob,&record,bond_wrap,local);
    nvs_handle_t handle;
    if(ok && nvs_open("br_lab",NVS_READWRITE,&handle)==ESP_OK){
        ok=nvs_set_blob(handle,slot_key[slot],&blob,sizeof blob)==ESP_OK && nvs_commit(handle)==ESP_OK;
        nvs_close(handle);
    }else ok=false;
    if(ok)ok=open_slot(slot,&check,&verified) && !memcmp(&verified,&record,sizeof record);
    if(ok && adding){               // so that its first call follows at once
        memcpy(&saved,&record,sizeof saved);
        known=held=true;
        choose_slot(slot);
        if(nvs_open("br_clock",NVS_READWRITE,&handle)==ESP_OK){
            nvs_erase_key(handle,slot_key[slot]);           // the clock of whoever was here before
            nvs_set_str(handle,slot_name[slot],adding_name);
            nvs_commit(handle);
            nvs_close(handle);
        }
    }
    ssp_clear(&record,sizeof record);
    ssp_clear(&verified,sizeof verified);
    return ok;
}
void bond_clear_ram(void){
    ssp_clear(&proof,sizeof proof);
#ifndef CONFIG_BR_HEADSET_LAB
    if(bench)return;                // for the next call
#endif
    ssp_clear(&saved,sizeof saved);
    ssp_clear(&blob,sizeof blob);
    known=held=adding=false;
}
static bool ready(void){return esp_read_mac(local,ESP_MAC_BT)==ESP_OK && nvs_flash_init()==ESP_OK;}
unsigned bond_list(struct br_headset_device *out,unsigned most){
    unsigned n=0;
    struct bond_blob b;
    struct bond_data d={0};
    if(bench){
        if(known && most)out[n++]=(struct br_headset_device){.address=address_of(&saved),.name="Test headset",.chosen=true};
        return n;
    }
    if(!ready())return 0;
    const int chosen=chosen_slot();
    bool any=false;
    for(int i=0;i<BR_HEADSET_MOST && n<most;i++){
        if(!open_slot(i,&b,&d))continue;
        struct br_headset_device *to=&out[n++];
        *to=(struct br_headset_device){.address=address_of(&d),.chosen=i==chosen};
        any|=to->chosen;
        ssp_clear(&d,sizeof d);
        nvs_handle_t handle;
        size_t len=sizeof to->name;
        if(nvs_open("br_clock",NVS_READONLY,&handle)==ESP_OK){
            if(nvs_get_str(handle,slot_name[i],to->name,&len)!=ESP_OK)to->name[0]=0;
            nvs_close(handle);
        }
    }
    if(n && !any)out[0].chosen=true;            // as in bond_prepare()
    return n;
}
static int slot_of(uint64_t address){
    struct bond_blob b;
    struct bond_data d={0};
    if(!ready())return -1;
    for(int i=0;i<BR_HEADSET_MOST;i++)if(open_slot(i,&b,&d)){
        const bool same=address_of(&d)==address;
        ssp_clear(&d,sizeof d);
        if(same)return i;
    }
    return -1;
}
bool bond_use(uint64_t address){
    if(bench)return known && address==address_of(&saved);
    const int i=slot_of(address);
    return i>=0 && choose_slot(i);
}
bool bond_forget(uint64_t address){
    nvs_handle_t handle;
    if(bench){
        if(!known || address!=address_of(&saved))return false;
        ssp_clear(saved.key,sizeof saved.key);
        known=false;
        return true;
    }
    const int i=slot_of(address);
    if(i<0 || nvs_open("br_lab",NVS_READWRITE,&handle)!=ESP_OK)return false;
    const bool ok=nvs_erase_key(handle,slot_key[i])==ESP_OK && nvs_commit(handle)==ESP_OK;
    nvs_close(handle);
    if(ok && nvs_open("br_clock",NVS_READWRITE,&handle)==ESP_OK){
        nvs_erase_key(handle,slot_key[i]);
        nvs_erase_key(handle,slot_name[i]);
        nvs_commit(handle);
        nvs_close(handle);
    }
    return ok;
}
struct clock_note { uint8_t address[6]; uint16_t spare; uint32_t base; };
bool clock_load(uint32_t *base){
    nvs_handle_t handle;
    struct clock_note n;
    size_t len=sizeof n;
    if(!known || bench || nvs_open("br_clock",NVS_READONLY,&handle)!=ESP_OK)return false;
    const esp_err_t err=nvs_get_blob(handle,slot_key[slot],&n,&len);
    nvs_close(handle);
    if(err!=ESP_OK || len!=sizeof n || memcmp(n.address,saved.address,6) || n.base>0x1ffff)return false;
    *base=n.base;
    return true;
}
// Spare the flash: a change of less than 50 ms does not matter.
bool clock_save(uint32_t base){
    uint32_t old;
    if(!known || bench || base>0x1ffff)return false;
    if(clock_load(&old) && ((base-old+160)&0x1ffff)<=320)return true;
    nvs_handle_t handle;
    struct clock_note n={.base=base};
    memcpy(n.address,saved.address,6);
    if(nvs_open("br_clock",NVS_READWRITE,&handle)!=ESP_OK)return false;
    const bool ok=nvs_set_blob(handle,slot_key[slot],&n,sizeof n)==ESP_OK && nvs_commit(handle)==ESP_OK;
    nvs_close(handle);
    return ok;
}
