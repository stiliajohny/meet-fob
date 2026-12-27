/**
 * @file QMI8658.h
 * @brief Minimal QMI8658 accelerometer driver (low-power, accel-only).
 *
 * Targets the Waveshare ESP32-S3-Touch-LCD-1.46 onboard QST QMI8658 6-axis IMU.
 * Only the accelerometer is brought up, in the chip's low-power accel-only mode,
 * which is enough to detect device movement for waking the display.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** WoM threshold in milligrams (1 mg/LSB in CAL1_L). */
typedef struct {
  uint8_t threshold_mg;
  /** Accel samples to ignore after arming (0..63). */
  uint8_t blanking_samples;
  /** 1 = INT1, 2 = INT2 (routed to TCA9554 EXIO on this board). */
  uint8_t interrupt_pin;
} qmi8658_wom_config_t;

/**
 * @brief Probe the QMI8658 on the shared I2C bus and configure low-power accel.
 *
 * Tries both I2C addresses (0x6A/0x6B), verifies WHO_AM_I, soft-resets, then
 * enables the accelerometer only at a low output data rate. Safe to call again
 * to re-probe. Requires I2C_Init() to have run first.
 *
 * @return ESP_OK when the sensor is found and configured, else an esp_err_t.
 */
esp_err_t QMI8658_Init(void);

/**
 * @brief True once QMI8658_Init() has found and configured the sensor.
 */
bool QMI8658_Present(void);

/**
 * @brief Read the latest raw accelerometer sample (signed 16-bit per axis).
 *
 * @param ax,ay,az Out params for the X/Y/Z axes; any may be NULL.
 * @return ESP_OK on a successful I2C read.
 */
esp_err_t QMI8658_Read_Accel(int16_t *ax, int16_t *ay, int16_t *az);

/**
 * @brief Configure Wake-on-Motion and enter WoM accel-only mode.
 *
 * Requires I2C_Init(). Uses CTRL9 command 0x08 per the QMI8658C datasheet.
 */
esp_err_t QMI8658_Configure_WoM(const qmi8658_wom_config_t *cfg);

/**
 * @brief True when STATUS1 reports a WoM event (bit 2); reading clears the latch.
 */
bool QMI8658_WoM_Event_Pending(void);

/**
 * @brief Read STATUS1 to discard any latched WoM event after arming.
 */
void QMI8658_Clear_WoM_Latch(void);

/**
 * @brief Leave WoM mode and restore normal low-power accel polling config.
 */
esp_err_t QMI8658_Disarm_WoM(void);

#ifdef __cplusplus
}
#endif
