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
// What a call is made of, in order.
enum br_headset_step {
    BR_HEADSET_STEP_FOUND,      // the headset answered
    BR_HEADSET_STEP_LINKED,     // and accepted the connection
    BR_HEADSET_STEP_SECURE,     // it is the saved one, and the link is encrypted
    BR_HEADSET_STEP_READY,      // its hands-free service has been set up
    BR_HEADSET_STEP_SOUND,      // its microphone was heard: BR_HEADSET_TALKING
    BR_HEADSET_STEPS,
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
    unsigned step_ms[BR_HEADSET_STEPS];     // from br_headset_connect() to each step, or 0 if it was not reached
    // By br_headset_listen(): how often the headset was heard calling, and when first and last, in ms from its start.
    unsigned calls,call_first,call_last;
};
// What the headset asks for, mostly because its wearer pressed something. Headsets differ widely in what they send.
enum br_headset_sign_kind {
    BR_HEADSET_SIGN_HANGUP,     // most send this for a press during a call. See br_headset_stay().
    BR_HEADSET_SIGN_ANSWER,
    BR_HEADSET_SIGN_REDIAL,     // or a number, which is not kept
    BR_HEADSET_SIGN_ASSISTANT,  // value: 1 to start a voice assistant, 0 to stop it
    BR_HEADSET_SIGN_BUTTON,     // of a headset without a hands-free service
    BR_HEADSET_SIGN_SPEAKER,    // value: its volume now, 0 to 15
    BR_HEADSET_SIGN_MIC,        // value: the gain of its microphone now, 0 to 15
    BR_HEADSET_SIGN_CHANNEL,    // it wants to open another service, which is refused. value: its number (PSM), 23 for remote control
    BR_HEADSET_SIGN_KEY,        // of its remote control. value: 0x44 play, 0x46 pause, 0x4b next, 0x4c previous, 0x41 louder, 0x42 quieter
    BR_HEADSET_SIGN_MUSIC,      // a part of the music connection is open. value: 0 its control, 1 its stream, 2 remote control
    BR_HEADSET_SIGN_OTHER,      // name: the command
};
struct br_headset_sign {
    enum br_headset_sign_kind kind;
    unsigned value;
    char name[8];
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

// The next sign of the headset, once it is ready, in order. False if there is none. Up to 16 wait for you.
bool br_headset_sign(struct br_headset_sign *out);
// Whether the connection stays when the headset hangs up. If so, a new call begins on it at once. The sign comes either way.
// From the next call on. Off at first.
void br_headset_stay(bool on);
// Beside a call, a music connection and remote control can be open too, as with a phone. No music is sent.
enum br_headset_music {
    BR_HEADSET_MUSIC_REFUSE,    // at first
    BR_HEADSET_MUSIC_LOOK,      // connect and ask what the headset has, but set nothing up
    BR_HEADSET_MUSIC_OPEN,
};
void br_headset_music(enum br_headset_music how);       // from the next call on
// What the headset takes the sound for. That decides what its buttons send, if anything.
enum br_headset_as {
    BR_HEADSET_AS_CALL,         // at first. The most headsets take this
    BR_HEADSET_AS_ASSISTANT,    // a session of the phone's voice assistant
    BR_HEADSET_AS_SOUND,        // nothing is announced
};
void br_headset_as(enum br_headset_as what);            // from the next call on
// Waits for the chosen headset to call, as many do when they leave their case, and only notes it in br_headset_status.
// Ends 3 s after its last try, or after that many seconds, 1 to 60, as BR_HEADSET_END_SILENT.
bool br_headset_listen(unsigned seconds);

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
