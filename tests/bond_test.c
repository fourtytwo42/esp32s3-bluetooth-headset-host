// SPDX-License-Identifier: AGPL-3.0-or-later
// Several saved headsets: adding, replacing, choosing and forgetting, with a pretend flash.
#include "nvs.h"
#include "bond_record.h"
#include "bond_store.h"
#include "br_headset_bench.h"
#include <assert.h>
#include <stdio.h>
static struct entry { char space[16],key[16]; uint8_t data[64]; size_t len; bool used; } flash[64];
static const char *spaces[]={"br_lab","br_clock"};
static bool broken;             // the next write fails
static struct entry *at(nvs_handle_t h,const char *key,bool make){
    for(int i=0;i<64;i++)if(flash[i].used && !strcmp(flash[i].space,spaces[h]) && !strcmp(flash[i].key,key))return &flash[i];
    for(int i=0;make && i<64;i++)if(!flash[i].used){
        flash[i].used=true;strcpy(flash[i].space,spaces[h]);strcpy(flash[i].key,key);return &flash[i];
    }
    return NULL;
}
esp_err_t nvs_open(const char *space,int mode,nvs_handle_t *out){(void)mode;*out=strcmp(space,"br_lab")!=0;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *len){
    struct entry *e=at(h,key,false);
    if(!e)return ESP_ERR_NVS_NOT_FOUND;
    if(e->len>*len)return ESP_ERR_INVALID_SIZE;
    memcpy(out,e->data,*len=e->len);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *in,size_t len){
    if(broken)return broken=false,-1;
    struct entry *e=at(h,key,true);
    memcpy(e->data,in,e->len=len);
    return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h,const char *key,char *out,size_t *len){return nvs_get_blob(h,key,out,len);}
esp_err_t nvs_set_str(nvs_handle_t h,const char *key,const char *in){return nvs_set_blob(h,key,in,strlen(in)+1);}
esp_err_t nvs_get_u8(nvs_handle_t h,const char *key,uint8_t *out){size_t n=1;return nvs_get_blob(h,key,out,&n);}
esp_err_t nvs_set_u8(nvs_handle_t h,const char *key,uint8_t in){return nvs_set_blob(h,key,&in,1);}
esp_err_t nvs_erase_key(nvs_handle_t h,const char *key){struct entry *e=at(h,key,false);if(!e)return ESP_ERR_NVS_NOT_FOUND;e->used=false;return ESP_OK;}
esp_err_t nvs_get_stats(const char *part,nvs_stats_t *out){(void)part;out->free_entries=100;return ESP_OK;}

static struct ssp proven(uint64_t address,uint8_t key){
    struct ssp s={.phase=SSP_KEY_READY,.local={2,0,0,0,0,1},.local_auth=2,.io={4}};
    for(int i=0;i<6;i++)s.remote[i]=address>>(40-8*i);
    memset(s.key,key,16);
    return s;
}
static bool pair(uint64_t address,uint8_t key,const char *name){
    assert(bond_prepare());
    bool ok=bond_new(address,name);
    if(ok){
        struct ssp s=proven(address,key);
        assert(!bond_known());
        assert(!bond_commit(&s));               // not before both sides proved the key
        auth_session()->phase=AUTH_FINISHED;
        ok=bond_commit(&s);
        assert(!ok || bond_address()==address);
    }
    bond_clear_ram();
    return ok;
}
static uint8_t key_of(uint64_t address){        // of the headset that a call would go to
    struct ssp s={0};
    assert(bond_prepare() && bond_address()==address && bond_resume(&s,0x020000000001,address));
    bond_clear_ram();
    return s.key[5];
}
int main(void){
    struct br_headset_device d[8];
    uint32_t clock;
    assert(bond_prepare() && !bond_known());bond_clear_ram();
    assert(!bond_list(d,8));
    assert(pair(0xA1,11,"First") && key_of(0xA1)==11);
    assert(at(0,"headset1",false));             // where the only one always was
    assert(bond_prepare() && clock_save(1234) && clock_load(&clock) && clock==1234);bond_clear_ram();
    assert(pair(0xA2,12,"Second") && key_of(0xA2)==12);
    assert(bond_prepare() && !clock_load(&clock) && clock_save(99));bond_clear_ram();
    assert(bond_list(d,8)==2 && d[0].address==0xA1 && !d[0].chosen && !strcmp(d[0].name,"First") && d[1].chosen && !strcmp(d[1].name,"Second"));
    assert(bond_use(0xA1) && !bond_use(0xBB) && key_of(0xA1)==11);
    assert(bond_prepare() && clock_load(&clock) && clock==1234);bond_clear_ram();
    // Pairing again replaces the key, and only that one. A failure leaves everything as it was.
    assert(pair(0xA2,22,"Second") && key_of(0xA2)==22 && bond_list(d,8)==2);
    broken=true;assert(!pair(0xA3,13,"Third") && bond_list(d,8)==2 && key_of(0xA2)==22);
    assert(bond_use(0xA1) && key_of(0xA1)==11);
    assert(pair(0xA3,13,"") && pair(0xA4,14,"Fourth"));
    assert(!pair(0xA5,15,"Fifth") && bond_list(d,8)==4 && key_of(0xA4)==14);
    assert(pair(0xA1,31,"First") && key_of(0xA1)==31);          // a full store can still renew
    // Forgetting the chosen one falls back to another, and its place is used again, without its clock.
    assert(bond_forget(0xA1) && !bond_forget(0xA1) && bond_list(d,8)==3 && d[0].chosen && d[0].address==0xA2 && key_of(0xA2)==22);
    assert(pair(0xA5,15,"Fifth") && key_of(0xA5)==15 && bond_prepare() && !clock_load(&clock));bond_clear_ram();
    // A damaged record does not lock out the others.
    at(0,"headset1",false)->data[20]^=1;
    assert(bond_list(d,8)==3 && key_of(0xA2)==22);
    for(int i=2;i<=4;i++)assert(bond_forget(0xA0+i));
    assert(!bond_list(d,8) && !bond_prepare());
    puts("Saved headsets: adding, replacing, choosing, forgetting and damage passed");
}
