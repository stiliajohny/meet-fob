#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#define I2C_MASTER_TIMEOUT_MS 1000

/** Create bus mutex and call bsp_i2c_init() (safe from early PMIC boot). */
void I2C_Init(void);

/** True after LVGL/touch has finished bring-up on the shared I2C bus. */
bool i2c_bus_initialized(void);

/** Call from the UI task after CST9217 touch is registered. */
void i2c_bus_mark_ui_ready(void);

bool i2c_bus_lock(TickType_t timeout_ticks);
void i2c_bus_unlock(void);

/** Recover the master bus after a failed GNSS/PMIC transaction. */
void i2c_bus_recover(void);

esp_err_t I2C_Write(uint8_t driver_addr, uint8_t reg_addr, const uint8_t *reg_data,
                    uint32_t length);
esp_err_t I2C_Read(uint8_t driver_addr, uint8_t reg_addr, uint8_t *reg_data,
                   uint32_t length);
/** Raw I2C write/read without a leading register byte (LC76G GNSS). */
esp_err_t I2C_WriteRaw(uint8_t driver_addr, const uint8_t *data, uint32_t length);
esp_err_t I2C_ReadRaw(uint8_t driver_addr, uint8_t *data, uint32_t length);

/** LC76G-only xfer at 100 kHz (persistent dev handles, not dev cache). */
esp_err_t I2C_Lc76gBusInit(void);
esp_err_t I2C_Lc76gWrite(const uint8_t *data, uint32_t length);
esp_err_t I2C_Lc76gRead(uint8_t *data, uint32_t length);
esp_err_t I2C_Lc76gWriteAddr(uint8_t addr7, const uint8_t *data, uint32_t length);
esp_err_t I2C_Lc76gReadAddr(uint8_t addr7, uint8_t *data, uint32_t length);

/**
 * @brief LC76G command phase: write @waddr, delay, read @raddr under one bus lock.
 *
 * Required so CST9217 touch cannot interleave between 0x50 cmd and 0x54 read.
 */
esp_err_t I2C_Lc76gWriteThenRead(uint8_t waddr7, const uint8_t *wdata, size_t wlen,
                                 uint8_t raddr7, uint8_t *rdata, size_t rlen,
                                 uint32_t phase_delay_ms);

/** Same as above; caller must already hold i2c_bus_lock(). */
esp_err_t I2C_Lc76gWriteThenReadLocked(uint8_t waddr7, const uint8_t *wdata,
                                       size_t wlen, uint8_t raddr7,
                                       uint8_t *rdata, size_t rlen,
                                       uint32_t phase_delay_ms);

/** Quectel 0x58 wake sequence (single bus lock). Call only after repeated failures. */
esp_err_t I2C_Lc76gRecover(void);

/** Drop and recreate LC76G device handles (after I2C errors). */
void I2C_Lc76gBusReset(void);
