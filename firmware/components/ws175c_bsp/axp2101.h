#pragma once

#include <stdbool.h>

#include "esp_err.h"

esp_err_t axp2101_init(void);
bool axp2101_battery_connected(void);
bool axp2101_is_charging(void);
bool axp2101_is_charge_done(void);
bool axp2101_is_vbus_in(void);
esp_err_t axp2101_read_batt_mv(int *out_mv);
int axp2101_read_batt_percent(void);
void axp2101_shutdown(void);
bool axp2101_pwr_pressed(void);

/**
 * Ensure GNSS-related AXP rails stay on (1.75-G).
 * Does not toggle DC3 — cycling that rail blanks the AMOLED after UI init.
 */
esp_err_t axp2101_gnss_power_cycle(void);
