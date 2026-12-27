/**
 * @file meet_ui.h
 * @brief Round 466x466 Meet mute UI.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*meet_ui_cmd_cb_t)(uint8_t cmd);
typedef void (*meet_ui_long_cb_t)(void);

/** Start the LVGL task: mute, camera, and reaction swipe pages. */
void meet_ui_start(meet_ui_cmd_cb_t on_cmd, meet_ui_long_cb_t on_long);

/** Apply WAIT / LIVE / MUTED / PAIRING on the round screen. */
void meet_ui_set_status(uint8_t status);

/** Show helper camera state: unknown / on / off. */
void meet_ui_set_camera(uint8_t camera);

/** Show whether the Chrome helper BLE session is connected. */
void meet_ui_set_helper(bool connected);

/** Show USB cable and BLE helper link icons. */
void meet_ui_set_links(bool usb, bool ble);

/** Show or hide the firmware-update overlay and percent complete. */
void meet_ui_set_ota(bool active, uint8_t percent);

/** Apply Face / Prompt / Meet on the round screen. */
void meet_ui_set_mode(uint8_t mode);

/** Draw Luma, Mochi, or Bit while Face or Prompt is showing. */
void meet_ui_set_character(uint8_t character);

#ifdef __cplusplus
}
#endif
