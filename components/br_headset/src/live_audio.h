// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound of a running call, between the application and the radio. Each ring has one writer and one reader,
// which may be on different cores. Neither waits for the other.
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "br_headset.h"
enum { LIVE_PLAY=2048, LIVE_RECORD=1024, LIVE_SIGNS=16 };      // samples, powers of two. 128 and 64 ms at 16 kHz.
struct live_ring { atomic_uint in,out; unsigned room; int16_t *pcm; };
enum live_job { LIVE_CALL,LIVE_SEARCH,LIVE_PAIR,LIVE_LISTEN };
struct live_audio {
    struct live_ring play,record;
    int16_t play_pcm[LIVE_PLAY],record_pcm[LIVE_RECORD];
    unsigned rate;                      // samples a second, both ways
    atomic_bool stop,talking,forget;    // forget: drop what waits to be played
    int last;                           // of the samples played
    int end;                            // enum br_headset_end
    unsigned missed,lost;
    unsigned sent,confirmed,due,heard;
    unsigned codecs;                    // offered by the headset
    unsigned patience;                  // seconds to look for it
    enum live_job job;
    uint64_t address;                   // to pair with
    int64_t began;                      // esp_timer_get_time()
    unsigned step_ms[BR_HEADSET_STEPS];
    unsigned calls,call_first,call_last;        // heard by LIVE_LISTEN
    bool stay;                          // when the headset hangs up
    enum br_headset_music music;
    enum br_headset_as as;
    atomic_uint sign_in,sign_out;
    struct br_headset_sign signs[LIVE_SIGNS];
};
// Between calls, when nothing waits to be played: 128 ms of room at either rate.
static inline void live_rate(struct live_audio *a,unsigned rate){
    a->rate=rate;a->play.room=rate==16000?LIVE_PLAY:LIVE_PLAY/2;
}
static inline void live_init(struct live_audio *a){
    a->play.pcm=a->play_pcm;
    a->record.room=LIVE_RECORD;a->record.pcm=a->record_pcm;
    live_rate(a,8000);
}
static inline unsigned live_held(const struct live_ring *r){
    return atomic_load_explicit(&r->in,memory_order_acquire)-atomic_load_explicit(&r->out,memory_order_acquire);
}
static inline size_t live_put(struct live_ring *r,const int16_t *from,size_t n){
    const unsigned at=atomic_load_explicit(&r->in,memory_order_relaxed),room=r->room-live_held(r);
    if(n>room)n=room;
    for(size_t i=0;i<n;i++)r->pcm[(at+i)%r->room]=from[i];
    atomic_store_explicit(&r->in,at+(unsigned)n,memory_order_release);
    return n;
}
// Taken sound is not left behind.
static inline size_t live_get(struct live_ring *r,int16_t *to,size_t n){
    const unsigned at=atomic_load_explicit(&r->out,memory_order_relaxed),held=live_held(r);
    if(n>held)n=held;
    for(size_t i=0;i<n;i++){to[i]=r->pcm[(at+i)%r->room];r->pcm[(at+i)%r->room]=0;}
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
        const int x=r->pcm[(at+i)%r->room];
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
static inline void live_sign_put(struct live_audio *a,const struct br_headset_sign *s){
    const unsigned at=atomic_load_explicit(&a->sign_in,memory_order_relaxed);
    if(at-atomic_load_explicit(&a->sign_out,memory_order_acquire)>=LIVE_SIGNS)return;
    a->signs[at%LIVE_SIGNS]=*s;
    atomic_store_explicit(&a->sign_in,at+1,memory_order_release);
}
static inline bool live_sign_get(struct live_audio *a,struct br_headset_sign *s){
    const unsigned at=atomic_load_explicit(&a->sign_out,memory_order_relaxed);
    if(at==atomic_load_explicit(&a->sign_in,memory_order_acquire))return false;
    *s=a->signs[at%LIVE_SIGNS];
    atomic_store_explicit(&a->sign_out,at+1,memory_order_release);
    return true;
}
static inline void live_reach(struct live_audio *a,enum br_headset_step step,unsigned ms){
    if(!a->step_ms[step])a->step_ms[step]=ms?ms:1;
}
static inline void live_called(struct live_audio *a,unsigned ms){
    a->call_last=ms?ms:1;
    if(!a->calls++)a->call_first=a->call_last;
}
static inline bool live_calls_over(const struct live_audio *a,unsigned ms,unsigned quiet){
    return a->calls && ms-a->call_last>quiet;
}
static inline void live_record(struct live_audio *a,const int16_t *pcm,size_t n){
    a->lost+=n-live_put(&a->record,pcm,n);
}
