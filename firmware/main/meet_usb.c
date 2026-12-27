/**
 * @file meet_usb.c
 * @brief TinyUSB CDC + telephony HID for Meet Call control.
 */

#include "meet_usb.h"

#include "meet_cdc_ota.h"
#include "meet_fob_protocol.h"

#include "class/hid/hid_device.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tinyusb.h"
#include "tusb_cdc_acm.h"

static const char *TAG = "meet_usb";
static meet_usb_host_cb_t s_host_cb;
static void (*s_mount_cb)(void);
static bool s_ready;
static esp_timer_handle_t s_mute_release;

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_HID, ITF_NUM_TOTAL };

enum {
  STRID_LANG = 0,
  STRID_MANUFACTURER,
  STRID_PRODUCT,
  STRID_SERIAL,
  STRID_CDC,
  STRID_HID
};

#define EPNUM_CDC_NOTIF 0x81
#define EPNUM_CDC_OUT 0x02
#define EPNUM_CDC_IN 0x82
#define EPNUM_HID 0x83

#define CONFIG_TOTAL_LEN                                                       \
  (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_DESC_LEN)

/* Telephony headset: Phone Mute + Phone Drop in, Mute/Off-Hook LEDs out. */
static const uint8_t s_hid_report_desc[] = {
    0x05,
    0x0B,
    0x09,
    0x05,
    0xA1,
    0x01,
    0x85,
    MEET_FOB_HID_REPORT_MUTE,
    0x15,
    0x00,
    0x25,
    0x01,
    0x09,
    0x2F,
    0x09,
    0x26,
    0x75,
    0x01,
    0x95,
    0x02,
    0x81,
    0x02,
    0x95,
    0x06,
    0x81,
    0x03,
    0xC0,
    0x05,
    0x08,
    0x09,
    0x01,
    0xA1,
    0x01,
    0x85,
    MEET_FOB_HID_REPORT_LED,
    0x15,
    0x00,
    0x25,
    0x01,
    0x09,
    0x09,
    0x09,
    0x17,
    0x75,
    0x01,
    0x95,
    0x02,
    0x91,
    0x02,
    0x95,
    0x06,
    0x91,
    0x03,
    0xC0,
};

static const tusb_desc_device_t s_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = MEET_FOB_USB_VID,
    .idProduct = MEET_FOB_USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = STRID_SERIAL,
    .bNumConfigurations = 0x01,
};

static const uint8_t s_fs_config_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, STRID_CDC, EPNUM_CDC_NOTIF, 8,
                       EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, STRID_HID, false, sizeof(s_hid_report_desc),
                       EPNUM_HID, 16, 10),
};

static const char *s_string_desc[] = {
    (char[]){0x09, 0x04}, "Meet Fob",
    MEET_FOB_DEVICE_NAME, "175C",
    "Meet Fob CDC",       "Meet Fob Call Control",
};

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance) {
  (void)instance;
  return s_hid_report_desc;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen) {
  (void)instance;
  (void)report_id;
  (void)report_type;
  (void)buffer;
  (void)reqlen;
  return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize) {
  (void)instance;
  if (buffer == NULL || bufsize < 1) {
    return;
  }

  const uint8_t *payload = buffer;
  uint16_t len = bufsize;
  if (report_id == 0 && buffer[0] == MEET_FOB_HID_REPORT_LED && bufsize >= 2) {
    payload = buffer + 1;
    len = (uint16_t)(bufsize - 1);
  } else if (report_id != 0 && report_id != MEET_FOB_HID_REPORT_LED) {
    return;
  }
  if (report_type != HID_REPORT_TYPE_OUTPUT &&
      report_type != HID_REPORT_TYPE_INVALID) {
    return;
  }
  if (len < 1 || s_host_cb == NULL) {
    return;
  }

  const bool muted = (payload[0] & 0x01u) != 0;
  const bool offhook = (payload[0] & 0x02u) != 0;
  ESP_LOGI(TAG, "host LED mute=%d offhook=%d", (int)muted, (int)offhook);
  s_host_cb(offhook, muted);
}

void tud_mount_cb(void) {
  s_ready = true;
  ESP_LOGI(TAG, "USB mounted");
  if (s_mount_cb != NULL) {
    s_mount_cb();
  }
}

void tud_umount_cb(void) {
  s_ready = false;
  if (s_host_cb != NULL) {
    s_host_cb(false, false);
  }
  if (s_mount_cb != NULL) {
    s_mount_cb();
  }
  ESP_LOGI(TAG, "USB unmounted");
}

static void meet_usb_send_mute_bits(bool mute) {
  if (!tud_hid_ready()) {
    return;
  }
  uint8_t report = mute ? 0x01u : 0x00u;
  (void)tud_hid_report(MEET_FOB_HID_REPORT_MUTE, &report, 1);
}

static void meet_usb_release_mute(void *arg) {
  (void)arg;
  meet_usb_send_mute_bits(false);
}

void meet_usb_send_mute_pulse(void) {
  meet_usb_send_mute_bits(true);
  if (s_mute_release != NULL) {
    (void)esp_timer_stop(s_mute_release);
    (void)esp_timer_start_once(s_mute_release, 30000);
  }
}

bool meet_usb_ready(void) { return s_ready && tud_mounted(); }

void meet_usb_set_mount_cb(void (*on_mount)(void)) { s_mount_cb = on_mount; }

void meet_usb_init(meet_usb_host_cb_t on_host) {
  s_host_cb = on_host;

  const tinyusb_config_t tusb_cfg = {
      .device_descriptor = &s_device_desc,
      .string_descriptor = s_string_desc,
      .string_descriptor_count =
          sizeof(s_string_desc) / sizeof(s_string_desc[0]),
      .external_phy = false,
#if (TUD_OPT_HIGH_SPEED)
      .fs_configuration_descriptor = s_fs_config_desc,
      .hs_configuration_descriptor = s_fs_config_desc,
      .qualifier_descriptor = NULL,
#else
      .configuration_descriptor = s_fs_config_desc,
#endif
  };
  ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

  const tinyusb_config_cdcacm_t acm_cfg = {
      .usb_dev = TINYUSB_USBDEV_0,
      .cdc_port = TINYUSB_CDC_ACM_0,
      .rx_unread_buf_sz = 64,
      .callback_rx = NULL,
      .callback_rx_wanted_char = NULL,
      .callback_line_state_changed = NULL,
      .callback_line_coding_changed = NULL,
  };
  ESP_ERROR_CHECK(tusb_cdc_acm_init(&acm_cfg));

  const esp_timer_create_args_t rel = {
      .callback = meet_usb_release_mute,
      .name = "mute_rel",
  };
  ESP_ERROR_CHECK(esp_timer_create(&rel, &s_mute_release));
  meet_cdc_ota_start();
  ESP_LOGI(TAG, "TinyUSB CDC+HID ready");
}
