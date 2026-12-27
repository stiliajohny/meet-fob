/**
 * @file test_meet_fob.c
 * @brief Host tests for protocol helpers and USB-vs-BLE arbiter.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "meet_arbiter.h"
#include "meet_fob_protocol.h"

static int g_fails;

static void expect(int cond, const char *msg) {
  if (!cond) {
    fprintf(stderr, "FAIL: %s\n", msg);
    g_fails++;
  }
}

int main(void) {
  expect(meet_fob_status_valid(MEET_FOB_STATUS_WAIT), "wait valid");
  expect(meet_fob_status_valid(MEET_FOB_STATUS_PAIRING), "pairing valid");
  expect(!meet_fob_status_valid(0x04), "unknown status rejected");
  expect(meet_fob_cmd_mute_tap() == MEET_FOB_CMD_MUTE_TAP, "mute tap byte");
  expect(meet_fob_cmd_valid(MEET_FOB_CMD_CAMERA_TAP), "camera cmd");
  expect(meet_fob_cmd_valid(MEET_FOB_CMD_MEET_YES), "meet yes cmd");
  expect(meet_fob_cmd_valid(MEET_FOB_CMD_MEET_NO), "meet no cmd");
  expect(meet_fob_cmd_react(0) == MEET_FOB_CMD_REACT_BASE, "react base");
  expect(meet_fob_cmd_valid(meet_fob_cmd_react(8)), "last react");
  expect(!meet_fob_cmd_valid(0x19), "unknown cmd rejected");
  expect(meet_fob_camera_valid(MEET_FOB_CAM_OFF), "camera off valid");
  expect(meet_fob_mode_valid(MEET_FOB_MODE_PROMPT), "prompt mode valid");
  expect(!meet_fob_mode_valid(0x03), "unknown mode rejected");
  expect(meet_fob_character_valid(MEET_FOB_CHAR_BIT), "bit valid");
  expect(!meet_fob_character_valid(0x03), "unknown character rejected");

  meet_fob_status_pkt_t pkt;
  const uint8_t legacy[] = {MEET_FOB_STATUS_LIVE, MEET_FOB_CAM_ON};
  expect(meet_fob_status_unpack(legacy, 2, &pkt), "legacy status unpack");
  expect(pkt.status == MEET_FOB_STATUS_LIVE && pkt.mode == MEET_FOB_MODE_FACE &&
             pkt.character == MEET_FOB_CHAR_LUMA,
         "legacy maps to face");
  const uint8_t full[] = {MEET_FOB_STATUS_MUTED, MEET_FOB_CAM_OFF,
                          MEET_FOB_MODE_PROMPT, MEET_FOB_CHAR_MOCHI};
  expect(meet_fob_status_unpack(full, 4, &pkt), "full status unpack");
  expect(pkt.mode == MEET_FOB_MODE_PROMPT &&
             pkt.character == MEET_FOB_CHAR_MOCHI,
         "full status fields");
  uint8_t packed_status[MEET_FOB_STATUS_LEN];
  meet_fob_status_pack(&pkt, packed_status);
  expect(packed_status[2] == MEET_FOB_MODE_PROMPT, "status pack mode");
  const uint8_t bad_mode[] = {MEET_FOB_STATUS_WAIT, MEET_FOB_CAM_UNKNOWN, 0x09,
                              MEET_FOB_CHAR_LUMA};
  expect(!meet_fob_status_unpack(bad_mode, 4, &pkt), "bad mode rejected");

  meet_fob_sleep_config_t cfg;
  meet_fob_sleep_config_default(&cfg);
  expect(meet_fob_sleep_config_valid(&cfg), "default sleep config");
  uint8_t packed_cfg[MEET_FOB_CONFIG_LEN];
  meet_fob_config_pack(&cfg, packed_cfg);
  meet_fob_sleep_config_t unpacked_cfg;
  expect(meet_fob_config_unpack(packed_cfg, MEET_FOB_CONFIG_LEN, &unpacked_cfg),
         "config unpack");
  expect(unpacked_cfg.dim_s == 15 && unpacked_cfg.off_s == 30 &&
             unpacked_cfg.deep_s == 120,
         "default timeouts");
  unpacked_cfg.off_s = 10;
  expect(!meet_fob_sleep_config_valid(&unpacked_cfg), "timeout order rejected");
  expect(!meet_fob_config_unpack(packed_cfg, 4, &unpacked_cfg),
         "short config rejected");

  meet_fob_info_t info = {
      .battery = 87,
      .flags = MEET_FOB_INFO_FLAG_USB | MEET_FOB_INFO_FLAG_SLEEP_EN,
      .stage = MEET_FOB_SLEEP_DIM,
      .fw_major = 1,
      .fw_minor = 1,
      .fw_patch = 0,
  };
  uint8_t packed_info[MEET_FOB_INFO_LEN];
  meet_fob_info_pack(&info, packed_info);
  meet_fob_info_t unpacked_info;
  expect(meet_fob_info_unpack(packed_info, MEET_FOB_INFO_LEN, &unpacked_info),
         "info unpack");
  expect(unpacked_info.battery == 87 &&
             unpacked_info.stage == MEET_FOB_SLEEP_DIM,
         "info fields");
  packed_info[3] = 9;
  expect(!meet_fob_info_unpack(packed_info, MEET_FOB_INFO_LEN, &unpacked_info),
         "bad stage rejected");

  expect(meet_fob_ota_size_valid(1219120), "app size valid");
  expect(!meet_fob_ota_size_valid(100), "tiny image rejected");
  uint8_t start[MEET_FOB_OTA_START_LEN];
  memset(start, 0, sizeof(start));
  start[0] = MEET_FOB_OTA_OP_START;
  start[1] = 0x70;
  start[2] = 0x9a;
  start[3] = 0x12;
  uint32_t ota_size = 0;
  uint8_t sha[MEET_FOB_OTA_SHA_LEN];
  expect(
      meet_fob_ota_start_unpack(start, MEET_FOB_OTA_START_LEN, &ota_size, sha),
      "ota start unpack");
  expect(ota_size == 0x00129a70u, "ota start size");
  meet_fob_ota_status_t st = {
      .state = MEET_FOB_OTA_STATE_WRITING,
      .err = MEET_FOB_OTA_ERR_NONE,
      .percent = 42,
      .received = 1000,
      .size = 2000,
  };
  uint8_t packed_st[MEET_FOB_OTA_STATUS_LEN];
  meet_fob_ota_status_pack(&st, packed_st);
  meet_fob_ota_status_t unpacked_st;
  expect(meet_fob_ota_status_unpack(packed_st, MEET_FOB_OTA_STATUS_LEN,
                                    &unpacked_st),
         "ota status unpack");
  expect(unpacked_st.percent == 42 && unpacked_st.received == 1000 &&
             unpacked_st.size == 2000,
         "ota status fields");
  const uint8_t crc_src[] = {0xA5, 0x5A, 0x00, 0x00, 0x00};
  expect(meet_fob_crc16(crc_src, 5) != 0, "cdc crc nonzero");

  meet_arbiter_t arb;
  meet_arbiter_reset(&arb);
  expect(meet_arbiter_ui_status(&arb) == MEET_FOB_STATUS_WAIT, "boot WAIT");
  expect(!meet_arbiter_tap_usb(&arb) && !meet_arbiter_tap_ble(&arb),
         "WAIT ignores tap");

  arb.pairing = true;
  expect(meet_arbiter_ui_status(&arb) == MEET_FOB_STATUS_PAIRING, "pairing UI");

  arb.ble_connected = true;
  arb.ble_status = MEET_FOB_STATUS_LIVE;
  arb.pairing = false;
  expect(meet_arbiter_ui_mode(&arb) == MEET_FOB_MODE_FACE, "face until confirm");
  expect(meet_arbiter_link(&arb) == MEET_LINK_NONE, "face ignores BLE call");
  expect(!meet_arbiter_tap_ble(&arb), "face ignores tap");
  expect(meet_arbiter_ui_status(&arb) == MEET_FOB_STATUS_LIVE,
         "face still reports LIVE for swipe");

  arb.ble_mode = MEET_FOB_MODE_MEET;
  expect(meet_arbiter_link(&arb) == MEET_LINK_BLE, "BLE link");
  expect(meet_arbiter_tap_ble(&arb), "BLE tap");
  expect(meet_arbiter_ui_status(&arb) == MEET_FOB_STATUS_LIVE, "BLE LIVE");
  expect(meet_arbiter_ui_mode(&arb) == MEET_FOB_MODE_MEET, "meet mode");

  arb.usb_offhook = true;
  arb.usb_muted = true;
  arb.ble_mode = MEET_FOB_MODE_FACE;
  expect(meet_arbiter_link(&arb) == MEET_LINK_NONE, "USB gated until confirm");
  expect(!meet_arbiter_tap_usb(&arb), "USB tap gated");
  arb.ble_mode = MEET_FOB_MODE_MEET;
  expect(meet_arbiter_link(&arb) == MEET_LINK_USB, "USB wins over BLE");
  expect(meet_arbiter_tap_usb(&arb) && !meet_arbiter_tap_ble(&arb),
         "USB tap only");
  expect(meet_arbiter_ui_status(&arb) == MEET_FOB_STATUS_MUTED, "USB MUTED");
  expect(meet_arbiter_helper_ready(&arb), "USB call still allows helper cam");
  arb.ble_camera = MEET_FOB_CAM_OFF;
  expect(meet_arbiter_camera(&arb) == MEET_FOB_CAM_OFF, "helper camera off");

  if (g_fails != 0) {
    fprintf(stderr, "%d checks failed\n", g_fails);
    return 1;
  }
  puts("meet fob host tests passed");
  return 0;
}
