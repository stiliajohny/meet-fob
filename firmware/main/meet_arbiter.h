/**
 * @file meet_arbiter.h
 * @brief USB-over-BLE transport choice and round-UI state.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "meet_fob_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  MEET_LINK_NONE = 0,
  MEET_LINK_USB,
  MEET_LINK_BLE,
} meet_link_t;

typedef struct {
  bool usb_offhook;
  bool usb_muted;
  bool ble_connected;
  uint8_t ble_status;
  uint8_t ble_camera;
  uint8_t ble_mode;
  uint8_t ble_character;
  bool pairing;
} meet_arbiter_t;

/** Reset arbiter fields to WAIT. */
void meet_arbiter_reset(meet_arbiter_t *arb);

/** USB Meet Call control wins after Meet mode is confirmed. */
meet_link_t meet_arbiter_link(const meet_arbiter_t *arb);

/** Round-screen state from USB, BLE, or pairing. */
uint8_t meet_arbiter_ui_status(const meet_arbiter_t *arb);

/** Face / Prompt / Meet from the helper. Pairing stays on Meet chrome. */
uint8_t meet_arbiter_ui_mode(const meet_arbiter_t *arb);

/** True when a tap should emit a USB telephony mute pulse. */
bool meet_arbiter_tap_usb(const meet_arbiter_t *arb);

/** True when a tap should notify the Chrome helper over BLE. */
bool meet_arbiter_tap_ble(const meet_arbiter_t *arb);

/** True when camera/reactions can go to the Chrome helper. */
bool meet_arbiter_helper_ready(const meet_arbiter_t *arb);

/** Camera byte from the helper, or unknown. */
uint8_t meet_arbiter_camera(const meet_arbiter_t *arb);

#ifdef __cplusplus
}
#endif
