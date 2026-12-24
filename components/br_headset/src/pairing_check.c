// SPDX-License-Identifier: AGPL-3.0-or-later
// Local-only compatibility check of ESP-IDF's own TinyCrypt backend.
// Never retains, exports or reuses material from the test.
#include "bootloader_random.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "tinycrypt/ecc.h"
#include "tinycrypt/ecc_dh.h"
#include "tinycrypt/constants.h"
#include "sdr_os.h"
#include "ssp.h"
#include "bond_store.h"
#include "esp_wifi.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>

// Single connection per boot. Only the worker can read the private key
// during ECDH. A release/acquire transition publishes the result.
static struct ssp session;
static uint8_t priv[24],peer[48],shared[24];
static TaskHandle_t task;
// Its stack is only used for a second, so it may lie in external memory.
enum { DH_STACK=8192 };
static StackType_t *stack;
static StaticTask_t task_memory;
enum { DH_IDLE,DH_RUNNING,DH_OK,DH_FAILED };
static unsigned state;
static unsigned dh_us;
static void agree(void *unused){
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    int64_t t=esp_timer_get_time();
    uECC_Curve c=uECC_secp192r1();
    bool ok=c && uECC_valid_public_key(peer,c)==0 &&
        uECC_shared_secret(peer,priv,shared,c)==TC_CRYPTO_SUCCESS;
    ssp_clear(priv,sizeof priv);
    dh_us=(unsigned)(esp_timer_get_time()-t);
    __atomic_store_n(&state,ok?DH_OK:DH_FAILED,__ATOMIC_RELEASE);
    vTaskSuspend(NULL);             // pairing_end() deletes it
}
static bool agree_start(void){
#ifdef CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM
    stack=heap_caps_malloc(DH_STACK,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#endif
    if(!stack)stack=heap_caps_malloc(DH_STACK,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    __atomic_store_n(&state,DH_IDLE,__ATOMIC_RELEASE);
    task=stack?xTaskCreateStaticPinnedToCore(agree,"ssp_dh",DH_STACK,NULL,4,stack,&task_memory,0):NULL;
    return task!=NULL;
}
void pairing_start_dh(void){
    if(!task || __atomic_load_n(&state,__ATOMIC_ACQUIRE)!=DH_IDLE)return;
    memcpy(peer,session.peer,48);
    __atomic_store_n(&state,DH_RUNNING,__ATOMIC_RELEASE);
    xTaskNotifyGive(task);
}
bool pairing_result(struct lmp_packet *out){
    unsigned ready=__atomic_load_n(&state,__ATOMIC_ACQUIRE);
    if(ready==DH_RUNNING || ready==DH_IDLE)return false;
    ssp_finish_dh(&session,ready==DH_OK?shared:NULL,out);
    ssp_clear(shared,sizeof shared);
    return true;
}
void pairing_end(void){
    unsigned phase=session.phase;
    while(__atomic_load_n(&state,__ATOMIC_ACQUIRE)==DH_RUNNING)vTaskDelay(1);
    if(task){
        if(__atomic_load_n(&state,__ATOMIC_ACQUIRE)!=DH_IDLE)while(eTaskGetState(task)!=eSuspended)vTaskDelay(1);
        vTaskDelete(task);
        task=NULL;
    }
    if(stack)ssp_clear(stack,DH_STACK);         // it has seen the private key
    free(stack);
    stack=NULL;
    uECC_set_rng(NULL);
    ssp_clear(priv,sizeof priv);
    ssp_clear(shared,sizeof shared);
    ssp_clear(&session,sizeof session);
    bond_clear_ram();
#ifdef CONFIG_BR_HEADSET_LAB
    sdr_console_printf("RAW SSP end phase=%u dh_us=%u\n",phase,dh_us);
#else
    (void)phase;
#endif
}
struct ssp *pairing_session(void){return &session;}

static int rng(uint8_t *dst,unsigned n) {
    esp_fill_random(dst,n);
    return 1;
}
static void erase_test(void *data,size_t n) {
    volatile uint8_t *p=data;
    while(n--)*p++=0;
}
// For a call with a saved headset. That needs its key, and fresh random numbers from a running radio or the
// hardware source, but none of the pairing below: no key pair, and no task of 8 KB.
int pairing_resume(void){
    static bool checked;
    wifi_mode_t mode;
    const bool radio=esp_wifi_get_mode(&mode)==ESP_OK && mode!=WIFI_MODE_NULL;
    if(!checked && !ssp_kat())return -2;
    checked=true;
    if(!radio)bootloader_random_enable();
    const bool ok=bond_prepare();
    if(!radio)bootloader_random_disable();
    __atomic_store_n(&state,DH_FAILED,__ATOMIC_RELEASE);
    if(!ok)pairing_end();
    return ok?0:-1;
}
// For pairing with a new headset, beside a running Wi-Fi: a key pair and a task for the agreement.
int pairing_fresh(void){
    wifi_mode_t mode;
    const bool radio=esp_wifi_get_mode(&mode)==ESP_OK && mode!=WIFI_MODE_NULL;
    if(!ssp_kat())return -2;
    if(!radio)bootloader_random_enable();
    uECC_set_rng(rng);
    const uECC_Curve curve=uECC_secp192r1();
    const bool ok=bond_prepare() && curve && uECC_make_key(session.pub,priv,curve)==TC_CRYPTO_SUCCESS &&
                  uECC_valid_public_key(session.pub,curve)==0;
    if(ok)esp_fill_random(session.nonce,sizeof session.nonce);
    if(!radio)bootloader_random_disable();
    if(ok && agree_start())return 0;
    pairing_end();
    return -1;
}
int pairing_check(void) {
    if(!ssp_kat())return -2;
    struct {
        uint8_t pub[2][48],key[2][24],shared[2][24];
    } test={0};
    const uECC_Curve curve=uECC_secp192r1();
    int status=-1;
    unsigned gen=0,dh=0;
    // Only before SDR initialization. ADC and I2S are off.
    bootloader_random_enable();
    uECC_set_rng(rng);
    if(!bond_prepare())goto cleanup;
    sdr_console_printf("RAW auth vectors=ok saved_peer=%d\n",bond_known());
    for(unsigned i=0;i<2;i++){
        int64_t t=esp_timer_get_time();
        if(!curve || uECC_make_key(test.pub[i],test.key[i],curve)!=TC_CRYPTO_SUCCESS ||
           uECC_valid_public_key(test.pub[i],curve)<0)goto cleanup;
        gen+=(unsigned)(esp_timer_get_time()-t);
    }
    for(unsigned i=0;i<2;i++){
        int64_t t=esp_timer_get_time();
        if(uECC_shared_secret(test.pub[1-i],test.key[i],test.shared[i],curve)!=TC_CRYPTO_SUCCESS)
            goto cleanup;
        dh+=(unsigned)(esp_timer_get_time()-t);
    }
    unsigned difference=0,nonzero=0;
    for(unsigned j=0;j<24;j++) {
        difference|=test.shared[0][j]^test.shared[1][j];
        nonzero|=test.shared[0][j];
    }
    if(!difference && nonzero &&
       uECC_make_key(session.pub,priv,curve)==TC_CRYPTO_SUCCESS &&
       uECC_valid_public_key(session.pub,curve)==0){
        esp_fill_random(session.nonce,sizeof session.nonce);
        if(agree_start())status=0;
    }
cleanup:
    if(status)pairing_end();
    bootloader_random_disable();
    erase_test(&test,sizeof(test));
    sdr_console_printf("RAW local_pair_check rc=%d gen_pair_us=%u agreement_pair_us=%u\n",status,gen,dh);
    return status;
}
