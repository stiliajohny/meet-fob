/**
 * @file meet_face.h
 * @brief Named idle sprites and Meet-alert animation.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Load the last saved character, defaulting to Luma. */
void meet_face_init(void);

/** Build the character overlay on @p parent. */
void meet_face_create(lv_obj_t *parent);

/** Overlay object used for tap, long-press, and swipe events. */
lv_obj_t *meet_face_root(void);

/** Show or hide the character overlay. */
void meet_face_set_visible(bool visible);

/** Draw Luma, Mochi, or Bit. Invalid ids fall back to Luma. */
void meet_face_set_character(uint8_t character);

/** Current character id. */
uint8_t meet_face_character(void);

/** Idle blink/look, or the Meet-alert loop. */
void meet_face_set_alert(bool alert);

/** Pause animation while the panel is asleep or OTA is active. */
void meet_face_set_paused(bool paused);

#ifdef __cplusplus
}
#endif
