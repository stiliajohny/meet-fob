/**
 * @file meet_face.c
 * @brief LVGL sprites for Luma, Mochi, and Bit.
 */

#include "meet_face.h"

#include "meet_fob_protocol.h"

#include "esp_err.h"
#include "nvs.h"

#define MEET_FACE_NVS_NS "meet"
#define MEET_FACE_TICK_MS 50u
#define MEET_FACE_BLINK_MS 140u

static lv_obj_t *s_root;
static lv_obj_t *s_stage;
static lv_obj_t *s_body;
static lv_obj_t *s_plate;
static lv_obj_t *s_accent;
static lv_obj_t *s_led;
static lv_obj_t *s_left;
static lv_obj_t *s_right;
static lv_obj_t *s_pupil_l;
static lv_obj_t *s_pupil_r;
static lv_obj_t *s_shine_l;
static lv_obj_t *s_shine_r;
static lv_obj_t *s_cheek_l;
static lv_obj_t *s_cheek_r;
static lv_obj_t *s_mouth;
static lv_timer_t *s_timer;
static uint8_t s_character = MEET_FOB_CHAR_LUMA;
static bool s_alert;
static bool s_paused;
static bool s_visible = true;
static uint32_t s_elapsed_ms;
static int16_t s_look_x;
static int16_t s_look_y;
static int16_t s_bounce_y;
static bool s_blinking;

/** Load the persisted character id from NVS. */
static void meet_face_load(void) {
  nvs_handle_t nvs;
  uint8_t stored = MEET_FOB_CHAR_LUMA;
  if (nvs_open(MEET_FACE_NVS_NS, NVS_READONLY, &nvs) != ESP_OK) {
    s_character = MEET_FOB_CHAR_LUMA;
    return;
  }
  if (nvs_get_u8(nvs, "character", &stored) != ESP_OK ||
      !meet_fob_character_valid(stored)) {
    stored = MEET_FOB_CHAR_LUMA;
  }
  nvs_close(nvs);
  s_character = stored;
}

/** Persist the current character id. */
static void meet_face_save(void) {
  nvs_handle_t nvs;
  if (nvs_open(MEET_FACE_NVS_NS, NVS_READWRITE, &nvs) != ESP_OK) {
    return;
  }
  if (nvs_set_u8(nvs, "character", s_character) == ESP_OK) {
    (void)nvs_commit(nvs);
  }
  nvs_close(nvs);
}

static lv_obj_t *meet_face_shape(lv_obj_t *parent) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  return obj;
}

/** Show or hide a sprite part. */
static void meet_face_show(lv_obj_t *obj, bool on) {
  if (obj == NULL) {
    return;
  }
  if (on) {
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

static void meet_face_paint(lv_obj_t *obj, uint32_t color, int32_t w, int32_t h,
                            int32_t radius) {
  lv_obj_set_size(obj, w, h);
  lv_obj_set_style_radius(obj, radius, LV_PART_MAIN);
  lv_obj_set_style_bg_color(obj, lv_color_hex(color), LV_PART_MAIN);
}

/** Place pupils, shine, and lids for the current blink and look. */
static void meet_face_place_eyes(int32_t eye_w, int32_t eye_h, int32_t eye_y,
                                 int32_t gap, uint32_t eye_color,
                                 uint32_t pupil_color, int32_t pupil_w,
                                 int32_t pupil_h, bool shine) {
  const int32_t closed_h = s_character == MEET_FOB_CHAR_BIT ? 6 : 8;
  const int32_t h = s_blinking ? closed_h : eye_h;
  lv_obj_set_size(s_left, eye_w, h);
  lv_obj_set_size(s_right, eye_w, h);
  lv_obj_set_style_bg_color(s_left, lv_color_hex(eye_color), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_right, lv_color_hex(eye_color), LV_PART_MAIN);

  lv_obj_align(s_left, LV_ALIGN_CENTER, -(eye_w / 2 + gap / 2) + s_look_x,
               eye_y + s_look_y + s_bounce_y);
  lv_obj_align(s_right, LV_ALIGN_CENTER, (eye_w / 2 + gap / 2) + s_look_x,
               eye_y + s_look_y + s_bounce_y);

  meet_face_show(s_pupil_l, !s_blinking);
  meet_face_show(s_pupil_r, !s_blinking);
  meet_face_show(s_shine_l, shine && !s_blinking);
  meet_face_show(s_shine_r, shine && !s_blinking);
  if (s_blinking) {
    return;
  }

  const int32_t pupil_r = s_character == MEET_FOB_CHAR_BIT ? 2 : pupil_w;
  meet_face_paint(s_pupil_l, pupil_color, pupil_w, pupil_h, pupil_r);
  meet_face_paint(s_pupil_r, pupil_color, pupil_w, pupil_h, pupil_r);
  lv_obj_align(s_pupil_l, LV_ALIGN_CENTER, s_look_x / 3, s_look_y / 2);
  lv_obj_align(s_pupil_r, LV_ALIGN_CENTER, s_look_x / 3, s_look_y / 2);
  if (shine) {
    meet_face_paint(s_shine_l, 0xF4FBFF, 8, 8, 4);
    meet_face_paint(s_shine_r, 0xF4FBFF, 8, 8, 4);
    lv_obj_align(s_shine_l, LV_ALIGN_TOP_LEFT, 8, 6);
    lv_obj_align(s_shine_r, LV_ALIGN_TOP_LEFT, 8, 6);
  }
}

/** Draw Luma as a green cube companion with cyan capsule eyes. */
static void meet_face_layout_luma(void) {
  meet_face_show(s_plate, false);
  meet_face_show(s_accent, true);
  meet_face_show(s_led, false);
  meet_face_show(s_cheek_l, false);
  meet_face_show(s_cheek_r, false);
  meet_face_show(s_mouth, false);

  meet_face_paint(s_body, 0x187A48, 214, 196, 52);
  lv_obj_align(s_body, LV_ALIGN_CENTER, 0, 8 + s_bounce_y);
  meet_face_paint(s_accent, 0x2FBF6A, 46, 18, 10);
  lv_obj_align(s_accent, LV_ALIGN_CENTER, -52, -78 + s_bounce_y);

  int32_t eye_w = 74;
  int32_t eye_h = 50;
  if (s_alert) {
    eye_w += 8;
    eye_h += 12;
  }
  lv_obj_set_style_radius(s_left, 26, LV_PART_MAIN);
  lv_obj_set_style_radius(s_right, 26, LV_PART_MAIN);
  meet_face_place_eyes(eye_w, eye_h, s_alert ? 10 : 4, 34, 0x7EE7FF, 0x0B3A44,
                       24, 30, true);
}

/** Draw Mochi as a peach dumpling with blush and a pulsing smile. */
static void meet_face_layout_mochi(void) {
  meet_face_show(s_plate, false);
  meet_face_show(s_accent, false);
  meet_face_show(s_led, false);
  meet_face_show(s_cheek_l, !s_blinking);
  meet_face_show(s_cheek_r, !s_blinking);
  meet_face_show(s_mouth, true);

  const int32_t squash = (s_bounce_y < 0) ? 6 : 0;
  meet_face_paint(s_body, 0xF3C7A6, 228 - squash, 214 + squash, 120);
  lv_obj_align(s_body, LV_ALIGN_CENTER, 0, 10 + s_bounce_y);

  int32_t eye_w = 40;
  int32_t eye_h = 58;
  if (s_alert) {
    eye_w += 6;
    eye_h += 10;
  }
  lv_obj_set_style_radius(s_left, 20, LV_PART_MAIN);
  lv_obj_set_style_radius(s_right, 20, LV_PART_MAIN);
  meet_face_place_eyes(eye_w, eye_h, s_alert ? 2 : -6, 46, 0xFFF6EE, 0x2A211C,
                       16, 22, true);

  meet_face_paint(s_cheek_l, 0xE8898A, 26, 16, 12);
  meet_face_paint(s_cheek_r, 0xE8898A, 26, 16, 12);
  lv_obj_align(s_cheek_l, LV_ALIGN_CENTER, -78 + s_look_x, 36 + s_bounce_y);
  lv_obj_align(s_cheek_r, LV_ALIGN_CENTER, 78 + s_look_x, 36 + s_bounce_y);

  const uint32_t smile = (s_elapsed_ms / 280u) % 6u;
  int32_t mouth_w = 34 + (int32_t)smile * 2;
  int32_t mouth_h = s_alert ? 22 : 14;
  if (s_alert) {
    mouth_w = 28;
  }
  meet_face_paint(s_mouth, 0xC45B62, mouth_w, mouth_h, mouth_h);
  lv_obj_align(s_mouth, LV_ALIGN_CENTER, s_look_x, 58 + s_bounce_y);
}

/** Draw Bit as a pixel robot with an antenna LED and a scan mouth. */
static void meet_face_layout_bit(void) {
  meet_face_show(s_plate, true);
  meet_face_show(s_accent, true);
  meet_face_show(s_led, true);
  meet_face_show(s_cheek_l, false);
  meet_face_show(s_cheek_r, false);
  meet_face_show(s_mouth, true);

  meet_face_paint(s_body, 0x12351F, 196, 196, 10);
  lv_obj_align(s_body, LV_ALIGN_CENTER, 0, 16 + s_bounce_y);
  meet_face_paint(s_plate, 0x0B1C12, 164, 148, 6);
  lv_obj_align(s_plate, LV_ALIGN_CENTER, 0, 20 + s_bounce_y);
  meet_face_paint(s_accent, 0x9DFFB0, 8, 28, 2);
  lv_obj_align(s_accent, LV_ALIGN_CENTER, 0, -96 + s_bounce_y);

  const bool led_on = s_alert || ((s_elapsed_ms / 400u) % 2u) == 0u;
  meet_face_paint(s_led, led_on ? 0xF4FF9A : 0x3D6A48, 16, 16, 2);
  lv_obj_align(s_led, LV_ALIGN_CENTER, 0, -118 + s_bounce_y);

  int32_t eye = s_alert ? 44 : 36;
  lv_obj_set_style_radius(s_left, 4, LV_PART_MAIN);
  lv_obj_set_style_radius(s_right, 4, LV_PART_MAIN);
  meet_face_place_eyes(eye, eye, s_alert ? 8 : 4, 48, 0x9DFFB0, 0x0B1C12, 12, 12,
                       false);

  const uint32_t scan = (s_elapsed_ms / 180u) % 5u;
  int32_t mouth_w = s_alert ? 64 : (40 + (int32_t)scan * 6);
  meet_face_paint(s_mouth, 0x9DFFB0, mouth_w, 8, 1);
  lv_obj_align(s_mouth, LV_ALIGN_CENTER, s_look_x, 62 + s_bounce_y);
}

/** Size, color, and place the active character. */
static void meet_face_layout_locked(void) {
  if (s_left == NULL) {
    return;
  }
  if (s_stage != NULL) {
    lv_obj_align(s_stage, LV_ALIGN_CENTER, 0, s_alert ? -40 : 0);
  }
  if (s_character == MEET_FOB_CHAR_MOCHI) {
    meet_face_layout_mochi();
  } else if (s_character == MEET_FOB_CHAR_BIT) {
    meet_face_layout_bit();
  } else {
    meet_face_layout_luma();
  }
}

/** Update idle or Meet-alert motion for the active character. */
static void meet_face_tick(lv_timer_t *timer) {
  (void)timer;
  if (!s_visible || s_paused || s_root == NULL) {
    return;
  }

  s_elapsed_ms += MEET_FACE_TICK_MS;

  if (s_alert) {
    const uint32_t phase = (s_elapsed_ms / MEET_FACE_TICK_MS) % 24u;
    s_look_x = 0;
    s_look_y = 10;
    s_bounce_y = (phase < 12u) ? (int16_t)(-(int)(phase / 2u))
                               : (int16_t)(-((int)(24u - phase) / 2));
    s_blinking = false;
    meet_face_layout_locked();
    return;
  }

  s_look_y = 0;
  if (s_character == MEET_FOB_CHAR_MOCHI) {
    const uint32_t hop = (s_elapsed_ms / MEET_FACE_TICK_MS) % 28u;
    s_bounce_y = (hop < 8u) ? (int16_t)(-(int)hop) : 0;
  } else if (s_character == MEET_FOB_CHAR_BIT) {
    s_bounce_y = ((s_elapsed_ms / 700u) % 2u) == 0u ? 0 : 2;
  } else {
    const uint32_t bob = (s_elapsed_ms / MEET_FACE_TICK_MS) % 48u;
    s_bounce_y = (bob < 24u) ? (int16_t)(-(int)(bob / 8u))
                             : (int16_t)(-(int)((48u - bob) / 8u));
  }

  const uint32_t look_ms =
      s_character == MEET_FOB_CHAR_BIT
          ? 1200u
          : (s_character == MEET_FOB_CHAR_MOCHI ? 1800u : 2600u);
  const uint32_t look_phase = (s_elapsed_ms / look_ms) % 4u;
  if (s_character == MEET_FOB_CHAR_BIT) {
    s_look_x = (look_phase == 1u) ? 16 : (look_phase == 3u ? -16 : 0);
  } else if (look_phase == 1u) {
    s_look_x = 12;
  } else if (look_phase == 3u) {
    s_look_x = -10;
  } else {
    s_look_x = 0;
  }

  const uint32_t blink_every =
      s_character == MEET_FOB_CHAR_MOCHI ? 3200u : 4200u;
  const uint32_t blink_cycle = s_elapsed_ms % blink_every;
  s_blinking = blink_cycle >= (blink_every - 200u) &&
               blink_cycle < (blink_every - 200u + MEET_FACE_BLINK_MS);
  meet_face_layout_locked();
}

void meet_face_init(void) { meet_face_load(); }

lv_obj_t *meet_face_root(void) { return s_root; }

void meet_face_create(lv_obj_t *parent) {
  s_root = lv_obj_create(parent);
  lv_obj_remove_style_all(s_root);
  lv_obj_set_size(s_root, 466, 466);
  lv_obj_set_style_bg_color(s_root, lv_color_hex(0x05070A), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_GESTURE_BUBBLE);

  s_stage = lv_obj_create(s_root);
  lv_obj_remove_style_all(s_stage);
  lv_obj_set_size(s_stage, 340, 320);
  lv_obj_center(s_stage);
  lv_obj_clear_flag(s_stage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_stage, LV_OBJ_FLAG_SCROLLABLE);

  s_body = meet_face_shape(s_stage);
  s_plate = meet_face_shape(s_stage);
  s_accent = meet_face_shape(s_stage);
  s_led = meet_face_shape(s_stage);
  s_cheek_l = meet_face_shape(s_stage);
  s_cheek_r = meet_face_shape(s_stage);
  s_left = meet_face_shape(s_stage);
  s_right = meet_face_shape(s_stage);
  s_pupil_l = meet_face_shape(s_left);
  s_pupil_r = meet_face_shape(s_right);
  s_shine_l = meet_face_shape(s_left);
  s_shine_r = meet_face_shape(s_right);
  s_mouth = meet_face_shape(s_stage);
  meet_face_layout_locked();

  if (s_timer == NULL) {
    s_timer = lv_timer_create(meet_face_tick, MEET_FACE_TICK_MS, NULL);
  }
}

void meet_face_set_visible(bool visible) {
  s_visible = visible;
  if (s_root == NULL) {
    return;
  }
  if (visible) {
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
  }
}

void meet_face_set_character(uint8_t character) {
  if (!meet_fob_character_valid(character)) {
    character = MEET_FOB_CHAR_LUMA;
  }
  if (character == s_character && s_root != NULL) {
    meet_face_layout_locked();
    return;
  }
  s_character = character;
  s_elapsed_ms = 0;
  meet_face_save();
  meet_face_layout_locked();
}

uint8_t meet_face_character(void) { return s_character; }

void meet_face_set_alert(bool alert) {
  s_alert = alert;
  s_elapsed_ms = 0;
  s_bounce_y = 0;
  s_look_y = 0;
  s_blinking = false;
  meet_face_layout_locked();
}

void meet_face_set_paused(bool paused) { s_paused = paused; }
