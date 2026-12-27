/**
 * @file I2C_Driver.c
 * @brief Legacy I2C API on top of the 1.75C BSP I2C master bus (SDA=15,
 * SCL=14).
 *
 * Hold the bus mutex only around individual transactions — except LC76G
 * write-then-read phases, which must stay atomic vs CST9217 touch.
 */

#include "I2C_Driver.h"

#include "bsp/esp32_s3_touch_amoled_1_75c.h"
#include "esp_lcd_touch_cst9217.h"

#include <stdlib.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "I2C_DRV";

/** Saved i2c.master log level while LC76G xfers run (NACKs are retried). */
static esp_log_level_t s_i2c_master_log_level = ESP_LOG_INFO;
static int s_i2c_log_suppress_depth;

static void i2c_master_log_suppress_begin(void) {
  if (s_i2c_log_suppress_depth == 0) {
    s_i2c_master_log_level = esp_log_level_get("i2c.master");
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
  }
  s_i2c_log_suppress_depth++;
}

static void i2c_master_log_suppress_end(void) {
  if (s_i2c_log_suppress_depth <= 0) {
    return;
  }
  s_i2c_log_suppress_depth--;
  if (s_i2c_log_suppress_depth == 0) {
    esp_log_level_set("i2c.master", s_i2c_master_log_level);
  }
}

static SemaphoreHandle_t s_bus_mtx;
static bool s_ui_ready;

#define I2C_DEV_CACHE_MAX 8U
#define LC76G_I2C_HZ 100000U
#define LC76G_I2C_ADDR_WRITE 0x50U
#define LC76G_I2C_ADDR_READ 0x54U
#define LC76G_I2C_ADDR_WRITE_DATA 0x58U

static i2c_master_dev_handle_t s_lc76g_dev_w;
static i2c_master_dev_handle_t s_lc76g_dev_r;
static i2c_master_dev_handle_t s_lc76g_dev_w58;
static bool s_lc76g_bus_ready;

typedef struct {
  uint8_t addr;
  uint32_t scl_hz;
  i2c_master_dev_handle_t dev;
  bool used;
} i2c_dev_cache_t;

static i2c_dev_cache_t s_dev_cache[I2C_DEV_CACHE_MAX];

static bool i2c_bus_lock_quick(void);

void I2C_Init(void) {
  if (s_bus_mtx == NULL) {
    s_bus_mtx = xSemaphoreCreateMutex();
  }
  (void)bsp_i2c_init();
  esp_lcd_touch_cst9217_set_bus_lock(
      (esp_lcd_touch_cst9217_bus_lock_fn)i2c_bus_lock_quick, i2c_bus_unlock);
}

void i2c_bus_mark_ui_ready(void) { s_ui_ready = true; }

bool i2c_bus_initialized(void) { return s_ui_ready; }

bool i2c_bus_lock(TickType_t timeout_ticks) {
  if (s_bus_mtx == NULL) {
    return false;
  }
  return xSemaphoreTake(s_bus_mtx, timeout_ticks) == pdTRUE;
}

/** Lock for CST9217 touch (must tolerate GNSS/PMIC on the same bus). */
static bool i2c_bus_lock_quick(void) {
  return i2c_bus_lock(pdMS_TO_TICKS(250));
}

void i2c_bus_unlock(void) {
  if (s_bus_mtx != NULL) {
    (void)xSemaphoreGive(s_bus_mtx);
  }
}

static void i2c_drop_cache(void) {
  for (size_t i = 0U; i < I2C_DEV_CACHE_MAX; i++) {
    if (!s_dev_cache[i].used) {
      continue;
    }
    (void)i2c_master_bus_rm_device(s_dev_cache[i].dev);
    s_dev_cache[i].used = false;
    s_dev_cache[i].dev = NULL;
  }
}

static void i2c_bus_recover_locked(void) {
  /* Drop only our cached dev handles — never i2c_master_bus_reset(), which
   * breaks the CST9217 esp_lcd panel_io device used by touch. */
  i2c_drop_cache();
}

void i2c_bus_recover(void) {
  if (!i2c_bus_lock(pdMS_TO_TICKS(200))) {
    return;
  }
  i2c_bus_recover_locked();
  i2c_bus_unlock();
}

static esp_err_t i2c_get_cached_dev(uint8_t addr, uint32_t scl_hz,
                                    i2c_master_dev_handle_t *out_dev) {
  if (out_dev == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  for (size_t i = 0U; i < I2C_DEV_CACHE_MAX; i++) {
    if (s_dev_cache[i].used && s_dev_cache[i].addr == addr &&
        s_dev_cache[i].scl_hz == scl_hz) {
      *out_dev = s_dev_cache[i].dev;
      return ESP_OK;
    }
  }

  i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
  if (bus == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  size_t slot = I2C_DEV_CACHE_MAX;
  for (size_t i = 0U; i < I2C_DEV_CACHE_MAX; i++) {
    if (!s_dev_cache[i].used) {
      slot = i;
      break;
    }
  }
  if (slot >= I2C_DEV_CACHE_MAX) {
    ESP_LOGE(TAG, "I2C dev cache full (addr=0x%02x)", (unsigned)addr);
    return ESP_ERR_NO_MEM;
  }

  i2c_device_config_t dev_cfg = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = addr,
      .scl_speed_hz = scl_hz,
  };

  i2c_master_dev_handle_t dev = NULL;
  esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &dev);
  if (err != ESP_OK) {
    return err;
  }

  s_dev_cache[slot].addr = addr;
  s_dev_cache[slot].scl_hz = scl_hz;
  s_dev_cache[slot].dev = dev;
  s_dev_cache[slot].used = true;
  *out_dev = dev;
  return ESP_OK;
}

static esp_err_t i2c_xfer_locked(uint8_t addr, uint32_t scl_hz,
                                 const uint8_t *wdata, size_t wlen,
                                 uint8_t *rdata, size_t rlen, bool write) {
  if (bsp_i2c_get_handle() == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  i2c_master_dev_handle_t dev = NULL;
  esp_err_t err = i2c_get_cached_dev(addr, scl_hz, &dev);
  if (err != ESP_OK) {
    return err;
  }

  if (write) {
    err = i2c_master_transmit(dev, wdata, wlen, I2C_MASTER_TIMEOUT_MS);
  } else {
    err = i2c_master_receive(dev, rdata, rlen, I2C_MASTER_TIMEOUT_MS);
  }

  if (err != ESP_OK) {
    i2c_bus_recover_locked();
  }
  return err;
}

static esp_err_t i2c_xfer_raw(uint8_t addr, const uint8_t *wdata, size_t wlen,
                              uint8_t *rdata, size_t rlen, bool write) {
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }
  const esp_err_t err =
      i2c_xfer_locked(addr, 100000U, wdata, wlen, rdata, rlen, write);
  i2c_bus_unlock();
  return err;
}

esp_err_t I2C_WriteRaw(uint8_t driver_addr, const uint8_t *data,
                       uint32_t length) {
  return i2c_xfer_raw(driver_addr, data, length, NULL, 0U, true);
}

esp_err_t I2C_ReadRaw(uint8_t driver_addr, uint8_t *data, uint32_t length) {
  return i2c_xfer_raw(driver_addr, NULL, 0U, data, length, false);
}

static esp_err_t i2c_lc76g_add_dev(uint8_t addr7,
                                   i2c_master_dev_handle_t *out) {
  i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
  if (bus == NULL) {
    return ESP_ERR_INVALID_STATE;
  }
  i2c_device_config_t dev_cfg = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = addr7,
      .scl_speed_hz = LC76G_I2C_HZ,
  };
  return i2c_master_bus_add_device(bus, &dev_cfg, out);
}

esp_err_t I2C_Lc76gBusInit(void) {
  if (s_lc76g_bus_ready && s_lc76g_dev_w != NULL && s_lc76g_dev_r != NULL &&
      s_lc76g_dev_w58 != NULL) {
    return ESP_OK;
  }
  s_lc76g_bus_ready = false;
  if (s_lc76g_dev_w != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_w);
    s_lc76g_dev_w = NULL;
  }
  if (s_lc76g_dev_r != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_r);
    s_lc76g_dev_r = NULL;
  }
  if (s_lc76g_dev_w58 != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_w58);
    s_lc76g_dev_w58 = NULL;
  }
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }

  esp_err_t err = i2c_lc76g_add_dev(LC76G_I2C_ADDR_WRITE, &s_lc76g_dev_w);
  if (err == ESP_OK) {
    err = i2c_lc76g_add_dev(LC76G_I2C_ADDR_READ, &s_lc76g_dev_r);
  }
  if (err == ESP_OK) {
    err = i2c_lc76g_add_dev(LC76G_I2C_ADDR_WRITE_DATA, &s_lc76g_dev_w58);
  }

  if (err == ESP_OK) {
    s_lc76g_bus_ready = true;
    ESP_LOGI(TAG, "LC76G I2C dev handles ready (100 kHz)");
  } else {
    if (s_lc76g_dev_w != NULL) {
      (void)i2c_master_bus_rm_device(s_lc76g_dev_w);
      s_lc76g_dev_w = NULL;
    }
    if (s_lc76g_dev_r != NULL) {
      (void)i2c_master_bus_rm_device(s_lc76g_dev_r);
      s_lc76g_dev_r = NULL;
    }
    if (s_lc76g_dev_w58 != NULL) {
      (void)i2c_master_bus_rm_device(s_lc76g_dev_w58);
      s_lc76g_dev_w58 = NULL;
    }
  }

  i2c_bus_unlock();
  return err;
}

static i2c_master_dev_handle_t i2c_lc76g_pick_dev(uint8_t addr7) {
  if (addr7 == LC76G_I2C_ADDR_WRITE) {
    return s_lc76g_dev_w;
  }
  if (addr7 == LC76G_I2C_ADDR_READ) {
    return s_lc76g_dev_r;
  }
  if (addr7 == LC76G_I2C_ADDR_WRITE_DATA) {
    return s_lc76g_dev_w58;
  }
  return NULL;
}

static esp_err_t i2c_lc76g_dev_xfer(i2c_master_dev_handle_t dev,
                                    const uint8_t *wdata, size_t wlen,
                                    uint8_t *rdata, size_t rlen) {
  if (dev == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  i2c_master_log_suppress_begin();
  esp_err_t err;
  if (wlen > 0U) {
    err = i2c_master_transmit(dev, wdata, wlen, I2C_MASTER_TIMEOUT_MS);
  } else if (rlen > 0U) {
    err = i2c_master_receive(dev, rdata, rlen, I2C_MASTER_TIMEOUT_MS);
  } else {
    err = ESP_ERR_INVALID_ARG;
  }
  i2c_master_log_suppress_end();
  return err;
}

static esp_err_t i2c_lc76g_xfer(uint8_t addr7, const uint8_t *wdata,
                                size_t wlen, uint8_t *rdata, size_t rlen) {
  if (!s_lc76g_bus_ready) {
    return ESP_ERR_INVALID_STATE;
  }
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }

  i2c_master_dev_handle_t dev = i2c_lc76g_pick_dev(addr7);
  esp_err_t err = i2c_lc76g_dev_xfer(dev, wdata, wlen, rdata, rlen);

  i2c_bus_unlock();
  return err;
}

static esp_err_t i2c_lc76g_write_then_read_locked(uint8_t waddr7,
                                                  const uint8_t *wdata,
                                                  size_t wlen, uint8_t raddr7,
                                                  uint8_t *rdata, size_t rlen,
                                                  uint32_t phase_delay_ms) {
  if (!s_lc76g_bus_ready) {
    return ESP_ERR_INVALID_STATE;
  }
  if (wdata == NULL || wlen == 0U || rdata == NULL || rlen == 0U) {
    return ESP_ERR_INVALID_ARG;
  }

  i2c_master_dev_handle_t wdev = i2c_lc76g_pick_dev(waddr7);
  i2c_master_dev_handle_t rdev = i2c_lc76g_pick_dev(raddr7);
  esp_err_t err = i2c_lc76g_dev_xfer(wdev, wdata, wlen, NULL, 0U);
  if (err == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(phase_delay_ms));
    err = i2c_lc76g_dev_xfer(rdev, NULL, 0U, rdata, rlen);
  }
  return err;
}

esp_err_t I2C_Lc76gWriteThenRead(uint8_t waddr7, const uint8_t *wdata,
                                 size_t wlen, uint8_t raddr7, uint8_t *rdata,
                                 size_t rlen, uint32_t phase_delay_ms) {
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }

  esp_err_t err = i2c_lc76g_write_then_read_locked(waddr7, wdata, wlen, raddr7,
                                                   rdata, rlen, phase_delay_ms);
  if (err != ESP_OK) {
    ESP_LOGD(TAG, "LC76G xfer w=0x%02x r=0x%02x %s", (unsigned)waddr7,
             (unsigned)raddr7, esp_err_to_name(err));
  }

  i2c_bus_unlock();
  return err;
}

esp_err_t I2C_Lc76gWriteThenReadLocked(uint8_t waddr7, const uint8_t *wdata,
                                       size_t wlen, uint8_t raddr7,
                                       uint8_t *rdata, size_t rlen,
                                       uint32_t phase_delay_ms) {
  return i2c_lc76g_write_then_read_locked(waddr7, wdata, wlen, raddr7, rdata,
                                          rlen, phase_delay_ms);
}

void I2C_Lc76gBusReset(void) {
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return;
  }
  if (s_lc76g_dev_w != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_w);
    s_lc76g_dev_w = NULL;
  }
  if (s_lc76g_dev_r != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_r);
    s_lc76g_dev_r = NULL;
  }
  if (s_lc76g_dev_w58 != NULL) {
    (void)i2c_master_bus_rm_device(s_lc76g_dev_w58);
    s_lc76g_dev_w58 = NULL;
  }
  s_lc76g_bus_ready = false;
  i2c_bus_unlock();
  (void)I2C_Lc76gBusInit();
}

esp_err_t I2C_Lc76gRecover(void) {
  static const uint8_t k_wake_cmd[] = {0x00, 0x10, 0x53, 0xAA,
                                       0x01, 0x00, 0x00, 0x00};
  static const uint8_t k_dummy = 0x00U;

  if (!s_lc76g_bus_ready) {
    return ESP_ERR_INVALID_STATE;
  }
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }

  esp_err_t err = i2c_lc76g_dev_xfer(s_lc76g_dev_w, k_wake_cmd,
                                     sizeof(k_wake_cmd), NULL, 0U);
  if (err == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(100));
    err = i2c_lc76g_dev_xfer(s_lc76g_dev_w58, &k_dummy, 1U, NULL, 0U);
  }

  i2c_bus_unlock();
  return err;
}

esp_err_t I2C_Lc76gWrite(const uint8_t *data, uint32_t length) {
  return I2C_Lc76gWriteAddr(LC76G_I2C_ADDR_WRITE, data, length);
}

esp_err_t I2C_Lc76gRead(uint8_t *data, uint32_t length) {
  return I2C_Lc76gReadAddr(LC76G_I2C_ADDR_READ, data, length);
}

esp_err_t I2C_Lc76gWriteAddr(uint8_t addr7, const uint8_t *data,
                             uint32_t length) {
  if (data == NULL || length == 0U) {
    return ESP_ERR_INVALID_ARG;
  }
  return i2c_lc76g_xfer(addr7, data, length, NULL, 0U);
}

esp_err_t I2C_Lc76gReadAddr(uint8_t addr7, uint8_t *data, uint32_t length) {
  if (data == NULL || length == 0U) {
    return ESP_ERR_INVALID_ARG;
  }
  return i2c_lc76g_xfer(addr7, NULL, 0U, data, length);
}

static esp_err_t i2c_xfer(uint8_t addr, uint8_t reg, uint8_t *data,
                          uint32_t len, bool write) {
  if (!i2c_bus_lock(pdMS_TO_TICKS(500))) {
    return ESP_ERR_TIMEOUT;
  }

  i2c_master_dev_handle_t dev = NULL;
  esp_err_t err = i2c_get_cached_dev(addr, 400000U, &dev);
  if (err != ESP_OK) {
    i2c_bus_unlock();
    return err;
  }

  if (write) {
    uint8_t *buf = (uint8_t *)malloc(len + 1U);
    if (buf == NULL) {
      i2c_bus_unlock();
      return ESP_ERR_NO_MEM;
    }
    buf[0] = reg;
    if (len > 0U) {
      memcpy(&buf[1], data, len);
    }
    err = i2c_master_transmit(dev, buf, len + 1U, I2C_MASTER_TIMEOUT_MS);
    free(buf);
  } else {
    err = i2c_master_transmit_receive(dev, &reg, 1U, data, len,
                                      I2C_MASTER_TIMEOUT_MS);
  }

  if (err != ESP_OK) {
    i2c_bus_recover_locked();
  }
  i2c_bus_unlock();
  return err;
}

esp_err_t I2C_Write(uint8_t driver_addr, uint8_t reg_addr,
                    const uint8_t *reg_data, uint32_t length) {
  return i2c_xfer(driver_addr, reg_addr, (uint8_t *)reg_data, length, true);
}

esp_err_t I2C_Read(uint8_t driver_addr, uint8_t reg_addr, uint8_t *reg_data,
                   uint32_t length) {
  return i2c_xfer(driver_addr, reg_addr, reg_data, length, false);
}
