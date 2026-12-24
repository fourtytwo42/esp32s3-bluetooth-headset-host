/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * Time-share the radio between ESP-IDF's running Wi-Fi station and this SDR driver.
 *
 *   connect Wi-Fi with WIFI_PS_NONE and a 20 MHz channel
 *   esp_sdr_share_begin(mhz)    snapshot Wi-Fi's radio state. Returns holding the radio.
 *   ...tune every channel once so later retunes are fast...
 *   esp_sdr_share_give()        Wi-Fi runs again
 *   then for each Bluetooth exchange
 *   esp_sdr_share_take()        Wi-Fi starts no new frame
 *   wait ESP_SDR_SHARE_GUARD_US, use esp_sdr_* and bt_tx_* as usual
 *   esp_sdr_share_give()
 *
 * While the radio is held the Wi-Fi MAC sees a busy channel and waits. A frame already in the air is not
 * aborted, hence the guard. Frames sent to the station while it is away depend on the access point's retries.
 * Call everything from the one task that owns the SDR. Do not scan, change channel or stop Wi-Fi while
 * sharing. take and give do nothing unless begin succeeded, so the same code runs without Wi-Fi.
 */
#ifndef ESP_SDR_SHARE_H_
#define ESP_SDR_SHARE_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Time for one ordinary Wi-Fi frame to finish between take and the first retune. */
#define ESP_SDR_SHARE_GUARD_US 300U

/** wifi_mhz: centre of the station's 20 MHz channel. 0, -EINVAL, or an esp_sdr_init() error. */
int esp_sdr_share_begin(uint32_t wifi_mhz);
bool esp_sdr_share_active(void);
bool esp_sdr_share_held(void);
void esp_sdr_share_take(void);
void esp_sdr_share_give(void);
/** Keep the driver for the calling task, so that each of its calls takes the lock without FreeRTOS. */
void esp_sdr_hold(bool on);

#ifdef __cplusplus
}
#endif
#endif /* ESP_SDR_SHARE_H_ */
