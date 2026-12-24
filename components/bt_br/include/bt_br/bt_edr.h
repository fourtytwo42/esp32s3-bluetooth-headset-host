/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Enhanced Data Rate at 2 Mbit/s, Core Vol 2 Part A 3.2 and Part B 6.1: pi/4-DQPSK, two bits in a symbol.
 * A packet begins like any other, with an access code and a header in GFSK. Then come 5 us of silence, a reference
 * symbol, 10 symbols of synchronization, the payload, and two symbols of zero bits. Phases are in eighths of a turn. */
#ifndef BT_BR_BT_EDR_H
#define BT_BR_BT_EDR_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>

enum { BT_EDR_HEAD = 126, BT_EDR_GUARD = 5, BT_EDR_SYNC = 10, BT_EDR_TRAILER = 2,
       BT_EDR_REACH = 3,	/* symbols a pulse extends to either side */
       BT_EDR_MAX_BITS = 496 };	/* 2-EV3: 60 bytes and a CRC */
static const uint8_t bt_edr_sync[BT_EDR_SYNC] = { 3, 5, 3, 5, 3, 5, 5, 3, 3, 3 };

static inline unsigned bt_edr_symbols(unsigned nbits)
{
	return 1 + BT_EDR_SYNC + nbits / 2 + BT_EDR_TRAILER;
}
/* The phase of each symbol, from the reference symbol on. Returns how many there are. */
static inline unsigned bt_edr_phases(const uint8_t *bits, unsigned nbits, uint8_t *phase)
{
	unsigned n = 0, at = 0;
	phase[n++] = 0;
	for (unsigned i = 0; i < BT_EDR_SYNC; i++) phase[n++] = at = (at + bt_edr_sync[i]) & 7;
	for (unsigned i = 0; i < nbits; i += 2) {
		const unsigned turn = bits[i] & 1 ? (bits[i + 1] & 1 ? 5 : 7) : (bits[i + 1] & 1 ? 3 : 1);
		phase[n++] = at = (at + turn) & 7;
	}
	for (unsigned i = 0; i < BT_EDR_TRAILER; i++) phase[n++] = at = (at + 1) & 7;
	return n;
}
/* Square root raised cosine with a roll-off of 0.4. t in symbols. */
static inline float bt_edr_pulse(float t)
{
	const float pi = 3.14159265f, b = 0.4f;
	t = fabsf(t);
	if (t < 1e-4f) return 1 - b + 4 * b / pi;
	if (fabsf(t - 1 / (4 * b)) < 1e-4f)
		return b / sqrtf(2) * ((1 + 2 / pi) * sinf(pi / (4 * b)) + (1 - 2 / pi) * cosf(pi / (4 * b)));
	return (sinf(pi * t * (1 - b)) + 4 * b * t * cosf(pi * t * (1 + b))) / (pi * t * (1 - 16 * b * b * t * t));
}
/* Pieces of pulses at 40 samples per symbol, each from the middle of one symbol to the middle of the next. Six
 * overlap: piece k belongs to the symbol 2-k places earlier. I in bits 9:0 and Q above, as one sum, so that
 * adding the words adds both. The borrow from a negative I costs Q one step of 1024. */
enum { BT_EDR_PIECES = 2 * BT_EDR_REACH, BT_EDR_LEVEL = 300 };
static inline void bt_edr_init(int32_t pieces[BT_EDR_PIECES][8][40], int sign)
{
	for (int k = 0; k < BT_EDR_PIECES; k++)
		for (int ph = 0; ph < 8; ph++)
			for (int m = 0; m < 40; m++) {
				const float t = (float)(BT_EDR_REACH - 1 - k) + (m + 0.5f) / 40.f;
				const float a = BT_EDR_LEVEL * bt_edr_pulse(t), w = sign * ph * 0.78539816f;
				pieces[k][ph][m] = (int32_t)lroundf(a * sinf(w)) * 1024 + (int32_t)lroundf(a * cosf(w));
			}
}
#ifdef __XTENSA__
/* 40 sums of six, all on 16-byte boundaries. */
extern void bt_edr_sum_pie(uint32_t *out, const int32_t *const *pieces, const uint32_t *mask);
#endif
/* From BT_EDR_REACH symbols before the middle of the first symbol to as much after the last: n+5 pieces of 40. */
static inline unsigned bt_edr_shape(int32_t pieces[BT_EDR_PIECES][8][40], const uint8_t *phase, unsigned n, uint32_t *out)
{
	static const int32_t none[40] __attribute__((aligned(16)));
	const unsigned count = n + BT_EDR_PIECES - 1;
	for (unsigned s = 0; s < count; s++) {
		const int32_t *p[BT_EDR_PIECES];
		for (int k = 0; k < BT_EDR_PIECES; k++) {
			const int at = (int)s - (BT_EDR_PIECES - 1) + k;
			p[k] = at >= 0 && at < (int)n ? pieces[k][phase[at]] : none;
		}
#ifdef __XTENSA__
		static const uint32_t mask = 0xfffffu;
		bt_edr_sum_pie(out, p, &mask);
		out += 40;
#else
		const int32_t *a = p[0], *b = p[1], *c = p[2], *d = p[3], *e = p[4], *f = p[5];
		for (unsigned m = 0; m < 40; m++) *out++ = (uint32_t)(a[m] + b[m] + c[m] + d[m] + e[m] + f[m]) & 0xfffffu;
#endif
	}
	return count * 40;
}
/* Samples from the start of the packet to the start of that shape. */
enum { BT_EDR_FROM = (BT_EDR_HEAD + BT_EDR_GUARD) * 40 + 20 - BT_EDR_REACH * 40 };
#endif
