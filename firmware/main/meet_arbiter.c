/**
 * @file meet_arbiter.c
 * @brief USB-over-BLE transport choice and round-UI state.
 */

#include "meet_arbiter.h"

#include <stddef.h>

void meet_arbiter_reset(meet_arbiter_t *arb) {
  if (arb == NULL) {
    return;
  }
  arb->usb_offhook = false;
  arb->usb_muted = false;
  arb->ble_connected = false;
  arb->ble_status = MEET_FOB_STATUS_WAIT;
  arb->ble_camera = MEET_FOB_CAM_UNKNOWN;
  arb->ble_mode = MEET_FOB_MODE_FACE;
  arb->ble_character = MEET_FOB_CHAR_LUMA;
  arb->pairing = false;
}

static bool meet_arbiter_meet_mode(const meet_arbiter_t *arb) {
  return arb != NULL && arb->ble_mode == MEET_FOB_MODE_MEET;
}

meet_link_t meet_arbiter_link(const meet_arbiter_t *arb) {
  if (arb == NULL || !meet_arbiter_meet_mode(arb)) {
    return MEET_LINK_NONE;
  }
  if (arb->usb_offhook) {
    return MEET_LINK_USB;
  }
  if (arb->ble_connected && arb->ble_status != MEET_FOB_STATUS_WAIT &&
      arb->ble_status != MEET_FOB_STATUS_PAIRING) {
    return MEET_LINK_BLE;
  }
  return MEET_LINK_NONE;
}

uint8_t meet_arbiter_ui_status(const meet_arbiter_t *arb) {
  if (arb == NULL) {
    return MEET_FOB_STATUS_WAIT;
  }
  if (arb->pairing) {
    return MEET_FOB_STATUS_PAIRING;
  }
  if (meet_arbiter_meet_mode(arb) && arb->usb_offhook) {
    return arb->usb_muted ? MEET_FOB_STATUS_MUTED : MEET_FOB_STATUS_LIVE;
  }
  if (arb->ble_connected && meet_fob_status_valid(arb->ble_status) &&
      arb->ble_status != MEET_FOB_STATUS_PAIRING) {
    return arb->ble_status;
  }
  return MEET_FOB_STATUS_WAIT;
}

uint8_t meet_arbiter_ui_mode(const meet_arbiter_t *arb) {
  if (arb == NULL) {
    return MEET_FOB_MODE_FACE;
  }
  if (arb->pairing) {
    return MEET_FOB_MODE_MEET;
  }
  if (arb->ble_connected && meet_fob_mode_valid(arb->ble_mode)) {
    return arb->ble_mode;
  }
  return MEET_FOB_MODE_FACE;
}

bool meet_arbiter_tap_usb(const meet_arbiter_t *arb) {
  return meet_arbiter_link(arb) == MEET_LINK_USB;
}

bool meet_arbiter_tap_ble(const meet_arbiter_t *arb) {
  return meet_arbiter_link(arb) == MEET_LINK_BLE;
}

bool meet_arbiter_helper_ready(const meet_arbiter_t *arb) {
  if (arb == NULL || !arb->ble_connected || !meet_arbiter_meet_mode(arb)) {
    return false;
  }
  if (arb->usb_offhook) {
    return true;
  }
  return arb->ble_status != MEET_FOB_STATUS_WAIT &&
         arb->ble_status != MEET_FOB_STATUS_PAIRING;
}

uint8_t meet_arbiter_camera(const meet_arbiter_t *arb) {
  if (arb == NULL || !arb->ble_connected ||
      !meet_fob_camera_valid(arb->ble_camera)) {
    return MEET_FOB_CAM_UNKNOWN;
  }
  return arb->ble_camera;
}
