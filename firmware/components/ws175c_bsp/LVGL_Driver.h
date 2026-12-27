#pragma once

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "Display_SPD2010.h"

#define LVGL_PARTIAL_LINES 50
#define EXAMPLE_LVGL_TICK_PERIOD_MS 2

extern lv_display_t *disp;

void LVGL_Init(void);
void lvgl_set_activity_callback(void (*cb)(void));
void lvgl_set_panel_wake_isr_callback(void (*cb)(BaseType_t *woken));
void lvgl_set_interactive_mode(bool interactive);
void lvgl_set_deep_sleep(bool sleeping);
bool lvgl_wait_touch_wake(uint32_t timeout_ms);
bool lvgl_probe_touch_press(uint16_t *out_x, uint16_t *out_y);
void lvgl_deliver_wake_tap(int32_t x, int32_t y);
void lvgl_invalidate_all(void);
/** Pump one LVGL frame and flush to the CO5300 panel (175C / esp_lv_adapter). */
void lvgl_pump_and_refresh(void);
void lvgl_set_default_screen_bg(uint32_t rgb);
void lvgl_force_refresh(void);
void lvgl_set_rotation_deg(uint16_t deg);
/** Invalidate after panel wake (software rotation needs no MADCTL reapply). */
void lvgl_reapply_rotation_deg(void);
void lvgl_reset_touch_state(void);
void lvgl_touch_prime_wake(int32_t x, int32_t y);
void lvgl_touch_sampler_start(int core, int priority);
void lvgl_touch_sampler_pause(bool paused);
void lvgl_touch_set_ui_wakeup_task(TaskHandle_t task);
void lvgl_notify_ui_task(void);
bool lvgl_touch_consume_ui_wakeup(void);
bool lvgl_touch_finger_down(void);

bool bsp_display_lock_compat(uint32_t timeout_ms);
void bsp_display_unlock_compat(void);
uint32_t lvgl_run_timer_handler(void);
