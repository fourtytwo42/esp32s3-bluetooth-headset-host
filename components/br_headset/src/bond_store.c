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
static struct br_proof proof;
struct br_proof *auth_session(void){return &proof;}

static esp_err_t read_blob(struct bond_blob *b){
    nvs_handle_t handle;
    esp_err_t err=nvs_open("br_lab",NVS_READONLY,&handle);
    if(err!=ESP_OK)return err;
    size_t len=sizeof *b;
    err=nvs_get_blob(handle,"headset1",b,&len);
    nvs_close(handle);
    if(err==ESP_OK && len!=sizeof *b)return ESP_ERR_INVALID_SIZE;
    return err;
}
// Called with the hardware entropy source enabled, before the PHY starts.
bool bond_prepare(void){
    if(!br_auth_kat() || !br_cipher_kat() || esp_read_mac(local,ESP_MAC_BT)!=ESP_OK || nvs_flash_init()!=ESP_OK)
        return false;
    esp_fill_random(proof.challenge,sizeof proof.challenge);
    esp_fill_random(proof.enc_random,sizeof proof.enc_random);
    if(bench)return true;           // a test peer stays until the restart
    esp_err_t r=read_blob(&blob);
    if(r==ESP_ERR_NVS_NOT_FOUND){
        nvs_stats_t stats;
        esp_fill_random(blob.nonce,sizeof blob.nonce);
        return nvs_get_stats(NULL,&stats)==ESP_OK && stats.free_entries>=16;
    }
    if(r!=ESP_OK || !bond_crypt(false,&blob,&saved,bond_wrap,local))return false;
    // A replacement must never reuse the old AES-CCM nonce.
    esp_fill_random(blob.nonce,sizeof blob.nonce);
    known=true;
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
uint64_t bond_address(void){
    uint64_t value=0;
    if(known)for(int i=0;i<6;i++)value=(value<<8)|saved.address[i];
    return value;
}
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
    if(bench)return !memcmp(saved.address,s->remote,6);     // never touch the saved headset
    struct bond_blob check={0};
    if(known){
        if(memcmp(saved.address,s->remote,6) || read_blob(&check)!=ESP_OK ||
           !memcmp(check.nonce,blob.nonce,sizeof blob.nonce) ||
           memcmp(check.sealed,blob.sealed,sizeof blob.sealed))return false;
    }else if(read_blob(&check)!=ESP_ERR_NVS_NOT_FOUND)return false;
    struct bond_data record,verified={0};
    memcpy(record.address,s->remote,6);
    memcpy(record.key,s->key,16);
    bool ok=bond_crypt(true,&blob,&record,bond_wrap,local);
    nvs_handle_t handle;
    if(ok && nvs_open("br_lab",NVS_READWRITE,&handle)==ESP_OK){
        ok=nvs_set_blob(handle,"headset1",&blob,sizeof blob)==ESP_OK && nvs_commit(handle)==ESP_OK;
        nvs_close(handle);
    }else ok=false;
    if(ok)ok=read_blob(&check)==ESP_OK && bond_crypt(false,&check,&verified,bond_wrap,local)
             && !memcmp(&verified,&record,sizeof record);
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
    known=false;
}
struct clock_note { uint8_t address[6]; uint16_t spare; uint32_t base; };
bool clock_load(uint32_t *base){
    nvs_handle_t handle;
    struct clock_note n;
    size_t len=sizeof n;
    if(!known || bench || nvs_open("br_clock",NVS_READONLY,&handle)!=ESP_OK)return false;
    const esp_err_t err=nvs_get_blob(handle,"headset1",&n,&len);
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
    const bool ok=nvs_set_blob(handle,"headset1",&n,sizeof n)==ESP_OK && nvs_commit(handle)==ESP_OK;
    nvs_close(handle);
    return ok;
}
