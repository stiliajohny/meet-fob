/**
 * @file PWR_Key.c
 * @brief PWR button via AXP2101 (1.75C has no GPIO6/7 latch).
 */

#include "PWR_Key.h"

#include "axp2101.h"

#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "PWR_KEY";

#define PWR_KEY_POLL_MS 50U

static pwr_key_prompt_cb_t s_prompt_cb;
static bool s_awaiting_ui;
static bool s_block_until_release;
static bool s_display_sleep;
static SemaphoreHandle_t s_display_wake_sem;
static TaskHandle_t s_monitor_task;

static bool pwr_key_pressed(void) { return axp2101_pwr_pressed(); }

static void pwr_key_monitor_task(void *arg) {
  (void)arg;
  bool was_pressed = false;

  for (;;) {
    if (s_display_sleep) {
      if (pwr_key_pressed()) {
        if (s_display_wake_sem != NULL) {
          (void)xSemaphoreGive(s_display_wake_sem);
        }
        if (s_monitor_task != NULL) {
          xTaskNotifyGive(s_monitor_task);
        }
      }
      (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }

    const bool pressed = pwr_key_pressed();
    if (pressed && !was_pressed && !s_block_until_release &&
        s_prompt_cb != NULL) {
      s_awaiting_ui = true;
      s_prompt_cb(PWR_PROMPT_START, 0U, 0U);
    } else if (!pressed && was_pressed && s_awaiting_ui &&
               s_prompt_cb != NULL) {
      s_awaiting_ui = false;
      s_prompt_cb(PWR_PROMPT_CANCEL, 0U, 0U);
    }
    was_pressed = pressed;
    vTaskDelay(pdMS_TO_TICKS(PWR_KEY_POLL_MS));
  }
}

void PWR_Key_Boot_Gate(uint32_t hold_on_ms) {
  (void)hold_on_ms;
  (void)axp2101_init();
  ESP_LOGI(TAG, "boot gate: AXP2101 power path active");
}

esp_err_t PWR_Key_Start_Monitor(uint32_t hold_off_ms,
                                pwr_key_prompt_cb_t on_prompt, int core_id) {
  (void)hold_off_ms;

  s_prompt_cb = on_prompt;
  if (s_monitor_task != NULL) {
    return ESP_OK;
  }

  const BaseType_t ok = xTaskCreatePinnedToCore(
      pwr_key_monitor_task, "pwr_key", 3072, NULL, 5, &s_monitor_task, core_id);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "monitor task create failed");
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "PWR monitor started (AXP2101 PEK)");
  return ESP_OK;
}

void PWR_Key_Reset_Prompt(void) {
  s_awaiting_ui = false;
  s_block_until_release = false;
}

bool PWR_Key_Pressed(void) { return pwr_key_pressed(); }

void PWR_Key_Set_Display_Sleep(bool asleep, SemaphoreHandle_t wake_sem,
                               TaskHandle_t monitor_task) {
  (void)monitor_task;
  s_display_sleep = asleep;
  s_display_wake_sem = wake_sem;
  if (!asleep && s_monitor_task != NULL) {
    xTaskNotifyGive(s_monitor_task);
  }
}

TaskHandle_t PWR_Key_Monitor_Task(void) { return s_monitor_task; }

void PWR_Key_Power_Off(void) {
  ESP_LOGI(TAG, "AXP2101 shutdown");
  axp2101_shutdown();
  vTaskDelay(pdMS_TO_TICKS(500));
  esp_deep_sleep_start();
}

void PWR_Key_Enter_Deep_Sleep(bool keep_latch) {
  (void)keep_latch;
  ESP_LOGI(TAG, "deep sleep (AXP2101 PEK wake)");
  esp_deep_sleep_start();
}
