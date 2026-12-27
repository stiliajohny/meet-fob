/**
 * @file axp2101.c
 * @brief Minimal AXP2101 PMIC access for battery and power control.
 */

#include "axp2101.h"

#include "I2C_Driver.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "AXP2101";

#define AXP2101_ADDR 0x34U
#define AXP2101_STATUS1 0x00U
#define AXP2101_STATUS2 0x01U
#define AXP2101_COMMON_CONFIG 0x10U
#define AXP2101_ADC_DATA0 0x34U
#define AXP2101_ADC_DATA1 0x35U
#define AXP2101_BAT_PERCENT 0xA4U
#define AXP2101_CHIP_ID 0x03U
#define AXP2101_CHIP_ID_VAL 0x4AU
#define AXP2101_TS_PIN_CTRL 0x50U
#define AXP2101_CHG_CTRL 0x18U
#define AXP2101_ICC_CFG 0x62U
#define AXP2101_ADC_EN 0x30U
#define AXP2101_DC_ONOFF 0x80U
#define AXP2101_DC1_VOLT 0x82U
#define AXP2101_DC3_VOLT 0x84U
#define AXP2101_ALDO_EN_L 0x90U
#define AXP2101_ALDO_EN_H 0x91U
#define AXP2101_ALDO1_VOLT 0x92U
#define AXP2101_ALDO2_VOLT 0x93U
#define AXP2101_ALDO3_VOLT 0x94U
#define AXP2101_ALDO4_VOLT 0x95U

/* reg50[4]=1: TS is external fixed input and does not gate the charger. */
#define AXP2101_TS_FIXED_INPUT 0x10U
/* reg18: fuel gauge (bit3) + cell charge enable (bit1). */
#define AXP2101_CHG_FG_ENABLE 0x0AU
/* reg62[4:0]=10000 → 1000 mA fast-charge (display + radio load headroom). */
#define AXP2101_ICC_1000MA 0x10U

static bool s_ready;

static esp_err_t axp_read(uint8_t reg, uint8_t *val) {
  return I2C_Read(AXP2101_ADDR, reg, val, 1U);
}

static esp_err_t axp_write(uint8_t reg, uint8_t val) {
  return I2C_Write(AXP2101_ADDR, reg, &val, 1U);
}

static esp_err_t axp_set_bit(uint8_t reg, uint8_t bit) {
  uint8_t val = 0U;
  esp_err_t err = axp_read(reg, &val);
  if (err != ESP_OK) {
    return err;
  }
  val |= (uint8_t)(1U << bit);
  return axp_write(reg, val);
}

static esp_err_t axp_update_bits(uint8_t reg, uint8_t mask, uint8_t val) {
  uint8_t cur = 0U;
  esp_err_t err = axp_read(reg, &cur);
  if (err != ESP_OK) {
    return err;
  }
  return axp_write(reg, (uint8_t)((cur & (uint8_t)(~mask)) | (val & mask)));
}

#if CONFIG_TRACKER_TAG_DISP_WAVESHARE_S3_175C ||                               \
    CONFIG_TRACKER_TAG_DISP_WAVESHARE_S3_175G
static esp_err_t axp2101_enable_audio_rails(void) {
  const uint8_t aldo1_v = (uint8_t)((3300U - 500U) / 100U);
  esp_err_t err = axp_write(AXP2101_ALDO1_VOLT, aldo1_v);
  if (err != ESP_OK) {
    return err;
  }
  err = axp_set_bit(AXP2101_ALDO_EN_L, 0U);
  if (err != ESP_OK) {
    return err;
  }
  uint8_t en = 0U;
  (void)axp_read(AXP2101_ALDO_EN_L, &en);
  ESP_LOGI(TAG, "ALDO1 enabled (reg90=0x%02x)", en);
  return ESP_OK;
}
#endif

#if CONFIG_TRACKER_TAG_HAS_LC76G_GNSS
static esp_err_t axp2101_enable_board_rails(void) {
  uint8_t dc_onoff = 0U;
  esp_err_t err = axp_read(AXP2101_DC_ONOFF, &dc_onoff);
  if (err != ESP_OK) {
    return err;
  }

  /* POR on 1.75-G is typically 0x0f (all DC rails). Only ensure DC3 stays on.
   */
  err = axp_set_bit(AXP2101_DC_ONOFF, 2U);
  if (err != ESP_OK) {
    return err;
  }

  uint8_t dc_after = 0U;
  (void)axp_read(AXP2101_DC_ONOFF, &dc_after);
  ESP_LOGI(TAG, "DC_ONOFF 0x%02x->0x%02x (DC3=%s)", dc_onoff, dc_after,
           (dc_after & (1U << 2)) != 0U ? "on" : "off");
  return ESP_OK;
}
#endif

#if CONFIG_TRACKER_TAG_HAS_LC76G_GNSS
esp_err_t axp2101_gnss_power_cycle(void) {
  if (!s_ready) {
    const esp_err_t init_err = axp2101_init();
    if (init_err != ESP_OK) {
      return init_err;
    }
  }

  /* Do not toggle DC3. On Waveshare 1.75-G, DC3 is the 1.2V rail — clearing
   * it after the AMOLED is up blanks the panel while UI state stays ACTIVE.
   * GNSS recovery belongs on the I2C bus / module reset path instead. */
  const esp_err_t err = axp2101_enable_board_rails();
  if (err != ESP_OK) {
    return err;
  }
  ESP_LOGI(TAG, "GNSS rail ensure (DC3 left on; no power cycle)");
  return ESP_OK;
}
#else
esp_err_t axp2101_gnss_power_cycle(void) { return ESP_ERR_NOT_SUPPORTED; }
#endif

esp_err_t axp2101_init(void) {
  if (s_ready) {
    return ESP_OK;
  }

  I2C_Init();

  uint8_t id = 0U;
  esp_err_t err = axp_read(AXP2101_CHIP_ID, &id);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C read failed: %s", esp_err_to_name(err));
    return err;
  }
  if (id != AXP2101_CHIP_ID_VAL) {
    ESP_LOGE(TAG, "unexpected chip id 0x%02X (expected 0x%02X)", id,
             AXP2101_CHIP_ID_VAL);
    return ESP_ERR_NOT_FOUND;
  }

  /* No NTC on TS: use fixed external input so charger is not blocked. */
  (void)axp_update_bits(AXP2101_TS_PIN_CTRL, AXP2101_TS_FIXED_INPUT,
                        AXP2101_TS_FIXED_INPUT);

  /* Explicitly enable fuel gauge + cell charging. */
  (void)axp_update_bits(AXP2101_CHG_CTRL, AXP2101_CHG_FG_ENABLE,
                        AXP2101_CHG_FG_ENABLE);

  /* Raise fast-charge above the 300 mA POR default. */
  (void)axp_write(AXP2101_ICC_CFG, AXP2101_ICC_1000MA);

  /* Enable ADC channels used for battery / VBUS reporting. */
  (void)axp_set_bit(AXP2101_ADC_EN, 0U); /* VBAT */
  (void)axp_set_bit(AXP2101_ADC_EN, 1U); /* VBUS */
  (void)axp_set_bit(AXP2101_ADC_EN, 2U); /* VSYS */

#if CONFIG_TRACKER_TAG_DISP_WAVESHARE_S3_175C ||                               \
    CONFIG_TRACKER_TAG_DISP_WAVESHARE_S3_175G
  err = axp2101_enable_audio_rails();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "audio rails: %s", esp_err_to_name(err));
  }
#endif

#if CONFIG_TRACKER_TAG_HAS_LC76G_GNSS
  err = axp2101_enable_board_rails();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "board rails: %s", esp_err_to_name(err));
  } else {
    ESP_LOGI(TAG, "board rails: DC3 ensured (POR ALDO/DC left intact)");
    vTaskDelay(pdMS_TO_TICKS(500));
  }
#endif

  s_ready = true;
  ESP_LOGI(TAG, "AXP2101 ready (charge=1000mA TS=disabled)");
  return ESP_OK;
}

bool axp2101_battery_connected(void) {
  uint8_t st = 0U;
  if (axp_read(AXP2101_STATUS1, &st) != ESP_OK) {
    return false;
  }
  return (st & (1U << 3)) != 0U;
}

bool axp2101_is_charging(void) {
  uint8_t st = 0U;
  if (axp_read(AXP2101_STATUS2, &st) != ESP_OK) {
    return false;
  }
  const uint8_t phase = st & 0x07U;
  if (phase == 0x01U || phase == 0x02U || phase == 0x03U) {
    return true;
  }
  return ((st >> 5) & 0x03U) == 0x01U;
}

bool axp2101_is_charge_done(void) {
  uint8_t st = 0U;
  if (axp_read(AXP2101_STATUS2, &st) != ESP_OK) {
    return false;
  }
  return (st & 0x07U) == 0x04U;
}

bool axp2101_is_vbus_in(void) {
  uint8_t st = 0U;
  if (axp_read(AXP2101_STATUS1, &st) != ESP_OK) {
    return false;
  }
  return (st & (1U << 5)) != 0U;
}

esp_err_t axp2101_read_batt_mv(int *out_mv) {
  if (out_mv == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!axp2101_battery_connected()) {
    *out_mv = 0;
    return ESP_OK;
  }

  uint8_t hi = 0U;
  uint8_t lo = 0U;
  esp_err_t err = axp_read(AXP2101_ADC_DATA0, &hi);
  if (err != ESP_OK) {
    return err;
  }
  err = axp_read(AXP2101_ADC_DATA1, &lo);
  if (err != ESP_OK) {
    return err;
  }

  const uint16_t raw = (uint16_t)(((hi & 0x1FU) << 8) | lo);
  *out_mv = (int)raw;
  return ESP_OK;
}

int axp2101_read_batt_percent(void) {
  if (!axp2101_battery_connected()) {
    return -1;
  }
  uint8_t pct = 0U;
  if (axp_read(AXP2101_BAT_PERCENT, &pct) != ESP_OK) {
    return -1;
  }
  return (int)pct;
}

void axp2101_shutdown(void) { (void)axp_set_bit(AXP2101_COMMON_CONFIG, 0U); }

bool axp2101_pwr_pressed(void) {
  uint8_t st = 0U;
  if (axp_read(AXP2101_STATUS1, &st) != ESP_OK) {
    return false;
  }
  /* PEK pressed (short) status bit. */
  return (st & (1U << 0)) != 0U;
}
