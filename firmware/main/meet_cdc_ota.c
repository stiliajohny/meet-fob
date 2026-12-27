/**
 * @file meet_cdc_ota.c
 * @brief USB CDC framing for the shared OTA writer.
 */

#include "meet_cdc_ota.h"

#include "meet_ota.h"
#include "meet_usb.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tusb_cdc_acm.h"

static const char *TAG = "meet_cdc_ota";

static uint8_t s_rx[MEET_FOB_CDC_HDR_LEN + MEET_FOB_OTA_DATA_HDR +
                    MEET_FOB_OTA_DATA_MAX + MEET_FOB_CDC_CRC_LEN];
static uint16_t s_rx_len;
static bool s_session;

static void meet_cdc_ota_send(uint8_t type, const uint8_t *payload,
                              uint16_t len) {
  uint8_t frame[MEET_FOB_CDC_HDR_LEN + MEET_FOB_OTA_STATUS_LEN +
                MEET_FOB_CDC_CRC_LEN];
  if (len > MEET_FOB_OTA_STATUS_LEN || !meet_usb_ready()) {
    return;
  }
  frame[0] = MEET_FOB_CDC_MAGIC0;
  frame[1] = MEET_FOB_CDC_MAGIC1;
  frame[2] = type;
  frame[3] = (uint8_t)(len & 0xffu);
  frame[4] = (uint8_t)((len >> 8) & 0xffu);
  if (len > 0 && payload != NULL) {
    memcpy(frame + MEET_FOB_CDC_HDR_LEN, payload, len);
  }
  const uint16_t crc =
      meet_fob_crc16(frame, (uint16_t)(MEET_FOB_CDC_HDR_LEN + len));
  frame[MEET_FOB_CDC_HDR_LEN + len] = (uint8_t)(crc & 0xffu);
  frame[MEET_FOB_CDC_HDR_LEN + len + 1] = (uint8_t)((crc >> 8) & 0xffu);
  (void)tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, frame,
                                   MEET_FOB_CDC_HDR_LEN + len +
                                       MEET_FOB_CDC_CRC_LEN);
  (void)tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, pdMS_TO_TICKS(50));
}

void meet_cdc_ota_publish(const meet_fob_ota_status_t *status) {
  uint8_t payload[MEET_FOB_OTA_STATUS_LEN];
  if (!s_session || status == NULL) {
    return;
  }
  meet_fob_ota_status_pack(status, payload);
  meet_cdc_ota_send(MEET_FOB_OTA_OP_STATUS, payload, MEET_FOB_OTA_STATUS_LEN);
}

static void meet_cdc_ota_reply_status(void) {
  meet_fob_ota_status_t st;
  meet_ota_get_status(&st);
  meet_cdc_ota_publish(&st);
}

static void meet_cdc_ota_handle(uint8_t type, const uint8_t *payload,
                                uint16_t len) {
  if (type == MEET_FOB_OTA_OP_HELLO) {
    s_session = true;
    meet_cdc_ota_reply_status();
    return;
  }
  if (!s_session) {
    return;
  }
  if (type == MEET_FOB_OTA_OP_START) {
    if (len < 4u + MEET_FOB_OTA_SHA_LEN) {
      return;
    }
    const uint32_t size = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                          ((uint32_t)payload[2] << 16) |
                          ((uint32_t)payload[3] << 24);
    if (!meet_ota_start(size, payload + 4)) {
      meet_cdc_ota_reply_status();
    }
    return;
  }
  if (type == MEET_FOB_OTA_OP_DATA) {
    if (len <= MEET_FOB_OTA_DATA_HDR) {
      return;
    }
    const uint32_t offset = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                            ((uint32_t)payload[2] << 16) |
                            ((uint32_t)payload[3] << 24);
    (void)meet_ota_write(offset, payload + MEET_FOB_OTA_DATA_HDR,
                         (uint16_t)(len - MEET_FOB_OTA_DATA_HDR));
    return;
  }
  if (type == MEET_FOB_OTA_OP_COMMIT) {
    (void)meet_ota_commit();
    return;
  }
  if (type == MEET_FOB_OTA_OP_ABORT) {
    meet_ota_abort();
    s_session = false;
  }
}

static void meet_cdc_ota_consume(void) {
  while (s_rx_len >= MEET_FOB_CDC_HDR_LEN + MEET_FOB_CDC_CRC_LEN) {
    if (s_rx[0] != MEET_FOB_CDC_MAGIC0 || s_rx[1] != MEET_FOB_CDC_MAGIC1) {
      memmove(s_rx, s_rx + 1, s_rx_len - 1);
      s_rx_len--;
      continue;
    }
    const uint16_t plen = (uint16_t)s_rx[3] | ((uint16_t)s_rx[4] << 8);
    const uint16_t need =
        (uint16_t)(MEET_FOB_CDC_HDR_LEN + plen + MEET_FOB_CDC_CRC_LEN);
    if (plen > MEET_FOB_OTA_DATA_HDR + MEET_FOB_OTA_DATA_MAX) {
      memmove(s_rx, s_rx + 1, s_rx_len - 1);
      s_rx_len--;
      continue;
    }
    if (s_rx_len < need) {
      return;
    }
    const uint16_t got = (uint16_t)s_rx[need - 2] | ((uint16_t)s_rx[need - 1] << 8);
    const uint16_t expect =
        meet_fob_crc16(s_rx, (uint16_t)(MEET_FOB_CDC_HDR_LEN + plen));
    if (got == expect) {
      meet_cdc_ota_handle(s_rx[2], s_rx + MEET_FOB_CDC_HDR_LEN, plen);
    }
    memmove(s_rx, s_rx + need, s_rx_len - need);
    s_rx_len = (uint16_t)(s_rx_len - need);
  }
}

static void meet_cdc_ota_task(void *arg) {
  (void)arg;
  uint8_t buf[256];
  bool mounted = false;
  for (;;) {
    const bool now = meet_usb_ready();
    if (mounted && !now && s_session) {
      if (meet_ota_active()) {
        meet_ota_abort();
      }
      s_session = false;
      s_rx_len = 0;
    }
    mounted = now;
    size_t n = 0;
    if (tinyusb_cdcacm_read(TINYUSB_CDC_ACM_0, buf, sizeof(buf), &n) == ESP_OK &&
        n > 0) {
      if (s_rx_len + n > sizeof(s_rx)) {
        s_rx_len = 0;
      }
      memcpy(s_rx + s_rx_len, buf, n);
      s_rx_len = (uint16_t)(s_rx_len + n);
      meet_cdc_ota_consume();
    } else {
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void meet_cdc_ota_start(void) {
  const BaseType_t ok = xTaskCreatePinnedToCore(meet_cdc_ota_task, "meet_cdc_ota",
                                                6144, NULL, 5, NULL, 0);
  if (ok != pdPASS) {
    ESP_LOGE(TAG, "CDC OTA task create failed");
  }
}
