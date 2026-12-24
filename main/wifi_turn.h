// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
// Voice takes about half of every 3.75 ms, so a running call leaves Wi-Fi gaps of some 2 ms. A long
// frame, or a beacon at 1 Mbit/s, does not fit. Leaving out one voice frame opens a gap of over 5 ms.
enum { TURN_HURRY=8, TURN_PERIOD=3750, BEACON_US=102400,
       // The gap runs from 2.4 ms before the skipped frame to 3.2 ms after its start. A beacon due this
       // long before that frame fits. Measured, one had arrived 4.0 to 4.2 ms after it was due.
       TURN_FROM=1100, TURN_TO=2700 };
struct wifi_turn {
    unsigned every;             // voice frames between turns, 0 for none
    bool aim;                   // wait for a beacon to fall into the gap
    bool hurry;                 // the access point has slowed down: turns every TURN_HURRY frames until it recovers
    unsigned last,count,aimed,hurried;
};
// `frame` counts voice frames. `phase` is the time from the last expected beacon to the start of
// that frame in us, or negative if unknown. An aimed turn is taken blindly after twice the interval.
static inline bool turn_due(struct wifi_turn *t,unsigned frame,int phase){
    if(!t->every)return false;
    if(t->hurry && t->every>TURN_HURRY && frame-t->last>=TURN_HURRY && frame-t->last<t->every){
        t->last=frame;t->count++;t->hurried++;
        return true;
    }
    if(frame-t->last<t->every)return false;
    const bool fits=phase>=TURN_FROM && phase<=TURN_TO;
    if(t->aim && !fits && frame-t->last<2*t->every)return false;
    t->last=frame;t->count++;t->aimed+=fits;
    return true;
}
