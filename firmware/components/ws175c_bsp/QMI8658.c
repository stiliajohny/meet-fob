/**
 * @file QMI8658.c
 * @brief Minimal QMI8658 accelerometer driver (low-power, accel-only).
 */

#include "QMI8658.h"

#include "I2C_Driver.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "QMI8658";

#define QMI8658_ADDR_A 0x6A
#define QMI8658_ADDR_B 0x6B

#define QMI8658_REG_WHO_AM_I 0x00
#define QMI8658_REG_CTRL1 0x02
#define QMI8658_REG_CTRL2 0x03
#define QMI8658_REG_CTRL7 0x08
#define QMI8658_REG_CAL1_L 0x0B
#define QMI8658_REG_CAL1_H 0x0C
#define QMI8658_REG_CTRL9 0x0A
#define QMI8658_REG_STATUSINT 0x2D
#define QMI8658_REG_STATUS1 0x2F
#define QMI8658_REG_RESET 0x60
#define QMI8658_REG_AX_L 0x35

#define QMI8658_WHO_AM_I_VALUE 0x05
#define QMI8658_RESET_CMD 0xB0
#define QMI8658_CTRL9_CMD_WOM 0x08
#define QMI8658_CTRL9_CMD_ACK 0x00
#define QMI8658_CTRL7_ACC_EN 0x01
#define QMI8658_STATUS1_WOM 0x04

#define QMI8658_CTRL1_CFG 0x40
#define QMI8658_CTRL2_CFG 0x2D
#define QMI8658_CTRL7_CFG 0x01

#define QMI8658_CTRL9_POLL_MS 100U

static uint8_t s_addr;
static bool s_present;
static bool s_wom_active;

static esp_err_t write_reg(uint8_t reg, uint8_t val) {
  return I2C_Write(s_addr, reg, &val, 1U);
}

static esp_err_t read_reg(uint8_t reg, uint8_t *val) {
  return I2C_Read(s_addr, reg, val, 1U);
}

static esp_err_t probe_addr(uint8_t addr) {
  uint8_t id = 0U;
  const esp_err_t err = I2C_Read(addr, QMI8658_REG_WHO_AM_I, &id, 1U);
  if (err == ESP_OK && id == QMI8658_WHO_AM_I_VALUE) {
    return ESP_OK;
  }
  return ESP_ERR_NOT_FOUND;
}

static esp_err_t ensure_addr(void) {
  if (s_addr != 0U) {
    return ESP_OK;
  }
  if (probe_addr(QMI8658_ADDR_A) == ESP_OK) {
    s_addr = QMI8658_ADDR_A;
    return ESP_OK;
  }
  if (probe_addr(QMI8658_ADDR_B) == ESP_OK) {
    s_addr = QMI8658_ADDR_B;
    return ESP_OK;
  }
  return ESP_ERR_NOT_FOUND;
}

static esp_err_t ctrl9_wait_done(void) {
  uint8_t statusint = 0U;
  for (uint32_t i = 0U; i < QMI8658_CTRL9_POLL_MS; i++) {
    const esp_err_t err = read_reg(QMI8658_REG_STATUSINT, &statusint);
    if (err != ESP_OK) {
      return err;
    }
    if ((statusint & 0x80U) != 0U) {
      return ESP_OK;
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  ESP_LOGW(TAG, "CTRL9 timeout STATUSINT=0x%02X", statusint);
  return ESP_ERR_TIMEOUT;
}

static esp_err_t ctrl9_ack(void) {
  esp_err_t err = write_reg(QMI8658_REG_CTRL9, QMI8658_CTRL9_CMD_ACK);
  if (err != ESP_OK) {
    return err;
  }
  uint8_t statusint = 0U;
  for (uint32_t i = 0U; i < QMI8658_CTRL9_POLL_MS; i++) {
    err = read_reg(QMI8658_REG_STATUSINT, &statusint);
    if (err != ESP_OK) {
      return err;
    }
    if ((statusint & 0x80U) == 0U) {
      return ESP_OK;
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }
  return ESP_ERR_TIMEOUT;
}

esp_err_t QMI8658_Init(void) {
  s_present = false;
  s_wom_active = false;
  s_addr = 0U;

  if (ensure_addr() != ESP_OK) {
    ESP_LOGW(TAG, "not found on 0x%02X/0x%02X", QMI8658_ADDR_A, QMI8658_ADDR_B);
    return ESP_ERR_NOT_FOUND;
  }

  (void)write_reg(QMI8658_REG_RESET, QMI8658_RESET_CMD);
  vTaskDelay(pdMS_TO_TICKS(20));

  esp_err_t err = write_reg(QMI8658_REG_CTRL1, QMI8658_CTRL1_CFG);
  if (err == ESP_OK) {
    err = write_reg(QMI8658_REG_CTRL2, QMI8658_CTRL2_CFG);
  }
  if (err == ESP_OK) {
    err = write_reg(QMI8658_REG_CTRL7, QMI8658_CTRL7_CFG);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "config failed: %s", esp_err_to_name(err));
    return err;
  }

  s_present = true;
  ESP_LOGI(TAG, "ready at 0x%02X (low-power accel-only)", s_addr);
  return ESP_OK;
}

bool QMI8658_Present(void) { return s_present; }

esp_err_t QMI8658_Read_Accel(int16_t *ax, int16_t *ay, int16_t *az) {
  if (!s_present) {
    return ESP_ERR_INVALID_STATE;
  }
  uint8_t raw[6];
  const esp_err_t err = I2C_Read(s_addr, QMI8658_REG_AX_L, raw, sizeof(raw));
  if (err != ESP_OK) {
    return err;
  }
  if (ax != NULL) {
    *ax = (int16_t)((uint16_t)raw[0] | ((uint16_t)raw[1] << 8));
  }
  if (ay != NULL) {
    *ay = (int16_t)((uint16_t)raw[2] | ((uint16_t)raw[3] << 8));
  }
  if (az != NULL) {
    *az = (int16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));
  }
  return ESP_OK;
}

esp_err_t QMI8658_Configure_WoM(const qmi8658_wom_config_t *cfg) {
  if (cfg == NULL || cfg->threshold_mg == 0U) {
    return ESP_ERR_INVALID_ARG;
  }
  if (ensure_addr() != ESP_OK) {
    return ESP_ERR_NOT_FOUND;
  }

  esp_err_t err = write_reg(QMI8658_REG_CTRL7, 0x00);
  if (err != ESP_OK) {
    return err;
  }

  err = write_reg(QMI8658_REG_CTRL2, QMI8658_CTRL2_CFG);
  if (err != ESP_OK) {
    return err;
  }

  err = write_reg(QMI8658_REG_CAL1_L, cfg->threshold_mg);
  if (err != ESP_OK) {
    return err;
  }

  const uint8_t blank = cfg->blanking_samples & 0x3FU;
  const uint8_t cal1_h = (cfg->interrupt_pin == 2U) ? (uint8_t)(0x40U | blank)
                                                    : (uint8_t)(0x00U | blank);
  err = write_reg(QMI8658_REG_CAL1_H, cal1_h);
  if (err != ESP_OK) {
    return err;
  }

  uint8_t ctrl1 = QMI8658_CTRL1_CFG;
  err = read_reg(QMI8658_REG_CTRL1, &ctrl1);
  if (err != ESP_OK) {
    return err;
  }
  ctrl1 &= (uint8_t)~(0x08U | 0x10U);
  ctrl1 |= (cfg->interrupt_pin == 2U) ? 0x10U : 0x08U;
  err = write_reg(QMI8658_REG_CTRL1, ctrl1);
  if (err != ESP_OK) {
    return err;
  }

  err = write_reg(QMI8658_REG_CTRL9, QMI8658_CTRL9_CMD_WOM);
  if (err != ESP_OK) {
    return err;
  }
  err = ctrl9_wait_done();
  if (err != ESP_OK) {
    return err;
  }

  uint8_t status1 = 0U;
  (void)read_reg(QMI8658_REG_STATUS1, &status1);

  err = ctrl9_ack();
  if (err != ESP_OK) {
    return err;
  }

  err = write_reg(QMI8658_REG_CTRL7, QMI8658_CTRL7_ACC_EN);
  if (err != ESP_OK) {
    return err;
  }

  s_present = true;
  s_wom_active = true;
  ESP_LOGI(TAG, "WoM armed thr=%umg INT%u blank=%u",
           (unsigned)cfg->threshold_mg, (unsigned)cfg->interrupt_pin,
           (unsigned)blank);
  return ESP_OK;
}

bool QMI8658_WoM_Event_Pending(void) {
  if (!s_present && ensure_addr() != ESP_OK) {
    return false;
  }
  uint8_t status1 = 0U;
  if (read_reg(QMI8658_REG_STATUS1, &status1) != ESP_OK) {
    return false;
  }
  return (status1 & QMI8658_STATUS1_WOM) != 0U;
}

void QMI8658_Clear_WoM_Latch(void) {
  if (!s_present && ensure_addr() != ESP_OK) {
    return;
  }
  uint8_t status1 = 0U;
  (void)read_reg(QMI8658_REG_STATUS1, &status1);
}

esp_err_t QMI8658_Disarm_WoM(void) {
  s_wom_active = false;
  return QMI8658_Init();
}
