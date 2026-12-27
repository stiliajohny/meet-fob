/**
 * @file BAT_Driver.c
 * @brief Battery readings via AXP2101 fuel gauge.
 */

#include "BAT_Driver.h"

#include "axp2101.h"

#include "esp_log.h"

static const char *TAG = "BAT";

esp_err_t BAT_Init(void) { return axp2101_init(); }

esp_err_t BAT_Read_Millivolts(int *out_mv) {
  if (out_mv == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  const esp_err_t err = axp2101_read_batt_mv(out_mv);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "read failed: %s", esp_err_to_name(err));
  }
  return err;
}
