// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Central, BR/EDR Secure Simple Pairing, Just Works.
// The LMP transport owns retransmission and acknowledges duplicates.
// All values inside this struct are big-endian. PDUs are little-endian.
enum ssp_phase {
    SSP_IDLE, SSP_IO, SSP_HEADER, SSP_TX1, SSP_TX2, SSP_TX3,
    SSP_RX_HEADER, SSP_RX1, SSP_RX2, SSP_RX3, SSP_CONFIRM,
    SSP_NUMBER_ACK, SSP_NUMBER, SSP_CALCULATE, SSP_CHECK_ACK, SSP_CHECK,
    SSP_KEY_READY, SSP_FAILED
};
struct ssp {
    enum ssp_phase phase;
    uint8_t local[6],remote[6],pub[48],peer[48],nonce[16],other[16];
    uint8_t io[3],commit[16],dh[24],key[16],local_auth;
};
struct lmp_packet { uint8_t n,p[17]; };
void ssp_clear(void *ptr,size_t n);
bool ssp_kat(void);
bool ssp_begin(struct ssp *s,uint64_t local,uint64_t remote,struct lmp_packet *out);
bool ssp_process(struct ssp *s,const uint8_t *p,size_t n,struct lmp_packet *out);
// Caller provides validated ECDH via the SDK. Never perform this on radio core.
bool ssp_finish_dh(struct ssp *s,const uint8_t *secret,struct lmp_packet *out);
#ifdef BRLAB_SSP_TRIAL
struct ssp *pairing_session(void);
void pairing_start_dh(void);
bool pairing_result(struct lmp_packet *out);
void pairing_end(void);
int pairing_fresh(void);           // before pairing. The same
int pairing_resume(void);          // before a call with a saved headset. End it with pairing_end()
#endif
