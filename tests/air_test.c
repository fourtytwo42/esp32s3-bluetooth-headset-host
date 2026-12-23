// SPDX-License-Identifier: AGPL-3.0-or-later
// The bench pattern must match tools/air_peer.py and never look like a neighbour.
#include <assert.h>
#include <string.h>
#include "../main/air_pattern.h"
int main(void){
    static const uint8_t want[8]={0x51,0xc0,0xdd,0x8f,0xed,0xa3,0x42,0x2f};
    uint8_t a[AIR_BYTES],b[AIR_BYTES];
    air_frame(0,a);
    assert(!memcmp(a,want,sizeof want));
    for(unsigned i=0;i<6000;i++){
        air_frame(i,a);air_frame(i+1,b);
        unsigned d=0;
        for(unsigned j=0;j<AIR_BYTES;j++)d+=__builtin_popcount(a[j]^b[j]);
        assert(d>60);
    }
    memset(a,AIR_REPLY,sizeof a);
    assert(!air_errors(a));
    a[3]^=0x11;a[29]^=0x80;
    assert(air_errors(a)==3);
    assert(air_step(0)==3 && air_step(63)==3 && air_step(64)==6 && air_step(320)==3);
    return 0;
}
