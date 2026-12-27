/**
 * @file meet_ble.h
 * @brief NimBLE GATT peripheral for the Chrome helper.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "meet_fob_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*meet_ble_status_cb_t)(uint8_t status, uint8_t camera, uint8_t mode,
                                    uint8_t character);
typedef void (*meet_ble_conn_cb_t)(bool connected);
typedef bool (*meet_ble_config_cb_t)(const meet_fob_sleep_config_t *cfg);
typedef void (*meet_ble_info_cb_t)(uint8_t out[MEET_FOB_INFO_LEN]);
typedef void (*meet_ble_cfg_read_cb_t)(meet_fob_sleep_config_t *cfg);

/** Start NimBLE advertising as Meet Fob. */
void meet_ble_init(meet_ble_status_cb_t on_status, meet_ble_conn_cb_t on_conn);

/** Register sleep config write/read and info snapshot providers. */
void meet_ble_set_power_cbs(meet_ble_config_cb_t on_config,
                            meet_ble_cfg_read_cb_t on_config_read,
                            meet_ble_info_cb_t on_info);

/** Notify the helper of a mute tap. No-op when nobody is subscribed. */
void meet_ble_notify_mute_tap(void);

/** Notify the helper of a one-byte Meet command. */
void meet_ble_notify_cmd(uint8_t cmd);

/** Publish the latest 8-byte Info payload. */
void meet_ble_publish_info(const uint8_t info[MEET_FOB_INFO_LEN]);

/** True while a helper is connected. */
bool meet_ble_connected(void);

/** Restart advertising (pairing). */
void meet_ble_advertise(void);

/** Stop advertising and drop the helper link before deep sleep. */
void meet_ble_stop(void);

/** Notify the helper of the latest OTA status snapshot. */
void meet_ble_publish_ota(const meet_fob_ota_status_t *status);

#ifdef __cplusplus
}
#endif
