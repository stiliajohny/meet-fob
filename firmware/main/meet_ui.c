/**
 * @file meet_ui.c
 * @brief Round 466x466 Meet mute, camera, and reaction swipe UI.
 */

#include "meet_ui.h"

#include "meet_emoji.h"
#include "meet_face.h"
#include "meet_fob_protocol.h"
#include "meet_power.h"

#include "Display_SPD2010.h"
#include "I2C_Driver.h"
#include "LVGL_Driver.h"
#include "bsp/esp32_s3_touch_amoled_1_75c.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "meet_ui";

#define MEET_DISC_MARGIN_PX 66
#define MEET_UI_CORE 1
#define MEET_PAGE_MUTE 0
#define MEET_PAGE_CAMERA 1
#define MEET_PAGE_REACT 2
#define MEET_PAGE_COUNT 3

static meet_ui_cmd_cb_t s_on_cmd;
static meet_ui_long_cb_t s_on_long;
static lv_obj_t *s_tiles;
static lv_obj_t *s_mute_tile;
static lv_obj_t *s_cam_tile;
static lv_obj_t *s_react_tile;
static lv_obj_t *s_link;
static lv_obj_t *s_state;
static lv_obj_t *s_sub;
static lv_obj_t *s_hint;
static lv_obj_t *s_actions;
static lv_obj_t *s_cam_chip_lbl;
static lv_obj_t *s_cam_state;
static lv_obj_t *s_cam_sub;
static lv_obj_t *s_cam_hint;
static lv_obj_t *s_react_hint;
static lv_obj_t *s_dots[MEET_PAGE_COUNT];
static lv_obj_t *s_usb_icon;
static lv_obj_t *s_ble_icon;
static lv_obj_t *s_ota_overlay;
static lv_obj_t *s_ota_state;
static lv_obj_t *s_ota_sub;
static lv_obj_t *s_prompt;
static lv_obj_t *s_swipe;
static lv_obj_t *s_link_row;
static lv_obj_t *s_dot_row;
static uint8_t s_status = MEET_FOB_STATUS_WAIT;
static uint8_t s_camera = MEET_FOB_CAM_UNKNOWN;
static uint8_t s_mode = MEET_FOB_MODE_FACE;
static uint8_t s_page = MEET_PAGE_MUTE;
static bool s_helper;
static bool s_usb_link;
static bool s_ble_link;
static bool s_long_fired;
static bool s_ota_active;
static uint8_t s_ota_percent;
static bool s_swipe_open;

static bool meet_ui_in_call(void) {
  return meet_fob_status_in_call(s_status);
}

static bool meet_ui_pairing(void) {
  return s_status == MEET_FOB_STATUS_PAIRING;
}

static bool meet_ui_meet_controls(void) {
  return s_mode == MEET_FOB_MODE_MEET || meet_ui_pairing();
}

static bool meet_ui_can_swipe_meet(void) {
  return s_helper && s_mode == MEET_FOB_MODE_FACE && meet_ui_in_call() &&
         !meet_ui_pairing() && !s_ota_active;
}

static void meet_ui_emit(uint8_t cmd) {
  if (s_ota_active) {
    return;
  }
  if (s_on_cmd != NULL) {
    s_on_cmd(cmd);
  }
}

static lv_obj_t *meet_ui_safe_column(lv_obj_t *parent) {
  lv_obj_t *safe = lv_obj_create(parent);
  lv_obj_remove_style_all(safe);
  lv_obj_set_size(safe, 466 - (MEET_DISC_MARGIN_PX * 2),
                  466 - (MEET_DISC_MARGIN_PX * 2));
  lv_obj_center(safe);
  lv_obj_set_flex_flow(safe, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(safe, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(safe, 44, LV_PART_MAIN);
  lv_obj_set_style_pad_bottom(safe, 28, LV_PART_MAIN);
  lv_obj_clear_flag(safe, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(safe, LV_OBJ_FLAG_GESTURE_BUBBLE);
  return safe;
}

static void meet_ui_apply_links_locked(void) {
  if (s_usb_icon != NULL) {
    lv_obj_set_style_text_opa(s_usb_icon, s_usb_link ? LV_OPA_COVER : LV_OPA_30,
                              LV_PART_MAIN);
  }
  if (s_ble_icon != NULL) {
    lv_obj_set_style_text_opa(s_ble_icon, s_ble_link ? LV_OPA_COVER : LV_OPA_30,
                              LV_PART_MAIN);
  }
}

static void meet_ui_set_dots_locked(uint8_t page) {
  for (uint8_t i = 0; i < MEET_PAGE_COUNT; i++) {
    if (s_dots[i] == NULL) {
      continue;
    }
    lv_obj_set_style_bg_opa(s_dots[i], i == page ? LV_OPA_COVER : LV_OPA_40,
                            LV_PART_MAIN);
  }
}

static void meet_ui_apply_camera_locked(void) {
  if (s_cam_state == NULL) {
    return;
  }

  const char *state = "CAM";
  const char *sub = "Camera";
  const char *hint = "Tap to toggle";
  uint32_t bg = 0x16324F;
  uint32_t fg = 0xF4F7FB;

  if (!s_helper) {
    state = "CAM";
    sub = "Needs helper";
    hint = "Connect Chrome helper";
  } else if (!meet_ui_in_call()) {
    state = "CAM";
    sub = "Join a Meet call";
    hint = "Swipe for reactions";
  } else if (s_camera == MEET_FOB_CAM_OFF) {
    bg = 0xD7263D;
    fg = 0xFFF4F4;
    state = "OFF";
    sub = "Camera off";
    hint = "Tap to turn on";
  } else if (s_camera == MEET_FOB_CAM_ON) {
    bg = 0x0F9D58;
    fg = 0x062214;
    state = "ON";
    sub = "Camera on";
    hint = "Tap to turn off";
  }

  if (s_cam_tile != NULL) {
    lv_obj_set_style_bg_color(s_cam_tile, lv_color_hex(bg), LV_PART_MAIN);
  }
  lv_obj_set_style_text_color(s_cam_state, lv_color_hex(fg), LV_PART_MAIN);
  lv_obj_set_style_text_color(s_cam_sub, lv_color_hex(fg), LV_PART_MAIN);
  lv_obj_set_style_text_color(s_cam_hint, lv_color_hex(fg), LV_PART_MAIN);
  lv_label_set_text(s_cam_state, state);
  lv_label_set_text(s_cam_sub, sub);
  lv_label_set_text(s_cam_hint, hint);

  if (s_cam_chip_lbl != NULL) {
    if (s_camera == MEET_FOB_CAM_OFF) {
      lv_label_set_text(s_cam_chip_lbl, "OFF");
    } else if (s_camera == MEET_FOB_CAM_ON) {
      lv_label_set_text(s_cam_chip_lbl, "ON");
    } else {
      lv_label_set_text(s_cam_chip_lbl, "CAM");
    }
  }

  if (s_react_hint != NULL) {
    if (!s_helper) {
      lv_label_set_text(s_react_hint, "Connect Chrome helper");
    } else if (!meet_ui_in_call()) {
      lv_label_set_text(s_react_hint, "Join a Meet call");
    } else {
      lv_label_set_text(s_react_hint, "Tap a reaction");
    }
  }
}

static void meet_ui_apply_locked(uint8_t status) {
  uint32_t bg = 0x232A33;
  uint32_t fg = 0xD7DEE8;
  const char *link = "NO LINK";
  const char *state = "WAIT";
  const char *sub = "Waiting for Meet";
  const char *hint = "Swipe for camera";

  switch (status) {
  case MEET_FOB_STATUS_LIVE:
    bg = 0x0F9D58;
    fg = 0x062214;
    link = "LINKED";
    state = "LIVE";
    sub = "Microphone on";
    hint = "Tap to mute";
    break;
  case MEET_FOB_STATUS_MUTED:
    bg = 0xD7263D;
    fg = 0xFFF4F4;
    link = "LINKED";
    state = "MUTED";
    sub = "Microphone off";
    hint = "Tap to unmute";
    break;
  case MEET_FOB_STATUS_PAIRING:
    bg = 0x1D6FD1;
    fg = 0xF3F8FF;
    link = "PAIRING";
    state = "BLE";
    sub = "Connect from Chrome";
    hint = "Keep PWR for power";
    break;
  default:
    break;
  }

  lv_obj_t *scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, lv_color_hex(bg), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_link, lv_color_hex(fg), LV_PART_MAIN);
  lv_obj_set_style_text_color(s_state, lv_color_hex(fg), LV_PART_MAIN);
  lv_obj_set_style_text_color(s_sub, lv_color_hex(fg), LV_PART_MAIN);
  lv_obj_set_style_text_color(s_hint, lv_color_hex(fg), LV_PART_MAIN);
  lv_label_set_text(s_link, link);
  lv_label_set_text(s_state, state);
  lv_label_set_text(s_sub, sub);
  lv_label_set_text(s_hint, hint);

  for (uint8_t i = 0; i < MEET_PAGE_COUNT; i++) {
    if (s_dots[i] != NULL) {
      lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(fg), LV_PART_MAIN);
    }
  }
  if (s_usb_icon != NULL) {
    lv_obj_set_style_text_color(s_usb_icon, lv_color_hex(fg), LV_PART_MAIN);
  }
  if (s_ble_icon != NULL) {
    lv_obj_set_style_text_color(s_ble_icon, lv_color_hex(fg), LV_PART_MAIN);
  }

  meet_ui_apply_links_locked();
  meet_ui_apply_camera_locked();
}

static void meet_ui_set_chrome_locked(bool show) {
  if (s_link_row != NULL) {
    if (show) {
      lv_obj_clear_flag(s_link_row, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_link_row, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (s_dot_row != NULL) {
    if (show) {
      lv_obj_clear_flag(s_dot_row, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_dot_row, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

static void meet_ui_apply_mode_locked(void) {
  const bool pairing = meet_ui_pairing();
  const bool meet = meet_ui_meet_controls();
  const bool prompt = !pairing && !s_ota_active && s_mode == MEET_FOB_MODE_PROMPT;
  const bool face = !pairing && !s_ota_active && !meet;
  const bool swipe = meet_ui_can_swipe_meet() && s_swipe_open;

  if (s_tiles != NULL) {
    if (meet) {
      lv_obj_clear_flag(s_tiles, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_tiles, LV_OBJ_FLAG_HIDDEN);
    }
  }

  meet_face_set_visible(face && !swipe);
  meet_face_set_alert(prompt);
  meet_face_set_paused(s_ota_active);
  meet_ui_set_chrome_locked(meet);

  if (s_prompt != NULL) {
    if (prompt) {
      lv_obj_clear_flag(s_prompt, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_prompt, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (s_swipe != NULL) {
    if (swipe) {
      lv_obj_clear_flag(s_swipe, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_swipe, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (!meet_ui_can_swipe_meet()) {
    s_swipe_open = false;
  }
}

static void meet_ui_mute_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (lv_event_get_target(event) != lv_event_get_current_target(event)) {
    return;
  }
  if (code == LV_EVENT_PRESSED) {
    s_long_fired = false;
    if (meet_power_consume_wake()) {
      s_long_fired = true;
    }
    return;
  }
  if (code == LV_EVENT_LONG_PRESSED) {
    if (s_long_fired || s_ota_active) {
      return;
    }
    s_long_fired = true;
    if (s_on_long != NULL) {
      s_on_long();
    }
    return;
  }
  if (code == LV_EVENT_CLICKED && !s_long_fired) {
    if (meet_power_consume_wake()) {
      return;
    }
    if (!meet_ui_meet_controls()) {
      return;
    }
    meet_ui_emit(MEET_FOB_CMD_MUTE_TAP);
  }
}

static void meet_ui_cam_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    (void)meet_power_consume_wake();
    return;
  }
  if (code != LV_EVENT_CLICKED) {
    return;
  }
  lv_event_stop_bubbling(event);
  if (meet_power_consume_wake()) {
    return;
  }
  meet_ui_emit(MEET_FOB_CMD_CAMERA_TAP);
}

static void meet_ui_react_btn_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    (void)meet_power_consume_wake();
    return;
  }
  if (code != LV_EVENT_CLICKED) {
    return;
  }
  lv_event_stop_bubbling(event);
  if (meet_power_consume_wake()) {
    return;
  }
  if (s_tiles != NULL && s_react_tile != NULL) {
    lv_tileview_set_tile(s_tiles, s_react_tile, LV_ANIM_ON);
  }
}

static lv_obj_t *meet_ui_icon_chip(lv_obj_t *parent, const lv_image_dsc_t *icon,
                                   const char *text, lv_event_cb_t cb) {
  lv_obj_t *btn = lv_button_create(parent);
  lv_obj_set_size(btn, 140, 52);
  lv_obj_set_style_radius(btn, 26, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, lv_color_hex(0x11161C), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(btn, LV_OPA_80, LV_PART_MAIN);
  lv_obj_set_style_pad_hor(btn, 10, LV_PART_MAIN);
  lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(btn, 8, LV_PART_MAIN);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_PRESSED, NULL);

  lv_obj_t *img = lv_image_create(btn);
  lv_image_set_src(img, icon);
  lv_image_set_scale(img, 180);
  lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0xF4F7FB), LV_PART_MAIN);
  return lbl;
}

static void meet_ui_react_pick_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    (void)meet_power_consume_wake();
    return;
  }
  if (code != LV_EVENT_CLICKED) {
    return;
  }
  lv_event_stop_bubbling(event);
  if (meet_power_consume_wake()) {
    return;
  }
  const uint8_t index = (uint8_t)(uintptr_t)lv_event_get_user_data(event);
  meet_ui_emit(meet_fob_cmd_react(index));
}

static void meet_ui_tile_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    (void)meet_power_consume_wake();
    return;
  }
  if (code != LV_EVENT_VALUE_CHANGED || s_tiles == NULL) {
    return;
  }
  meet_power_notify_activity();
  lv_obj_t *active = lv_tileview_get_tile_active(s_tiles);
  if (active == s_cam_tile) {
    s_page = MEET_PAGE_CAMERA;
  } else if (active == s_react_tile) {
    s_page = MEET_PAGE_REACT;
  } else {
    s_page = MEET_PAGE_MUTE;
  }
  meet_ui_set_dots_locked(s_page);
}

static void meet_ui_build_mute(lv_obj_t *tile) {
  lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(tile, meet_ui_mute_event, LV_EVENT_ALL, NULL);

  lv_obj_t *safe = meet_ui_safe_column(tile);
  s_link = lv_label_create(safe);
  lv_obj_set_style_text_font(s_link, &lv_font_montserrat_16, LV_PART_MAIN);

  lv_obj_t *center = lv_obj_create(safe);
  lv_obj_remove_style_all(center);
  lv_obj_set_size(center, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(center, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(center, 6, LV_PART_MAIN);
  lv_obj_clear_flag(center, LV_OBJ_FLAG_CLICKABLE);

  s_state = lv_label_create(center);
  lv_obj_set_style_text_font(s_state, &lv_font_montserrat_48, LV_PART_MAIN);
  s_sub = lv_label_create(center);
  lv_obj_set_style_text_font(s_sub, &lv_font_montserrat_20, LV_PART_MAIN);

  s_actions = lv_obj_create(safe);
  lv_obj_remove_style_all(s_actions);
  lv_obj_set_size(s_actions, 300, 56);
  lv_obj_set_flex_flow(s_actions, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_actions, LV_FLEX_ALIGN_SPACE_BETWEEN,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_flag(s_actions, LV_OBJ_FLAG_GESTURE_BUBBLE);
  s_cam_chip_lbl =
      meet_ui_icon_chip(s_actions, &meet_icon_cam, "CAM", meet_ui_cam_event);
  (void)meet_ui_icon_chip(s_actions, &meet_icon_react, "REACT",
                          meet_ui_react_btn_event);

  s_hint = lv_label_create(safe);
  lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_16, LV_PART_MAIN);
}

static void meet_ui_build_camera(lv_obj_t *tile) {
  lv_obj_set_style_bg_color(tile, lv_color_hex(0x16324F), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(tile, meet_ui_cam_event, LV_EVENT_CLICKED, NULL);
  lv_obj_add_event_cb(tile, meet_ui_cam_event, LV_EVENT_PRESSED, NULL);

  lv_obj_t *safe = meet_ui_safe_column(tile);
  lv_obj_t *title_row = lv_obj_create(safe);
  lv_obj_remove_style_all(title_row);
  lv_obj_set_size(title_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(title_row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(title_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(title_row, 8, LV_PART_MAIN);
  lv_obj_clear_flag(title_row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t *cam_icon = lv_image_create(title_row);
  lv_image_set_src(cam_icon, &meet_icon_cam);
  lv_image_set_scale(cam_icon, 160);
  lv_obj_t *title = lv_label_create(title_row);
  lv_label_set_text(title, "CAMERA");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(title, lv_color_hex(0xF4F7FB), LV_PART_MAIN);

  lv_obj_t *center = lv_obj_create(safe);
  lv_obj_remove_style_all(center);
  lv_obj_set_size(center, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(center, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(center, 6, LV_PART_MAIN);
  lv_obj_clear_flag(center, LV_OBJ_FLAG_CLICKABLE);

  s_cam_state = lv_label_create(center);
  lv_obj_set_style_text_font(s_cam_state, &lv_font_montserrat_48, LV_PART_MAIN);
  s_cam_sub = lv_label_create(center);
  lv_obj_set_style_text_font(s_cam_sub, &lv_font_montserrat_20, LV_PART_MAIN);

  s_cam_hint = lv_label_create(safe);
  lv_obj_set_style_text_font(s_cam_hint, &lv_font_montserrat_16, LV_PART_MAIN);
}

static void meet_ui_build_reactions(lv_obj_t *tile) {
  lv_obj_set_style_bg_color(tile, lv_color_hex(0x0B0D10), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_PART_MAIN);

  lv_obj_t *safe = meet_ui_safe_column(tile);
  lv_obj_t *title = lv_label_create(safe);
  lv_label_set_text(title, "REACT");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(title, lv_color_hex(0xF4F7FB), LV_PART_MAIN);

  lv_obj_t *grid = lv_obj_create(safe);
  lv_obj_remove_style_all(grid);
  lv_obj_set_size(grid, 300, 220);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(grid, 10, LV_PART_MAIN);
  lv_obj_set_style_pad_column(grid, 10, LV_PART_MAIN);
  lv_obj_add_flag(grid, LV_OBJ_FLAG_GESTURE_BUBBLE);

  for (uint8_t i = 0; i < MEET_FOB_REACT_COUNT; i++) {
    lv_obj_t *btn = lv_button_create(grid);
    lv_obj_set_size(btn, 88, 60);
    lv_obj_set_style_radius(btn, 16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1D6FD1), LV_PART_MAIN);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(btn, meet_ui_react_pick_event, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)i);
    lv_obj_add_event_cb(btn, meet_ui_react_pick_event, LV_EVENT_PRESSED,
                        (void *)(uintptr_t)i);
    lv_obj_t *img = lv_image_create(btn);
    lv_image_set_src(img, meet_emoji_react(i));
    lv_obj_center(img);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
  }

  s_react_hint = lv_label_create(safe);
  lv_obj_set_style_text_font(s_react_hint, &lv_font_montserrat_14,
                             LV_PART_MAIN);
  lv_obj_set_style_text_color(s_react_hint, lv_color_hex(0x8B95A3),
                              LV_PART_MAIN);
}

static void meet_ui_face_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    s_long_fired = false;
    if (meet_power_consume_wake()) {
      s_long_fired = true;
    }
    return;
  }
  if (code == LV_EVENT_LONG_PRESSED) {
    if (s_long_fired || s_ota_active) {
      return;
    }
    s_long_fired = true;
    if (s_on_long != NULL) {
      s_on_long();
    }
    return;
  }
  if (code == LV_EVENT_GESTURE) {
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
      return;
    }
    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT && meet_ui_can_swipe_meet()) {
      s_swipe_open = true;
      meet_ui_apply_mode_locked();
    } else if (dir == LV_DIR_RIGHT && s_swipe_open) {
      s_swipe_open = false;
      meet_ui_apply_mode_locked();
    }
  }
}

static void meet_ui_prompt_event(lv_event_t *event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    (void)meet_power_consume_wake();
    return;
  }
  if (code != LV_EVENT_CLICKED) {
    return;
  }
  lv_event_stop_bubbling(event);
  if (meet_power_consume_wake()) {
    return;
  }
  const uint8_t cmd = (uint8_t)(uintptr_t)lv_event_get_user_data(event);
  meet_ui_emit(cmd);
}

static lv_obj_t *meet_ui_prompt_btn(lv_obj_t *parent, const char *text,
                                    uint32_t bg, uint8_t cmd) {
  lv_obj_t *btn = lv_button_create(parent);
  lv_obj_set_size(btn, 120, 52);
  lv_obj_set_style_radius(btn, 26, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, lv_color_hex(bg), LV_PART_MAIN);
  lv_obj_add_event_cb(btn, meet_ui_prompt_event, LV_EVENT_CLICKED,
                      (void *)(uintptr_t)cmd);
  lv_obj_add_event_cb(btn, meet_ui_prompt_event, LV_EVENT_PRESSED,
                      (void *)(uintptr_t)cmd);
  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0xF4F7FB), LV_PART_MAIN);
  lv_obj_center(lbl);
  return btn;
}

static void meet_ui_build_prompt(lv_obj_t *scr) {
  s_prompt = lv_obj_create(scr);
  lv_obj_remove_style_all(s_prompt);
  lv_obj_set_size(s_prompt, 466, 180);
  lv_obj_align(s_prompt, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_opa(s_prompt, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_clear_flag(s_prompt, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_prompt, LV_OBJ_FLAG_FLOATING);
  lv_obj_add_flag(s_prompt, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *ask = lv_label_create(s_prompt);
  lv_label_set_text(ask, "Meet controls?");
  lv_obj_set_style_text_font(ask, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(ask, lv_color_hex(0xF4F7FB), LV_PART_MAIN);
  lv_obj_align(ask, LV_ALIGN_TOP_MID, 0, 8);

  lv_obj_t *row = lv_obj_create(s_prompt);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, 280, 60);
  lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -78);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  (void)meet_ui_prompt_btn(row, "Yes", 0x0F9D58, MEET_FOB_CMD_MEET_YES);
  (void)meet_ui_prompt_btn(row, "No", 0x3A4350, MEET_FOB_CMD_MEET_NO);
}

static void meet_ui_build_swipe(lv_obj_t *scr) {
  s_swipe = lv_obj_create(scr);
  lv_obj_remove_style_all(s_swipe);
  lv_obj_set_size(s_swipe, 466, 466);
  lv_obj_set_style_bg_color(s_swipe, lv_color_hex(0x10151C), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_swipe, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_clear_flag(s_swipe, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_swipe, LV_OBJ_FLAG_FLOATING);
  lv_obj_add_flag(s_swipe, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_swipe, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_swipe, meet_ui_face_event, LV_EVENT_ALL, NULL);

  lv_obj_t *safe = meet_ui_safe_column(s_swipe);
  lv_obj_t *title = lv_label_create(safe);
  lv_label_set_text(title, "MEET");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(title, lv_color_hex(0xF4F7FB), LV_PART_MAIN);

  lv_obj_t *center = lv_obj_create(safe);
  lv_obj_remove_style_all(center);
  lv_obj_set_size(center, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(center, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(center, 12, LV_PART_MAIN);
  lv_obj_clear_flag(center, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t *state = lv_label_create(center);
  lv_label_set_text(state, "Call on");
  lv_obj_set_style_text_font(state, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(state, lv_color_hex(0xF4F7FB), LV_PART_MAIN);
  (void)meet_ui_prompt_btn(center, "Switch", 0x1D6FD1, MEET_FOB_CMD_MEET_YES);

  lv_obj_t *hint = lv_label_create(safe);
  lv_label_set_text(hint, "Swipe for faces");
  lv_obj_set_style_text_font(hint, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(hint, lv_color_hex(0xD7DEE8), LV_PART_MAIN);
}

static void meet_ui_build_links(lv_obj_t *scr) {
  lv_obj_t *row = lv_obj_create(scr);
  s_link_row = row;
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, 88, 24);
  lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 72);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(row, LV_OBJ_FLAG_FLOATING);

  s_usb_icon = lv_label_create(row);
  lv_label_set_text(s_usb_icon, LV_SYMBOL_USB);
  lv_obj_set_style_text_font(s_usb_icon, &lv_font_montserrat_16, LV_PART_MAIN);

  s_ble_icon = lv_label_create(row);
  lv_label_set_text(s_ble_icon, LV_SYMBOL_BLUETOOTH);
  lv_obj_set_style_text_font(s_ble_icon, &lv_font_montserrat_16, LV_PART_MAIN);
  meet_ui_apply_links_locked();
}

static void meet_ui_build_dots(lv_obj_t *scr) {
  lv_obj_t *row = lv_obj_create(scr);
  s_dot_row = row;
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, 72, 16);
  lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -78);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(row, LV_OBJ_FLAG_FLOATING);

  for (uint8_t i = 0; i < MEET_PAGE_COUNT; i++) {
    s_dots[i] = lv_obj_create(row);
    lv_obj_remove_style_all(s_dots[i]);
    lv_obj_set_size(s_dots[i], 10, 10);
    lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(0xD7DEE8), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_dots[i], i == 0 ? LV_OPA_COVER : LV_OPA_40,
                            LV_PART_MAIN);
    lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_CLICKABLE);
  }
}

static void meet_ui_apply_ota_locked(void) {
  if (s_ota_overlay == NULL) {
    return;
  }
  if (!s_ota_active) {
    lv_obj_add_flag(s_ota_overlay, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(s_ota_overlay, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(s_ota_state, "UPDATE");
  lv_label_set_text_fmt(s_ota_sub, "%u%%", (unsigned)s_ota_percent);
}

static void meet_ui_build_ota(lv_obj_t *scr) {
  s_ota_overlay = lv_obj_create(scr);
  lv_obj_remove_style_all(s_ota_overlay);
  lv_obj_set_size(s_ota_overlay, 466, 466);
  lv_obj_set_style_bg_color(s_ota_overlay, lv_color_hex(0x1D6FD1), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_ota_overlay, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_clear_flag(s_ota_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_ota_overlay, LV_OBJ_FLAG_FLOATING);
  lv_obj_add_flag(s_ota_overlay, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *safe = meet_ui_safe_column(s_ota_overlay);
  lv_obj_t *link = lv_label_create(safe);
  lv_label_set_text(link, "FIRMWARE");
  lv_obj_set_style_text_font(link, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(link, lv_color_hex(0xF3F8FF), LV_PART_MAIN);

  lv_obj_t *center = lv_obj_create(safe);
  lv_obj_remove_style_all(center);
  lv_obj_set_size(center, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(center, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(center, 6, LV_PART_MAIN);
  lv_obj_clear_flag(center, LV_OBJ_FLAG_CLICKABLE);

  s_ota_state = lv_label_create(center);
  lv_label_set_text(s_ota_state, "UPDATE");
  lv_obj_set_style_text_font(s_ota_state, &lv_font_montserrat_48, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_ota_state, lv_color_hex(0xF3F8FF), LV_PART_MAIN);
  s_ota_sub = lv_label_create(center);
  lv_label_set_text(s_ota_sub, "0%");
  lv_obj_set_style_text_font(s_ota_sub, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_ota_sub, lv_color_hex(0xF3F8FF), LV_PART_MAIN);

  lv_obj_t *hint = lv_label_create(safe);
  lv_label_set_text(hint, "Keep the helper open");
  lv_obj_set_style_text_font(hint, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(hint, lv_color_hex(0xF3F8FF), LV_PART_MAIN);
}

static void meet_ui_build(void) {
  lv_obj_t *scr = lv_screen_active();
  lv_obj_remove_style_all(scr);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);

  s_tiles = lv_tileview_create(scr);
  lv_obj_set_size(s_tiles, 466, 466);
  lv_obj_set_style_bg_opa(s_tiles, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_scrollbar_mode(s_tiles, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(s_tiles, meet_ui_tile_event, LV_EVENT_VALUE_CHANGED,
                      NULL);
  lv_obj_add_event_cb(s_tiles, meet_ui_tile_event, LV_EVENT_PRESSED, NULL);

  s_mute_tile = lv_tileview_add_tile(s_tiles, 0, 0, LV_DIR_HOR);
  s_cam_tile = lv_tileview_add_tile(s_tiles, 1, 0, LV_DIR_HOR);
  s_react_tile = lv_tileview_add_tile(s_tiles, 2, 0, LV_DIR_HOR);
  lv_obj_set_style_bg_opa(s_mute_tile, LV_OPA_TRANSP, LV_PART_MAIN);

  meet_ui_build_mute(s_mute_tile);
  meet_ui_build_camera(s_cam_tile);
  meet_ui_build_reactions(s_react_tile);
  meet_face_create(scr);
  if (meet_face_root() != NULL) {
    lv_obj_add_event_cb(meet_face_root(), meet_ui_face_event, LV_EVENT_ALL,
                        NULL);
  }
  meet_ui_build_prompt(scr);
  meet_ui_build_swipe(scr);
  meet_ui_build_links(scr);
  meet_ui_build_dots(scr);
  meet_ui_build_ota(scr);
  meet_ui_apply_locked(s_status);
  meet_ui_apply_mode_locked();
  meet_ui_apply_ota_locked();
}

static void meet_ui_task(void *param) {
  (void)param;
  vTaskDelay(pdMS_TO_TICKS(150));
  I2C_Init();
  LVGL_Init();
  if (disp == NULL) {
    ESP_LOGE(TAG, "LVGL init failed");
    vTaskDelete(NULL);
    return;
  }
  Set_Backlight(70);
  meet_face_init();
  if (bsp_display_lock(0)) {
    meet_ui_build();
    bsp_display_unlock();
  }
  i2c_bus_mark_ui_ready();
  ESP_LOGI(TAG, "round UI ready");
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void meet_ui_set_status(uint8_t status) {
  if (!meet_fob_status_valid(status)) {
    return;
  }
  s_status = status;
  if (s_state == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_locked(status);
    meet_ui_apply_mode_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_camera(uint8_t camera) {
  if (!meet_fob_camera_valid(camera)) {
    camera = MEET_FOB_CAM_UNKNOWN;
  }
  s_camera = camera;
  if (s_cam_state == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_camera_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_helper(bool connected) {
  s_helper = connected;
  if (s_cam_state == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_camera_locked();
    meet_ui_apply_mode_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_links(bool usb, bool ble) {
  s_usb_link = usb;
  s_ble_link = ble;
  if (s_usb_icon == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_links_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_ota(bool active, uint8_t percent) {
  s_ota_active = active;
  s_ota_percent = percent > 100 ? 100 : percent;
  if (s_ota_overlay == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_ota_locked();
    meet_ui_apply_mode_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_mode(uint8_t mode) {
  if (!meet_fob_mode_valid(mode)) {
    mode = MEET_FOB_MODE_FACE;
  }
  s_mode = mode;
  if (mode != MEET_FOB_MODE_FACE) {
    s_swipe_open = false;
  }
  if (s_tiles == NULL) {
    return;
  }
  if (bsp_display_lock(200)) {
    meet_ui_apply_mode_locked();
    bsp_display_unlock();
  }
}

void meet_ui_set_character(uint8_t character) {
  if (bsp_display_lock(200)) {
    meet_face_set_character(character);
    bsp_display_unlock();
  } else {
    meet_face_set_character(character);
  }
}

void meet_ui_start(meet_ui_cmd_cb_t on_cmd, meet_ui_long_cb_t on_long) {
  s_on_cmd = on_cmd;
  s_on_long = on_long;
  const BaseType_t ok = xTaskCreatePinnedToCore(meet_ui_task, "meet_ui", 24576,
                                                NULL, 5, NULL, MEET_UI_CORE);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "UI task create failed");
  }
}
