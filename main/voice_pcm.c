// SPDX-License-Identifier: AGPL-3.0-or-later
#include "voice_pcm.h"
#include <string.h>

// Blackman-windowed sinc, 3700 Hz at 24 kHz. Q15, sum 32768, delay 2 ms.
// Sum of absolute coefficients is 60888, so a signed 32-bit accumulator
// holds even full-scale input. Use 64 bits for the interpolation gain.
static const int16_t taps[97]={
    0,0,0,0,-1,-2,1,5,6,1,-9,-15,
    -6,14,29,18,-17,-50,-42,13,75,82,6,-102,
    -141,-48,122,220,125,-122,-318,-250,85,429,440,16,
    -544,-721,-226,652,1158,652,-741,-1979,-1696,799,4835,8581,
    10100,8581,4835,799,-1696,-1979,-741,652,1158,652,-226,-721,
    -544,16,440,429,85,-250,-318,-122,125,220,122,-48,
    -141,-102,6,82,75,13,-42,-50,-17,18,29,14,
    -6,-15,-9,1,6,5,1,-2,-1,0,0,0,
    0
};

static int16_t scale(int64_t x) {
    x/=32768;
    return x>32767?32767:x< -32768?-32768:(int16_t)x;
}

void voice_output_frame(struct voice_output *s,const int16_t *samples,uint8_t *packet) {
    int16_t window[96+PCM24_SAMPLES], narrow[CVSD_BYTES];
    memcpy(window,s->previous,sizeof s->previous);
    if(samples) memcpy(window+96,samples,PCM24_SAMPLES*sizeof(*samples));
    else memset(window+96,0,PCM24_SAMPLES*sizeof(*samples));
    for(unsigned i=0;i<CVSD_BYTES;i++){
        int32_t sum=0;
        for(unsigned j=0;j<97;j++) sum+=taps[j]*window[96+3*i-j];
        narrow[i]=scale(sum);
    }
    memcpy(s->previous,window+PCM24_SAMPLES,sizeof s->previous);
    cvsd_encode(&s->codec,narrow,packet,CVSD_BYTES);
}

void voice_input_frame(struct voice_input *s,const uint8_t *packet,int16_t *samples) {
    if(!packet){
        // Avoid repeating speech. Ramp out once, keep the sample clock
        // moving and discard the interpolation tail during a long gap.
        for(unsigned i=0;i<PCM24_SAMPLES;i++)
            samples[i]=s->last*(PCM24_SAMPLES-1-(int)i)/PCM24_SAMPLES;
        s->last=0;
        memset(s->previous,0,sizeof s->previous);
        s->missing=1;
        return;
    }
    int16_t window[32+CVSD_BYTES];
    memcpy(window,s->previous,sizeof s->previous);
    cvsd_decode(&s->codec,packet,window+32,CVSD_BYTES);
    for(unsigned i=0;i<PCM24_SAMPLES;i++){
        int32_t sum=0;
        for(unsigned j=i%3;j<97;j+=3) sum+=taps[j]*window[32+i/3-j/3];
        int16_t v=scale(3LL*sum);
        samples[i]=s->missing?v*(int)i/PCM24_SAMPLES:v;
    }
    memcpy(s->previous,window+CVSD_BYTES,sizeof s->previous);
    s->last=samples[PCM24_SAMPLES-1];
    s->missing=0;
}
