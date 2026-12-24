// SPDX-License-Identifier: AGPL-3.0-or-later
// A two-way voice call with a saved Bluetooth Classic headset, beside a running Wi-Fi station.
//
//   connect Wi-Fi: 20 MHz channel, WIFI_PS_NONE                       (or no Wi-Fi at all)
//   br_headset_start()       once, on either core
//   br_headset_connect()     looks for the headset for up to 40 s, then opens the call
//   br_headset_connect_within()  the same with another limit, as for trying again and again
//   br_headset_search()      lists headsets that can be paired
//   br_headset_pair()        saves one of them, which calls then go to
//   br_headset_play()        sound for the headset, a little at a time
//   br_headset_record()      sound from its microphone
//   br_headset_disconnect()
//
// Sound is mono, 16 bits, at br_headset_status.rate. All calls return at once.
//
// A headset that offers wideband speech gets it, at 16000 samples a second, if it also takes voice packets of double
// size. Every other call has 8000. The rate is settled before the state becomes BR_HEADSET_TALKING.
//
// While a headset is searched for, paired or connected, a task holds core 1 without a pause. Everything else that has to
// run then belongs on core 0. Do not scan, change the Wi-Fi channel or stop Wi-Fi between start and a restart.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum br_headset_state {
    BR_HEADSET_OFF,             // not started
    BR_HEADSET_IDLE,
    BR_HEADSET_CONNECTING,      // searching for the headset, or setting up the call
    BR_HEADSET_TALKING,         // sound goes both ways
    BR_HEADSET_SEARCHING,       // br_headset_search()
    BR_HEADSET_PAIRING,
};
// Why the last call, search or attempt is over.
enum br_headset_end {
    BR_HEADSET_END_NONE,        // there was none yet, or a search went to its end
    BR_HEADSET_END_US,          // br_headset_disconnect()
    BR_HEADSET_END_PEER,        // the headset hung up, as when its button is pressed. Its wearer wants no call now.
    BR_HEADSET_END_LOST,        // no sign of it for 6 s: out of range, or it hung up and that was missed
    BR_HEADSET_END_SILENT,      // it never answered: off, out of range, or busy with another device
    BR_HEADSET_END_REFUSED,     // it answered, but no call came about
    BR_HEADSET_END_UNKNOWN,     // no headset is saved, or the one to pair was not found by the last search
    BR_HEADSET_END_WIFI,        // Wi-Fi is on another channel than at the first call. Restart to go on.
    BR_HEADSET_END_RADIO,       // the radio, or memory
    BR_HEADSET_END_GONE,        // the headset closed the connection without hanging up, as when it is switched off
    BR_HEADSET_END_PAIRED,      // the headset is saved, and chosen
    BR_HEADSET_END_FULL,        // BR_HEADSET_MOST are saved. Forget one first.
};
struct br_headset_status {
    enum br_headset_state state;
    enum br_headset_end end;
    // Voice frames of 30 samples, in this call or the last one.
    unsigned sent,confirmed;    // ours, and how many the headset confirmed. It cannot confirm over the oldest link type.
    unsigned due,heard;         // the headset's, and how many arrived
    unsigned play_missed;       // samples the headset had to do without, because br_headset_play() was late
    unsigned record_lost;       // samples thrown away, because br_headset_record() was late
    unsigned codecs;            // offered by the headset: 1 CVSD, 2 mSBC (wideband), 4 LC3-SWB, or 0 if it gave no list
    unsigned rate;              // samples a second in this call or the last one: 8000, or 16000 with wideband speech
};

enum { BR_HEADSET_MOST=4 };     // that can be saved
struct br_headset_device {
    uint64_t address;
    char name[32];              // as the headset gives it, in UTF-8, or empty if it was not heard
    bool chosen;                // calls go to this one
    uint32_t class_of_device;   // of a found one
};

// Reserves 21 KB of internal memory for its two tasks, on top of its static memory. False if there is not enough.
bool br_headset_start(void);
// False if it is not started, or not idle.
bool br_headset_connect(void);
bool br_headset_connect_within(unsigned seconds);     // to find it, 1 to 40
void br_headset_disconnect(void);                       // also ends a search, or pairing

// The rest is for managing headsets, only while idle: false, or none, at any other time.
// Lists headsets, headphones and speakers in pairing mode. Takes all the time it gets, 1 to 60 s.
bool br_headset_search(unsigned seconds);
unsigned br_headset_found(struct br_headset_device *out,unsigned most);         // by the last search, up to 8
// Pairs with a found one and saves it, without a call. It has to be in pairing mode still. Up to 60 s. Its key is only kept
// after both sides proved that they have it. A saved key is replaced in the same way.
bool br_headset_pair(uint64_t address);
unsigned br_headset_saved(struct br_headset_device *out,unsigned most);         // reads the flash
bool br_headset_use(uint64_t address);
bool br_headset_forget(uint64_t address);
// Takes as many samples as fit, up to 128 ms ahead, and returns how many. None before the call is open.
size_t br_headset_play(const int16_t *samples,size_t count);
// Returns how many samples it wrote. Up to 64 ms wait for you (128 ms at 8000 a second).
size_t br_headset_record(int16_t *samples,size_t count);
// Forget sound that is not played yet, as when the user interrupts.
void br_headset_play_clear(void);
void br_headset_status(struct br_headset_status *out);

#ifdef __cplusplus
}
#endif
