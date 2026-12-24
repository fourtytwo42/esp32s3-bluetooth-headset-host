// SPDX-License-Identifier: AGPL-3.0-or-later
// Wideband speech for bench_headset.py. Build it with
//   cc -O2 -shared -fPIC -Icomponents/br_headset/src tools/msbc_peer.c components/br_headset/src/msbc.c -o libmsbc_peer.so
#include "msbc_link.h"
static struct msbc_encoder out;
static struct msbc_input in;
static unsigned frame;
// 120 samples at 16 kHz to 60 bytes, and back. The second returns 0 if there was no frame in them.
void peer_pack(const int16_t *pcm,uint8_t *bytes){msbc_pack(&out,frame++,pcm,bytes);}
int peer_unpack(const uint8_t *bytes,int16_t *pcm){
    const unsigned holes=in.holes;
    msbc_receive(&in,bytes,true,true,pcm);
    return in.holes==holes;
}
