/**
 * @file main.c
 * @brief Meet fob: round UI, USB Call control, BLE helper GATT.
 */

#include "meet_arbiter.h"
#include "meet_ble.h"
#include "meet_cdc_ota.h"
#include "meet_ota.h"
#include "meet_power.h"
#include "meet_ui.h"
#include "meet_usb.h"

#include "PWR_Key.h"

#include "esp_log.h"
#include "nvs_flash.h"

static const char *TAG = "meet_fob";
static meet_arbiter_t s_arb;

static void meet_on_ota(const meet_fob_ota_status_t *status) {
  if (status == NULL) {
    return;
  }
  const bool active = status->state == MEET_FOB_OTA_STATE_READY ||
                      status->state == MEET_FOB_OTA_STATE_WRITING ||
                      status->state == MEET_FOB_OTA_STATE_VERIFY ||
                      status->state == MEET_FOB_OTA_STATE_REBOOT;
  meet_power_set_inhibit_sleep(active);
  meet_ui_set_ota(active, status->percent);
  meet_ble_publish_ota(status);
  meet_cdc_ota_publish(status);
}

static void meet_refresh_ui(void) {
  meet_ui_set_status(meet_arbiter_ui_status(&s_arb));
  meet_ui_set_camera(meet_arbiter_camera(&s_arb));
  meet_ui_set_helper(s_arb.ble_connected);
  meet_ui_set_links(meet_usb_ready(), s_arb.ble_connected);
  if (s_arb.ble_connected) {
    meet_ui_set_character(s_arb.ble_character);
  }
  meet_ui_set_mode(meet_arbiter_ui_mode(&s_arb));
}

static void meet_on_usb_mount(void) { meet_refresh_ui(); }

static void meet_on_usb_host(bool offhook, bool muted) {
  s_arb.usb_offhook = offhook;
  s_arb.usb_muted = muted;
  if (offhook) {
    s_arb.pairing = false;
  }
  ESP_LOGI(TAG, "USB host offhook=%d muted=%d", (int)offhook, (int)muted);
  meet_refresh_ui();
}

static void meet_on_ble_status(uint8_t status, uint8_t camera, uint8_t mode,
                               uint8_t character) {
  s_arb.ble_status = status;
  s_arb.ble_camera = camera;
  s_arb.ble_mode = meet_fob_mode_valid(mode) ? mode : MEET_FOB_MODE_FACE;
  s_arb.ble_character =
      meet_fob_character_valid(character) ? character : MEET_FOB_CHAR_LUMA;
  if (status != MEET_FOB_STATUS_PAIRING) {
    s_arb.pairing = false;
  }
  meet_refresh_ui();
}

static void meet_on_ble_conn(bool connected) {
  s_arb.ble_connected = connected;
  if (!connected) {
    s_arb.ble_camera = MEET_FOB_CAM_UNKNOWN;
    s_arb.ble_mode = MEET_FOB_MODE_FACE;
    s_arb.ble_status = MEET_FOB_STATUS_WAIT;
  }
  meet_refresh_ui();
}

static void meet_on_cmd(uint8_t cmd) {
  if (cmd == MEET_FOB_CMD_MEET_YES || cmd == MEET_FOB_CMD_MEET_NO) {
    if (!s_arb.ble_connected) {
      ESP_LOGI(TAG, "Meet prompt ignored (no BLE helper)");
      return;
    }
    ESP_LOGI(TAG, "Meet prompt cmd 0x%02x", cmd);
    meet_ble_notify_cmd(cmd);
    return;
  }

  if (cmd == MEET_FOB_CMD_MUTE_TAP) {
    if (meet_arbiter_tap_usb(&s_arb)) {
      ESP_LOGI(TAG, "tap -> USB mute pulse");
      meet_usb_send_mute_pulse();
      return;
    }
    if (meet_arbiter_tap_ble(&s_arb)) {
      ESP_LOGI(TAG, "tap -> BLE mute notify");
      meet_ble_notify_mute_tap();
      return;
    }
    ESP_LOGI(TAG, "mute ignored (WAIT)");
    return;
  }

  if (!meet_arbiter_helper_ready(&s_arb)) {
    ESP_LOGI(TAG, "helper action ignored (no BLE helper)");
    return;
  }
  ESP_LOGI(TAG, "helper cmd 0x%02x", cmd);
  meet_ble_notify_cmd(cmd);
}

static void meet_on_long(void) {
  if (s_arb.usb_offhook && s_arb.ble_mode == MEET_FOB_MODE_MEET) {
    return;
  }
  s_arb.pairing = true;
  meet_ble_advertise();
  ESP_LOGI(TAG, "pairing");
  meet_refresh_ui();
}

static bool meet_on_sleep_config(const meet_fob_sleep_config_t *cfg) {
  return meet_power_set_config(cfg);
}

static void meet_on_sleep_config_read(meet_fob_sleep_config_t *cfg) {
  meet_power_get_config(cfg);
}

static void meet_on_info(uint8_t out[MEET_FOB_INFO_LEN]) {
  meet_fob_info_t info;
  meet_power_fill_info(&info);
  meet_fob_info_pack(&info, out);
}

void app_main(void) {
  meet_power_handle_wakeup();
  PWR_Key_Boot_Gate(0);

  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
      ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);

  meet_arbiter_reset(&s_arb);
  meet_ui_start(meet_on_cmd, meet_on_long);
  meet_usb_set_mount_cb(meet_on_usb_mount);
  meet_usb_init(meet_on_usb_host);
  meet_ble_set_power_cbs(meet_on_sleep_config, meet_on_sleep_config_read,
                         meet_on_info);
  meet_ble_init(meet_on_ble_status, meet_on_ble_conn);
  meet_ota_init(meet_on_ota);
  (void)PWR_Key_Start_Monitor(0, NULL, 0);
  meet_power_start();
  meet_refresh_ui();
  meet_ota_confirm_boot();
  ESP_LOGI(TAG, "Meet fob ready");
}
