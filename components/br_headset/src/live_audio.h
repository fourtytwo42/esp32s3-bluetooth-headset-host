// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound of a running call, between the application and the radio. Each ring has one writer and one reader,
// which may be on different cores. Neither waits for the other.
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { LIVE_ROOM=1024 };                // samples, a power of two
struct live_ring { atomic_uint in,out; int16_t pcm[LIVE_ROOM]; };
struct live_audio {
    struct live_ring play,record;
    atomic_bool stop,talking,forget;    // forget: drop what waits to be played
    int last;                           // of the samples played
    int end;                            // enum br_headset_end
    unsigned missed,lost;
    unsigned sent,confirmed,due,heard;
    unsigned codecs;                    // offered by the headset
};
static inline unsigned live_held(const struct live_ring *r){
    return atomic_load_explicit(&r->in,memory_order_acquire)-atomic_load_explicit(&r->out,memory_order_acquire);
}
static inline size_t live_put(struct live_ring *r,const int16_t *from,size_t n){
    const unsigned at=atomic_load_explicit(&r->in,memory_order_relaxed),room=LIVE_ROOM-live_held(r);
    if(n>room)n=room;
    for(size_t i=0;i<n;i++)r->pcm[(at+i)%LIVE_ROOM]=from[i];
    atomic_store_explicit(&r->in,at+(unsigned)n,memory_order_release);
    return n;
}
// Taken sound is not left behind.
static inline size_t live_get(struct live_ring *r,int16_t *to,size_t n){
    const unsigned at=atomic_load_explicit(&r->out,memory_order_relaxed),held=live_held(r);
    if(n>held)n=held;
    for(size_t i=0;i<n;i++){to[i]=r->pcm[(at+i)%LIVE_ROOM];r->pcm[(at+i)%LIVE_ROOM]=0;}
    atomic_store_explicit(&r->out,at+(unsigned)n,memory_order_release);
    return n;
}
static inline void live_drop(struct live_ring *r){
    int16_t none[32];
    while(live_get(r,none,32)){}
    for(volatile int16_t *p=none;p<none+32;p++)*p=0;
}
// Nothing above -48 dBFS among the next n samples.
static inline bool live_quiet(const struct live_ring *r,unsigned n){
    const unsigned at=atomic_load_explicit(&r->out,memory_order_relaxed),held=live_held(r);
    for(unsigned i=0;i<n && i<held;i++){
        const int x=r->pcm[(at+i)%LIVE_ROOM];
        if(x>128 || x<-128)return false;
    }
    return true;
}
// The next frame for the headset. A gap fades out instead of stopping dead.
static inline void live_play(struct live_audio *a,int16_t *pcm,size_t n){
    if(atomic_exchange(&a->forget,false))live_drop(&a->play);
    const size_t got=live_get(&a->play,pcm,n);
    if(got)a->last=pcm[got-1];
    for(size_t i=got;i<n;i++)pcm[i]=(int16_t)(a->last=a->last*7/8);
    a->missed+=n-got;
}
static inline void live_record(struct live_audio *a,const int16_t *pcm,size_t n){
    a->lost+=n-live_put(&a->record,pcm,n);
}
