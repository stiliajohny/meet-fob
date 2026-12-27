/**
 * @file meet_usb.h
 * @brief TinyUSB CDC + telephony HID for Meet Call control.
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*meet_usb_host_cb_t)(bool offhook, bool muted);

/** Install TinyUSB composite CDC/HID and start the host-report callback. */
void meet_usb_init(meet_usb_host_cb_t on_host);

/** Send a Phone Mute press-then-release pulse. */
void meet_usb_send_mute_pulse(void);

/** True after the USB host has configured the device. */
bool meet_usb_ready(void);

/** Notify when USB mounts or unmounts. */
void meet_usb_set_mount_cb(void (*on_mount)(void));

#ifdef __cplusplus
}
#endif
