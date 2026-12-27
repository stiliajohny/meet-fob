/**
 * @file PWR_Key.h
 * @brief Soft power latch (PWR side button) for the Waveshare
 *        ESP32-S3-Touch-LCD-1.46.
 *
 * The PWR button is not a hard switch. Pressing it feeds the battery boost
 * converter so the ESP32 boots; firmware must then drive SYS_EN (GPIO7) high
 * to keep the board powered after release. While running, the button pulls
 * SYS_OUT (GPIO6) low, so firmware can detect a long press and drive SYS_EN
 * low again to cut battery power.
 *
 * On USB power the rail cannot be cut, so "off" falls back to deep sleep with
 * the PWR button as the wake source.
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief PWR-off prompt phases reported to the UI layer. */
typedef enum {
  PWR_PROMPT_START = 0,   /**< Button just pressed; show countdown overlay. */
  PWR_PROMPT_COUNTING,    /**< Button held; update countdown (held_ms). */
  PWR_PROMPT_CONFIRM,     /**< Hold complete; show Yes/No confirmation. */
  PWR_PROMPT_CANCEL,      /**< Released early; hide overlay. */
} pwr_prompt_state_t;

typedef void (*pwr_key_prompt_cb_t)(pwr_prompt_state_t state, uint32_t held_ms,
                                    uint32_t hold_ms);

/**
 * @brief Gate boot on a long PWR press and latch battery power.
 *
 * Call first thing in app_main(). Behaviour by reset reason:
 * - Cold power-on / deep-sleep wake with PWR held: requires the button to
 *   stay pressed for @p hold_on_ms before latching SYS_EN. An early release
 *   powers the device back off (battery: rail collapses; USB: deep sleep).
 * - Cold power-on without PWR held (USB plug-in, flashing): latches
 *   immediately.
 * - Any other reset (esp_restart, OTA, brownout): latches immediately so
 *   software resets never drop power.
 *
 * @param hold_on_ms Required press duration to power on, in milliseconds.
 */
void PWR_Key_Boot_Gate(uint32_t hold_on_ms);

/**
 * @brief Start the background task that opens the power-off dialog on PWR tap.
 *
 * A short press then release opens the Yes/No dialog (so the user can still
 * touch the screen). Call PWR_Key_Power_Off() only after the user taps Power
 * off. Call PWR_Key_Reset_Prompt() when the overlay is dismissed.
 *
 * @param hold_off_ms Unused (kept for API compatibility).
 * @param on_prompt Callback invoked when the button is pressed (may run from
 *                  the monitor task; queue for the UI task before touching LVGL).
 * @param core_id   CPU core for the monitor task (pin with the UI stack).
 */
esp_err_t PWR_Key_Start_Monitor(uint32_t hold_off_ms,
                                pwr_key_prompt_cb_t on_prompt, int core_id);

/**
 * @brief Clear the monitor's awaiting-UI state after the overlay is dismissed.
 */
void PWR_Key_Reset_Prompt(void);

/** True while the PWR button is held (GPIO6 low). */
bool PWR_Key_Pressed(void);

/**
 * @brief While the display sleeps, use GPIO ISR wake instead of polling.
 *
 * @param asleep When true the monitor task blocks and a PWR press signals
 *               @p wake_sem from ISR. When false normal tap-to-confirm polling
 *               resumes.
 * @param wake_sem Binary semaphore given on PWR press during display sleep.
 * @param monitor_task Task to notify when leaving display-sleep mode.
 */
void PWR_Key_Set_Display_Sleep(bool asleep, SemaphoreHandle_t wake_sem,
                               TaskHandle_t monitor_task);

/** Monitor task handle (valid after PWR_Key_Start_Monitor succeeds). */
TaskHandle_t PWR_Key_Monitor_Task(void);

/**
 * @brief Cut battery power now (SYS_EN low); on USB fall back to deep sleep
 *        with the PWR button as the wake source. Never returns.
 */
void PWR_Key_Power_Off(void) __attribute__((noreturn));

/**
 * @brief Enter deep sleep with optional SYS_EN hold (soft off on battery).
 *
 * @param keep_latch When true, keeps SYS_EN high so the rail stays up for
 *                   motion wake on battery. When false, drives SYS_EN low
 *                   (battery rail drops; USB may still run deep sleep).
 */
void PWR_Key_Enter_Deep_Sleep(bool keep_latch) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
