// SPDX-License-Identifier: AGPL-3.0-or-later
// A music connection (A2DP) and remote control (AVRCP) beside a call. No music is ever sent. Headsets expect a phone to
// open both, some wait for it before they open the sound of a call, and most send their play button only over them.
// Nothing that goes wrong here ends the call.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct sdp_client;
enum { MUSIC_CID=0x43, MUSIC_CHANNELS=3, MUSIC_PSM=25, REMOTE_PSM=23 };
enum music_channel { MUSIC_CONTROL,MUSIC_STREAM,MUSIC_REMOTE };
enum music_step { MUSIC_OFF,MUSIC_CONNECT,MUSIC_DISCOVER,MUSIC_ASK,MUSIC_SET,MUSIC_OPEN,MUSIC_DATA,MUSIC_READY,MUSIC_GIVEN_UP };
struct music_link {
    uint8_t how;                // enum br_headset_music
    uint8_t step,label;
    uint8_t ends[6],end_n,end_at;       // its places for sound, and the one in use
    uint8_t setting[4];         // of the codec
    uint8_t ready;              // a bit for each channel that was reported
    bool their_stream;          // the headset has set up the stream itself
    struct { uint16_t remote; bool asked,theirs,ours,refused; } channel[MUSIC_CHANNELS];
};
// Goes on with whatever is due, if there is room to send. Call while the hands-free service is up.
void music_poll(struct sdp_client *c);
// Signalling for one of its channels. False if it is for another.
bool music_control(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n);
bool music_data(struct sdp_client *c,unsigned cid,const uint8_t *p,size_t n);
// What service discovery says about the board: a sender of music, and the target of a remote control. At most 88 bytes.
unsigned music_records(const uint8_t *search,size_t n,uint8_t *out);
// The best setting that both sides have, from the four bytes that describe an SBC decoder.
bool music_choose(const uint8_t *theirs,uint8_t *out);
