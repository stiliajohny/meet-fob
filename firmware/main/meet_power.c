/**
 * @file meet_power.c
 * @brief Idle dim, screen-off, and PWR-wake deep sleep.
 */

#include "meet_power.h"

#include "meet_ble.h"

#include "Display_SPD2010.h"
#include "PWR_Key.h"
#include "axp2101.h"

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "meet_power";

#define MEET_POWER_ACTIVE_BRIGHT 70u
#define MEET_POWER_DIM_BRIGHT 20u
#define MEET_POWER_TICK_MS 200u
#define MEET_POWER_INFO_MS 5000u
#define MEET_POWER_PANEL_WAKE_MS 40u
#define MEET_POWER_GPIO_PWR GPIO_NUM_3
#define MEET_POWER_NVS_NS "meet"
#define MEET_POWER_CORE 0

static meet_fob_sleep_config_t s_cfg;
static uint8_t s_stage = MEET_FOB_SLEEP_ACTIVE;
static int64_t s_last_activity_us;
static int64_t s_last_info_us;
static bool s_wake_click_guard;
static bool s_pwr_was_pressed;
static volatile bool s_wake_req;
static volatile bool s_inhibit_sleep;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void meet_power_enter_deep_sleep(void);

static uint32_t meet_power_idle_ms(void) {
  const int64_t idle_us = esp_timer_get_time() - s_last_activity_us;
  if (idle_us <= 0) {
    return 0;
  }
  return (uint32_t)(idle_us / 1000);
}

static void meet_power_mark_activity(void) {
  s_last_activity_us = esp_timer_get_time();
}

static void meet_power_panel_on(uint8_t brightness) {
  if (panel_handle != NULL) {
    (void)esp_lcd_panel_disp_on_off(panel_handle, true);
  }
  vTaskDelay(pdMS_TO_TICKS(MEET_POWER_PANEL_WAKE_MS));
  Set_Backlight(brightness);
}

static void meet_power_panel_off(void) {
  Set_Backlight(0);
  if (panel_handle != NULL) {
    (void)esp_lcd_panel_disp_on_off(panel_handle, false);
  }
}

static void meet_power_apply_stage(uint8_t stage) {
  if (stage == s_stage) {
    return;
  }

  if (stage == MEET_FOB_SLEEP_ACTIVE) {
    meet_power_panel_on(MEET_POWER_ACTIVE_BRIGHT);
    s_wake_click_guard = (s_stage == MEET_FOB_SLEEP_OFF);
    ESP_LOGI(TAG, "active");
  } else if (stage == MEET_FOB_SLEEP_DIM) {
    if (s_stage == MEET_FOB_SLEEP_OFF) {
      meet_power_panel_on(MEET_POWER_DIM_BRIGHT);
    } else {
      Set_Backlight(MEET_POWER_DIM_BRIGHT);
    }
    ESP_LOGI(TAG, "dim");
  } else if (stage == MEET_FOB_SLEEP_OFF) {
    meet_power_panel_off();
    ESP_LOGI(TAG, "screen off");
  }

  s_stage = stage;
}

static void meet_power_load_nvs(void) {
  meet_fob_sleep_config_default(&s_cfg);
  nvs_handle_t nvs;
  if (nvs_open(MEET_POWER_NVS_NS, NVS_READONLY, &nvs) != ESP_OK) {
    return;
  }

  meet_fob_sleep_config_t loaded = s_cfg;
  uint8_t enabled = loaded.enabled;
  if (nvs_get_u8(nvs, "sleep_en", &enabled) == ESP_OK) {
    loaded.enabled = enabled;
  }
  (void)nvs_get_u16(nvs, "dim_s", &loaded.dim_s);
  (void)nvs_get_u16(nvs, "off_s", &loaded.off_s);
  (void)nvs_get_u16(nvs, "deep_s", &loaded.deep_s);
  nvs_close(nvs);

  if (meet_fob_sleep_config_valid(&loaded)) {
    s_cfg = loaded;
  }
}

static bool meet_power_save_nvs(const meet_fob_sleep_config_t *cfg) {
  nvs_handle_t nvs;
  if (nvs_open(MEET_POWER_NVS_NS, NVS_READWRITE, &nvs) != ESP_OK) {
    return false;
  }
  esp_err_t err = nvs_set_u8(nvs, "sleep_en", cfg->enabled);
  if (err == ESP_OK) {
    err = nvs_set_u16(nvs, "dim_s", cfg->dim_s);
  }
  if (err == ESP_OK) {
    err = nvs_set_u16(nvs, "off_s", cfg->off_s);
  }
  if (err == ESP_OK) {
    err = nvs_set_u16(nvs, "deep_s", cfg->deep_s);
  }
  if (err == ESP_OK) {
    err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err == ESP_OK;
}

static void meet_power_publish_info(void) {
  meet_fob_info_t info;
  uint8_t payload[MEET_FOB_INFO_LEN];
  meet_power_fill_info(&info);
  meet_fob_info_pack(&info, payload);
  meet_ble_publish_info(payload);
  s_last_info_us = esp_timer_get_time();
}

static void meet_power_enter_deep_sleep(void) {
  ESP_LOGI(TAG, "deep sleep (PWR wake only)");
  meet_power_panel_off();
  meet_ble_stop();
  vTaskDelay(pdMS_TO_TICKS(200));

  (void)rtc_gpio_init(MEET_POWER_GPIO_PWR);
  (void)rtc_gpio_set_direction(MEET_POWER_GPIO_PWR, RTC_GPIO_MODE_INPUT_ONLY);
  (void)rtc_gpio_pullup_en(MEET_POWER_GPIO_PWR);
  (void)rtc_gpio_pulldown_dis(MEET_POWER_GPIO_PWR);
  ESP_ERROR_CHECK(esp_sleep_enable_ext0_wakeup(MEET_POWER_GPIO_PWR, 0));
  esp_deep_sleep_start();
}

static void meet_power_wake_now(void) {
  const uint8_t prev = s_stage;
  meet_power_mark_activity();
  if (s_stage != MEET_FOB_SLEEP_ACTIVE) {
    meet_power_apply_stage(MEET_FOB_SLEEP_ACTIVE);
  }
  if (prev != MEET_FOB_SLEEP_ACTIVE) {
    meet_power_publish_info();
  }
}

static void meet_power_task(void *arg) {
  (void)arg;
  meet_power_mark_activity();
  s_last_info_us = 0;

  for (;;) {
    const bool pwr = PWR_Key_Pressed();
    if (pwr && !s_pwr_was_pressed) {
      s_wake_req = true;
    }
    s_pwr_was_pressed = pwr;

    if (s_wake_req) {
      s_wake_req = false;
      meet_power_wake_now();
    }

    if (!s_cfg.enabled || s_inhibit_sleep) {
      if (s_inhibit_sleep) {
        meet_power_mark_activity();
      }
      if (s_stage != MEET_FOB_SLEEP_ACTIVE) {
        meet_power_apply_stage(MEET_FOB_SLEEP_ACTIVE);
        meet_power_publish_info();
      }
    } else {
      const uint32_t idle_ms = meet_power_idle_ms();
      if (idle_ms >= (uint32_t)s_cfg.deep_s * 1000u) {
        meet_power_enter_deep_sleep();
      } else if (idle_ms >= (uint32_t)s_cfg.off_s * 1000u) {
        if (s_stage != MEET_FOB_SLEEP_OFF) {
          meet_power_apply_stage(MEET_FOB_SLEEP_OFF);
          meet_power_publish_info();
        }
      } else if (idle_ms >= (uint32_t)s_cfg.dim_s * 1000u) {
        if (s_stage != MEET_FOB_SLEEP_DIM) {
          meet_power_apply_stage(MEET_FOB_SLEEP_DIM);
          meet_power_publish_info();
        }
      }
    }

    const int64_t now = esp_timer_get_time();
    if (meet_ble_connected() &&
        (now - s_last_info_us) >= ((int64_t)MEET_POWER_INFO_MS * 1000)) {
      meet_power_publish_info();
    }

    vTaskDelay(pdMS_TO_TICKS(MEET_POWER_TICK_MS));
  }
}

void meet_power_handle_wakeup(void) {
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
    return;
  }
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_EXT0) {
    ESP_LOGI(TAG, "deep sleep wake: PWR");
    return;
  }
  ESP_LOGW(TAG, "deep sleep wake cause=%d; sleeping again", (int)cause);
  meet_power_enter_deep_sleep();
}

void meet_power_start(void) {
  meet_power_load_nvs();
  s_stage = MEET_FOB_SLEEP_ACTIVE;
  meet_power_mark_activity();
  const BaseType_t ok = xTaskCreatePinnedToCore(
      meet_power_task, "meet_power", 4096, NULL, 4, NULL, MEET_POWER_CORE);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "power task create failed");
  } else {
    ESP_LOGI(TAG, "sleep enabled=%u dim=%us off=%us deep=%us",
             (unsigned)s_cfg.enabled, (unsigned)s_cfg.dim_s,
             (unsigned)s_cfg.off_s, (unsigned)s_cfg.deep_s);
  }
}

void meet_power_notify_activity(void) {
  s_wake_req = true;
  meet_power_mark_activity();
}

bool meet_power_consume_wake(void) {
  if (s_stage == MEET_FOB_SLEEP_OFF || s_wake_click_guard) {
    s_wake_click_guard = false;
    meet_power_notify_activity();
    return true;
  }
  meet_power_notify_activity();
  return false;
}

uint8_t meet_power_stage(void) { return s_stage; }

void meet_power_get_config(meet_fob_sleep_config_t *cfg) {
  if (cfg == NULL) {
    return;
  }
  portENTER_CRITICAL(&s_lock);
  *cfg = s_cfg;
  portEXIT_CRITICAL(&s_lock);
}

bool meet_power_set_config(const meet_fob_sleep_config_t *cfg) {
  if (!meet_fob_sleep_config_valid(cfg)) {
    return false;
  }
  if (!meet_power_save_nvs(cfg)) {
    ESP_LOGW(TAG, "NVS save failed");
    return false;
  }
  portENTER_CRITICAL(&s_lock);
  s_cfg = *cfg;
  portEXIT_CRITICAL(&s_lock);
  s_wake_req = true;
  ESP_LOGI(TAG, "config enabled=%u dim=%us off=%us deep=%us",
           (unsigned)cfg->enabled, (unsigned)cfg->dim_s, (unsigned)cfg->off_s,
           (unsigned)cfg->deep_s);
  return true;
}

void meet_power_fill_info(meet_fob_info_t *info) {
  if (info == NULL) {
    return;
  }
  const int pct = axp2101_read_batt_percent();
  info->battery = (pct < 0 || pct > 100) ? MEET_FOB_BATT_UNKNOWN : (uint8_t)pct;
  info->flags = 0;
  if (axp2101_is_charging()) {
    info->flags |= MEET_FOB_INFO_FLAG_CHARGING;
  }
  if (axp2101_is_vbus_in()) {
    info->flags |= MEET_FOB_INFO_FLAG_USB;
  }
  if (s_cfg.enabled) {
    info->flags |= MEET_FOB_INFO_FLAG_SLEEP_EN;
  }
  info->stage = s_stage;
  info->flags |= MEET_FOB_INFO_FLAG_OTA;
  info->fw_major = MEET_FOB_FW_MAJOR;
  info->fw_minor = MEET_FOB_FW_MINOR;
  info->fw_patch = MEET_FOB_FW_PATCH;
}

void meet_power_set_inhibit_sleep(bool inhibit) {
  s_inhibit_sleep = inhibit;
  if (inhibit) {
    meet_power_notify_activity();
  }
}
