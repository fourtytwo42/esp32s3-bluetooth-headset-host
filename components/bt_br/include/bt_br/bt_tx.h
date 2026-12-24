/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Bluetooth BR transmit path on esp_sdr: staged packet TX with fixed safety rules.
 * All TX safety rules live here and only here:
 *  - TX frequency only 2402-2480 MHz (anything else is refused);
 *  - power step default 0 (weakest), higher only by explicit setting, capped at 12,
 *    listed as +3 dBm in the vendor table and not measured here;
 *  - fast-lock must be on with a short settle (<= BT_TX_MAX_SETTLE_US);
 *  - every packet is rendered into the DAC banks before the TX session opens (CPU owns them);
 *  - a 3 ms watchdog is armed immediately before esp_sdr_tx_loop_begin_on(), and the measured
 *    front-end-on -> TX-off session length must be <= BT_TX_MAX_DURATION_US. */
#ifndef BT_BR_BT_TX_H
#define BT_BR_BT_TX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_TX_MAX_POWER_STEP 12
#define BT_TX_MAX_DURATION_US 3000U
#define BT_TX_MAX_SETTLE_US 500U
#define BT_TX_RATE_HZ 40000000U
#define BT_TX_SPS 40U

struct bt_tx_report {
	int rc_stage, rc_begin, rc_fire, rc_end;
	int freq_mhz, rx_mhz;
	int power_step;
	uint32_t target_cycle;
	uint32_t air_cycles;
	uint32_t counts[3];
	size_t total_samples;
	uint64_t t_stage_start, t_stage_done;
	uint64_t t_begin_start, t_begin_done;
	uint64_t t_fire_return, t_end_done;
	uint64_t t_front_on, t_front_off;
	uint32_t session_us;
	bool session_over_limit;
	bool watchdog_fired;
};

/* Initialize the fast GFSK TX synthesizer and the watchdog timer. Needs the radio initialized. */
int bt_tx_init(void);
/* Set TX power step 0..12 (default 0 = weakest esp_sdr step). Returns 0 or -EINVAL. */
int bt_tx_set_power(int step);
int bt_tx_get_power(void);
/* Set the single TX polarity flag: +1 = spec (bit 1 -> positive deviation), -1 = inverted. */
int bt_tx_set_sign(int sign);
int bt_tx_get_sign(void);

/* Stage (pre-render) nbits of GFSK baseband into the DAC banks before a TX session opens, while the
 * CPU owns the banks. Validates 2402..2480 MHz, the air/session limit, the fast-lock/short-settle
 * precondition and fills counts/air_cycles and the stage timestamps in rep. No RF is keyed here. */
int bt_tx_stage(const uint8_t *bits, size_t nbits, uint32_t mhz, struct bt_tx_report *rep);

/* The same in two steps, for a packet that must follow a reception closely. The first does the work that needs no
 * bank and may run while the bank is in use. */
int bt_tx_prepare(const uint8_t *bits, size_t nbits);
int bt_tx_stage_prepared(uint32_t mhz, struct bt_tx_report *rep);

/* A packet whose payload goes out at 2 Mbit/s: 126 bits of access code and header, then up to 496 bits of payload,
 * CRC included, already whitened. See bt_edr.h. Call bt_tx_edr_init() first,
 * with memory for its table that stays untouched until the last such packet is staged. */
#define BT_TX_EDR_WORDS 1920U
int bt_tx_edr_init(uint32_t *space, size_t words);
int bt_tx_stage_edr(const uint8_t *head, const uint8_t *payload, size_t nbits, uint32_t mhz, struct bt_tx_report *rep);

/* Send the staged packet: arm the 3 ms watchdog and start the 3 ms budget immediately before
 * esp_sdr_tx_loop_begin_on(), then begin -> fire -> end on rx_mhz back to back. target_cycle is the
 * first-sample cycle (32-bit CCOUNT), or 0 to fire 20 us after begin returns. Fills rep including
 * t_front_on/t_front_off and session_us (measured front-end on -> TX off). Returns 0, -EINVAL
 * (argument/precondition), -ETIME (target missed, watchdog fired or measured session > 3 ms), or an
 * esp_sdr error. The session is always ended (back to RX on rx_mhz) before returning. */
int bt_tx_send(uint32_t target_cycle, uint32_t rx_mhz, struct bt_tx_report *rep);

#endif
