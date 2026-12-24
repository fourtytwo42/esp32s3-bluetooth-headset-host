/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Basic Rate synchronous voice payloads for an offline lab harness.
 * See Bluetooth Core 6.2 Vol 2 Part B sections 6.5 and 7.
 * No radio control, security negotiation, link scheduler or audio codec.
 */
#ifndef BRLAB_VOICE_PACKET_H
#define BRLAB_VOICE_PACKET_H
#include "bt_br/bt_bb.h"
enum voice_kind { VOICE_HV3, VOICE_EV3 };
struct voice_link {
    uint32_t lap;
    uint8_t uap, lt_addr, octets;
    enum voice_kind kind;
};
enum { VOICE_PACKET_CAPACITY=400, VOICE_MAX_OCTETS=30 };
/* Bits are unpacked in transmit order. Caller supplies the established
 * link's negotiated payload length and the slot's six-bit whitening seed. */
size_t voice_pack(const struct voice_link *link, uint8_t seed,
    const struct bt_header *header, const uint8_t *payload, size_t length,
    uint8_t *packet, size_t capacity);
/* Receives the bits following a matched 72-bit access code. A failed
 * header check or EV3 CRC leaves both output buffers untouched. */
bool voice_unpack(const struct voice_link *link, uint8_t seed,
    const uint8_t *after_access, size_t available, struct bt_header *header,
    uint8_t *payload, size_t capacity);
#endif
