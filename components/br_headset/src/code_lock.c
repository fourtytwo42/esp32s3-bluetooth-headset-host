// SPDX-License-Identifier: AGPL-3.0-or-later
#include "code_lock.h"
#include "sdkconfig.h"
#if CONFIG_ESP32S3_INSTRUCTION_CACHE_32KB && CONFIG_ESP32S3_INSTRUCTION_CACHE_8WAYS && CONFIG_ESP32S3_INSTRUCTION_CACHE_LINE_32B
#include "sdr_os.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_ipc_isr.h"
#include "esp32s3/rom/cache.h"
#include "soc/extmem_reg.h"
#include <stdint.h>
#include <string.h>
// linker.lf: everything of headset_call.c that stays in flash
extern const uint8_t _br_headset_code_start[],_br_headset_code_end[];
// KEEP leaves half of the cache to the rest of the application.
enum { LINE=32, SETS=128, WAYS=8, KEEP=4, AT_ONCE=16, SWEEPS=16, SEEN=3, LOCKS=12 };
static uint8_t *seen,used[SETS];
static unsigned lines,step,level,next,locked;
static uintptr_t first;

// The tags of some sets. The other core waits meanwhile, some 20 us, so that the cache is at rest.
static IRAM_ATTR void look(unsigned set){
    esp_ipc_isr_stall_other_cpu();
    const sdr_irq_state_t key=sdr_irq_mask();
    const uint32_t before=REG_READ(EXTMEM_CACHE_TAG_OBJECT_CTRL_REG);
    REG_WRITE(EXTMEM_CACHE_TAG_OBJECT_CTRL_REG,EXTMEM_ICACHE_TAG_OBJECT);
    for(unsigned end=set+AT_ONCE;set<end;set++)for(unsigned way=0;way<WAYS;way++){
        REG_WRITE(EXTMEM_CACHE_TAG_WAY_OBJECT_REG,way);
        REG_WRITE(EXTMEM_CACHE_VADDR_REG,0x42000000u+set*LINE);
        const uint32_t tag=REG_READ(EXTMEM_CACHE_TAG_CONTENT_REG);       // bit 0 valid, bits 9 to 22 the 4 KB page
        const uint32_t line=((0x42000000u|((tag>>9&0x1fff)*SETS*LINE))+set*LINE-first)/LINE;
        if((tag&1) && line<lines)seen[line]++;
    }
    REG_WRITE(EXTMEM_CACHE_TAG_OBJECT_CTRL_REG,before);
    sdr_irq_restore(key);
    esp_ipc_isr_release_other_cpu();
}
static IRAM_ATTR void lock(uintptr_t at){
    const sdr_irq_state_t key=sdr_irq_mask();
    (void)*(const volatile uint32_t *)at;
    Cache_Lock_ICache_Items(at,1);
    sdr_irq_restore(key);
}
void code_lock_begin(void){
    if(seen)return;
    first=(uintptr_t)_br_headset_code_start&~(uintptr_t)(LINE-1);
    lines=((uintptr_t)_br_headset_code_end-first+LINE-1)/LINE;
    seen=heap_caps_calloc(lines,1,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    memset(used,0,sizeof used);
    step=next=locked=0;level=SWEEPS;
}
void code_lock_step(void){
    if(!seen)return;
    if(step<SWEEPS*SETS/AT_ONCE){look(step++*AT_ONCE%SETS);return;}
    // The most used first.
    for(unsigned looked=0,n=0;looked<256 && n<LOCKS;looked++){
        if(next==lines){next=0;level--;}
        if(level<SEEN){heap_caps_free(seen);seen=NULL;return;}
        const unsigned line=next++,set=(first/LINE+line)%SETS;
        if(seen[line]!=level || used[set]>=KEEP)continue;
        lock(first+line*LINE);
        used[set]++;locked++;n++;
    }
}
unsigned code_lock_end(void){
    heap_caps_free(seen);seen=NULL;
    for(unsigned i=0;locked && i<lines;i+=64)Cache_Unlock_ICache_Items(first+i*LINE,lines-i<64?lines-i:64);
    const unsigned n=locked;
    locked=0;
    return n;
}
#else
void code_lock_begin(void){}
void code_lock_step(void){}
unsigned code_lock_end(void){return 0;}
#endif
