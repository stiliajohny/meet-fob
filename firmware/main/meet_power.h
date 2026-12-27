/**
 * @file meet_power.h
 * @brief Idle dim, screen-off, and PWR-wake deep sleep.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "meet_fob_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Re-enter deep sleep when the wake cause is not the PWR button. */
void meet_power_handle_wakeup(void);

/** Load NVS settings and start the idle timer task. */
void meet_power_start(void);

/** Reset the idle timer and restore the active panel if needed. */
void meet_power_notify_activity(void);

/**
 * If the panel is off, wake it and return true so the caller can drop the tap.
 */
bool meet_power_consume_wake(void);

/** Current stage: active, dim, or screen off. */
uint8_t meet_power_stage(void);

/** Copy the persisted sleep configuration. */
void meet_power_get_config(meet_fob_sleep_config_t *cfg);

/** Validate, persist, and apply a new sleep configuration. */
bool meet_power_set_config(const meet_fob_sleep_config_t *cfg);

/** Fill the BLE Info snapshot from PMIC, USB, and sleep state. */
void meet_power_fill_info(meet_fob_info_t *info);

/** Keep the panel awake and skip idle sleep while firmware is updating. */
void meet_power_set_inhibit_sleep(bool inhibit);

#ifdef __cplusplus
}
#endif
