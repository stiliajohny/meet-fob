/**
 * @file LVGL_Driver.c
 * @brief LVGL 9 via Waveshare esp_lv_adapter on the 1.75C CO5300 panel.
 */

#include "LVGL_Driver.h"

#include "Display_SPD2010.h"
#include "bsp/esp32_s3_touch_amoled_1_75c.h"
#include "esp_log.h"

static const char *TAG = "LVGL";

#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void (*s_activity_cb)(void);
static bool s_deep_sleep;
static TaskHandle_t s_ui_wakeup_task;
static volatile bool s_ui_wakeup_pending;
static uint16_t s_rotation_deg;
static uint8_t *s_rot_buf;
static size_t s_rot_buf_bytes;

lv_display_t *disp;

static lv_display_rotation_t lv_rotation_from_deg(uint16_t deg) {
  switch (deg % 360U) {
  case 90U:
    return LV_DISPLAY_ROTATION_90;
  case 180U:
    return LV_DISPLAY_ROTATION_180;
  case 270U:
    return LV_DISPLAY_ROTATION_270;
  default:
    return LV_DISPLAY_ROTATION_0;
  }
}

/**
 * @brief Software rotate + blit for CO5300 (esp_lv_adapter skips rotation on
 *        ESP_LV_ADAPTER_PANEL_IF_OTHER).
 */
static esp_err_t lvgl_adapter_draw_bitmap(lv_display_t *lv_disp,
                                          esp_lcd_panel_handle_t panel,
                                          int x_start, int y_start, int x_end,
                                          int y_end, const void *color_map,
                                          void *user_ctx) {
  (void)user_ctx;

  lv_area_t area = {
      .x1 = (lv_coord_t)x_start,
      .y1 = (lv_coord_t)y_start,
      .x2 = (lv_coord_t)(x_end - 1),
      .y2 = (lv_coord_t)(y_end - 1),
  };

  lv_area_t draw_area = area;
  const void *draw_map = color_map;
  const lv_display_rotation_t rot = lv_display_get_rotation(lv_disp);

  if (rot != LV_DISPLAY_ROTATION_0) {
    const lv_color_format_t cf = lv_display_get_color_format(lv_disp);
    const int32_t src_w = lv_area_get_width(&area);
    const int32_t src_h = lv_area_get_height(&area);
    const uint32_t src_stride =
        lv_draw_buf_width_to_stride((uint32_t)src_w, cf);
    lv_display_rotate_area(lv_disp, &draw_area);
    const int32_t dst_w = lv_area_get_width(&draw_area);
    const int32_t dst_h = lv_area_get_height(&draw_area);
    const uint32_t dst_stride =
        lv_draw_buf_width_to_stride((uint32_t)dst_w, cf);
    const size_t need = (size_t)dst_stride * (size_t)dst_h;

    if (s_rot_buf_bytes < need) {
      uint8_t *next = heap_caps_realloc(s_rot_buf, need,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (next == NULL) {
        next = heap_caps_realloc(s_rot_buf, need, MALLOC_CAP_INTERNAL);
      }
      s_rot_buf = next;
      s_rot_buf_bytes = s_rot_buf != NULL ? need : 0U;
    }
    if (s_rot_buf == NULL) {
      ESP_LOGE(TAG, "rotate buffer alloc failed (%u bytes)", (unsigned)need);
      return ESP_ERR_NO_MEM;
    }
    lv_draw_sw_rotate(color_map, s_rot_buf, src_w, src_h, (int32_t)src_stride,
                      (int32_t)dst_stride, rot, cf);
    draw_map = s_rot_buf;
  }

  return esp_lcd_panel_draw_bitmap(panel, draw_area.x1, draw_area.y1,
                                   draw_area.x2 + 1, draw_area.y2 + 1,
                                   draw_map);
}

void LVGL_Init(void) {
  ESP_LOGI(TAG, "Initialize LVGL via esp_lv_adapter (466x466 CO5300)");

  bsp_display_cfg_t cfg = {
      .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
      .rotation = ESP_LV_ADAPTER_ROTATE_0,
      .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
      .touch_flags =
          {
              .swap_xy = 0,
              .mirror_x = 1,
              .mirror_y = 1,
          },
  };

  disp = bsp_display_start_with_config(&cfg);
  if (disp == NULL) {
    ESP_LOGE(TAG, "bsp_display_start failed");
    return;
  }

  const esp_lv_adapter_draw_bitmap_callbacks_t draw_cbs = {
      .custom_draw_bitmap = lvgl_adapter_draw_bitmap,
  };
  if (esp_lv_adapter_set_draw_bitmap_callbacks(disp, &draw_cbs, NULL) !=
      ESP_OK) {
    ESP_LOGE(TAG, "draw bitmap callback registration failed");
  }

  /* Default LVGL screen is white; paint dark before the adapter task shows it.
   */
  if (esp_lv_adapter_lock(-1) == ESP_OK) {
    lvgl_set_default_screen_bg(0x0A0C10U);
    (void)esp_lv_adapter_refresh_now(disp);
    esp_lv_adapter_unlock();
  }

  ESP_LOGI(TAG, "LVGL display ready");
}

void lvgl_set_default_screen_bg(uint32_t rgb) {
  lv_obj_t *scr = lv_screen_active();
  if (scr == NULL) {
    return;
  }
  lv_obj_set_style_bg_color(scr, lv_color_hex(rgb), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_invalidate(scr);
}

void lvgl_force_refresh(void) {
  if (disp != NULL) {
    (void)esp_lv_adapter_refresh_now(disp);
  }
}

void lvgl_pump_and_refresh(void) {
  (void)lv_timer_handler();
  lvgl_force_refresh();
}

void lvgl_set_activity_callback(void (*cb)(void)) { s_activity_cb = cb; }

void lvgl_set_panel_wake_isr_callback(void (*cb)(BaseType_t *woken)) {
  (void)cb;
}

void lvgl_set_interactive_mode(bool interactive) { (void)interactive; }

void lvgl_set_deep_sleep(bool sleeping) {
  s_deep_sleep = sleeping;
  if (sleeping) {
    ESP_LOGI(TAG, "LVGL deep sleep");
    return;
  }
  lvgl_invalidate_all();
  ESP_LOGI(TAG, "LVGL active");
}

bool lvgl_wait_touch_wake(uint32_t timeout_ms) {
  (void)timeout_ms;
  return false;
}

bool lvgl_probe_touch_press(uint16_t *out_x, uint16_t *out_y) {
  (void)out_x;
  (void)out_y;
  return false;
}

void lvgl_deliver_wake_tap(int32_t x, int32_t y) {
  (void)x;
  (void)y;
}

void lvgl_invalidate_all(void) {
  if (disp != NULL) {
    lv_obj_invalidate(lv_screen_active());
  }
}

void lvgl_set_rotation_deg(uint16_t deg) {
  if (disp == NULL) {
    return;
  }

  s_rotation_deg = (uint16_t)(deg % 360U);
  const lv_display_rotation_t rot = lv_rotation_from_deg(s_rotation_deg);

  if (!bsp_display_lock(500U)) {
    ESP_LOGW(TAG, "rotation: display lock timeout");
    return;
  }

  if (lv_display_get_rotation(disp) != rot) {
    lv_display_set_rotation(disp, rot);
  }
  lvgl_invalidate_all();
  bsp_display_unlock();

  (void)esp_lv_adapter_refresh_now(disp);
  ESP_LOGI(TAG, "display rotation set to %u deg", (unsigned)s_rotation_deg);
}

void lvgl_reapply_rotation_deg(void) {
  if (disp == NULL) {
    return;
  }
  lvgl_invalidate_all();
}

void lvgl_reset_touch_state(void) {}

void lvgl_touch_prime_wake(int32_t x, int32_t y) {
  (void)x;
  (void)y;
}

void lvgl_touch_sampler_start(int core, int priority) {
  (void)core;
  (void)priority;
}

void lvgl_touch_sampler_pause(bool paused) { (void)paused; }

void lvgl_touch_set_ui_wakeup_task(TaskHandle_t task) {
  s_ui_wakeup_task = task;
}

void lvgl_notify_ui_task(void) {
  s_ui_wakeup_pending = true;
  if (s_ui_wakeup_task != NULL) {
    xTaskNotifyGive(s_ui_wakeup_task);
  }
}

bool lvgl_touch_consume_ui_wakeup(void) {
  if (!s_ui_wakeup_pending) {
    return false;
  }
  s_ui_wakeup_pending = false;
  return true;
}

bool lvgl_touch_finger_down(void) {
  if (s_activity_cb != NULL) {
    /* Activity callback is driven by touch in the UI loop on this board. */
  }
  return false;
}

bool bsp_display_lock_compat(uint32_t timeout_ms) {
  return bsp_display_lock(timeout_ms == 0U ? 0U : timeout_ms);
}

void bsp_display_unlock_compat(void) { bsp_display_unlock(); }

uint32_t lvgl_run_timer_handler(void) {
  if (s_deep_sleep) {
    return 1000U;
  }
  if (!bsp_display_lock(1U)) {
    return 1U;
  }
  const uint32_t delay = lv_timer_handler();
  bsp_display_unlock();
  if (s_activity_cb != NULL) {
    /* noop: adapter handles touch refresh */
  }
  return delay;
}
