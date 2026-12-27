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
  arb->pairing = false;
}

meet_link_t meet_arbiter_link(const meet_arbiter_t *arb) {
  if (arb == NULL) {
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
  if (arb->usb_offhook) {
    return arb->usb_muted ? MEET_FOB_STATUS_MUTED : MEET_FOB_STATUS_LIVE;
  }
  if (arb->pairing) {
    return MEET_FOB_STATUS_PAIRING;
  }
  if (arb->ble_connected && meet_fob_status_valid(arb->ble_status) &&
      arb->ble_status != MEET_FOB_STATUS_PAIRING) {
    return arb->ble_status;
  }
  return MEET_FOB_STATUS_WAIT;
}

bool meet_arbiter_tap_usb(const meet_arbiter_t *arb) {
  return meet_arbiter_link(arb) == MEET_LINK_USB;
}

bool meet_arbiter_tap_ble(const meet_arbiter_t *arb) {
  return meet_arbiter_link(arb) == MEET_LINK_BLE;
}

bool meet_arbiter_helper_ready(const meet_arbiter_t *arb) {
  if (arb == NULL || !arb->ble_connected) {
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
