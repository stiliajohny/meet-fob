/**
 * @file meet_emoji.h
 * @brief Embedded Meet emoji and control icons for the round UI.
 */
#pragma once

#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_image_dsc_t meet_emoji_heart;
extern const lv_image_dsc_t meet_emoji_up;
extern const lv_image_dsc_t meet_emoji_party;
extern const lv_image_dsc_t meet_emoji_clap;
extern const lv_image_dsc_t meet_emoji_laugh;
extern const lv_image_dsc_t meet_emoji_wow;
extern const lv_image_dsc_t meet_emoji_sad;
extern const lv_image_dsc_t meet_emoji_think;
extern const lv_image_dsc_t meet_emoji_down;
extern const lv_image_dsc_t meet_icon_cam;
extern const lv_image_dsc_t meet_icon_react;

/** Reaction emoji in Meet order, index 0..8. */
const lv_image_dsc_t *meet_emoji_react(uint8_t index);

#ifdef __cplusplus
}
#endif
