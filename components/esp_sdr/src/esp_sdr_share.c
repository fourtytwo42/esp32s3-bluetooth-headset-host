/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Radio time-sharing with a running Wi-Fi station. See esp_sdr_share.h. */
#include <errno.h>
#include <string.h>

#include "rx_lo.h"
#include "esp_sdr_priv.h"
#include <esp_sdr/esp_sdr_share.h>

/* Forced clear-channel state. rom_phy_disable_cca() sets bits 19 and 21 and clears 20 and 22, which reads as
 * two enables with their values. All four set make the MAC see a busy channel, so it defers as it would for
 * another station and counts no collision. The coexistence arbiter is unsuitable: a Bluetooth grant switches
 * the receive path away from the dump engine, and each one costs Wi-Fi a failed transmission. */
#define CCA_FORCE_REG  0x6001c074U
#define CCA_FORCE_BUSY GENMASK(22, 19)

/* Registers the SDR front end changes, in the order they are put back. */
static const uint32_t regs[] = {
	0x60006040U, 0x60006044U, 0x6000604cU, 0x600061e4U, 0x60006110U, 0x60006000U, AGC_FORCE_REG,
};
static uint32_t saved[ARRAY_SIZE(regs)], saved_cca;
static uint8_t pll62[2], pll63[3];
static uint32_t home_mhz;
static bool active, held;

bool esp_sdr_share_active(void) { return active; }
bool esp_sdr_share_held(void) { return held; }
void esp_sdr_hold(bool on)
{
	if (on) sdr_mutex_lock(&esp_sdr_lock);
	else sdr_mutex_unlock(&esp_sdr_lock);
}

int esp_sdr_share_begin(uint32_t wifi_mhz)
{
	if (active || esp_sdr_ready || wifi_mhz < 2412U || wifi_mhz > 2484U) return -EINVAL;
	home_mhz = wifi_mhz;
	saved_cca = REG_READ(CCA_FORCE_REG) & CCA_FORCE_BUSY;
	active = true;
	esp_sdr_share_take();
	sdr_busy_wait_us(3000);		/* let a frame in the air finish */
	for (unsigned i = 0; i < ARRAY_SIZE(regs); i++) saved[i] = REG_READ(regs[i]);
	regi2c_enter_critical();
	for (unsigned i = 0; i < 2; i++) pll62[i] = (uint8_t)rx_lo_read(0x62U, RX_LO_HOST, 1U + i);
	for (unsigned i = 0; i < 3; i++) pll63[i] = (uint8_t)rx_lo_read(0x63U, RX_LO_HOST, 3U + i);
	regi2c_exit_critical();
	int ret = esp_sdr_init();
	if (ret != 0) {
		esp_sdr_share_give();
		active = false;
	}
	return ret;
}

void esp_sdr_share_take(void)
{
	if (!active || held) return;
	REG_SET_BIT(CCA_FORCE_REG, CCA_FORCE_BUSY);
	held = true;
}

void esp_sdr_share_give(void)
{
	if (!active || !held) return;
	esp_sdr_rx_release();
	/* Learning a new channel goes through the vendor's full channel change. Undo it the same way. */
	if (esp_sdr_relearned) {
		set_chanfreq(home_mhz, 0);
		esp_sdr_relearned = false;
	}
	regi2c_enter_critical();
	rx_lo_select(false);
	rx_lo_write(0x62U, RX_LO_HOST, 1U, pll62[0]);
	rx_lo_write(0x62U, RX_LO_HOST, 2U, pll62[1]);
	rx_lo_write(0x63U, RX_LO_HOST, 0U, 0x07U);
	for (unsigned i = 0; i < 3; i++) rx_lo_write(0x63U, RX_LO_HOST, 3U + i, pll63[i]);
	rx_lo_write(0x63U, RX_LO_HOST, 0U, 0x17U);
	regi2c_exit_critical();
	rom_pbus_workmode();
	for (unsigned i = 0; i < ARRAY_SIZE(regs); i++) REG_WRITE(regs[i], saved[i]);
	sdr_busy_wait_us(20);
	held = false;
	REG_WRITE(CCA_FORCE_REG, (REG_READ(CCA_FORCE_REG) & ~CCA_FORCE_BUSY) | saved_cca);
}
