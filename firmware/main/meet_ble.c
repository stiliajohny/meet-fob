/**
 * @file meet_ble.c
 * @brief NimBLE GATT peripheral for the Chrome helper.
 */

#include "meet_ble.h"

#include "meet_fob_protocol.h"
#include "meet_ota.h"

#include <stddef.h>

#include <string.h>

#include "esp_log.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "meet_ble";

static meet_ble_status_cb_t s_status_cb;
static meet_ble_conn_cb_t s_conn_cb;
static meet_ble_config_cb_t s_config_cb;
static meet_ble_cfg_read_cb_t s_config_read_cb;
static meet_ble_info_cb_t s_info_cb;
static uint16_t s_cmd_handle;
static uint16_t s_info_handle;
static uint16_t s_ota_ctrl_handle;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;
static uint8_t s_status = MEET_FOB_STATUS_WAIT;
static uint8_t s_camera = MEET_FOB_CAM_UNKNOWN;
static uint8_t s_mode = MEET_FOB_MODE_FACE;
static uint8_t s_character = MEET_FOB_CHAR_LUMA;
static uint8_t s_info[MEET_FOB_INFO_LEN];
static bool s_stopping;
static struct ble_npl_event s_ota_ev;
static meet_fob_ota_status_t s_ota_status;
static bool s_ota_ev_ready;

/* NimBLE stores 128-bit UUIDs little-endian. */
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_cmd_uuid =
    BLE_UUID128_INIT(0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_status_uuid =
    BLE_UUID128_INIT(0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_info_uuid =
    BLE_UUID128_INIT(0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_config_uuid =
    BLE_UUID128_INIT(0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_ota_ctrl_uuid =
    BLE_UUID128_INIT(0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_ota_data_uuid =
    BLE_UUID128_INIT(0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);

void ble_store_config_init(void);

static int meet_ble_gap_event(struct ble_gap_event *event, void *arg);

static int meet_ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg) {
  (void)conn_handle;
  (void)arg;

  if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_status_uuid.u) == 0) {
      uint8_t packed[MEET_FOB_STATUS_LEN];
      meet_fob_status_pkt_t pkt = {
          .status = s_status,
          .camera = s_camera,
          .mode = s_mode,
          .character = s_character,
      };
      meet_fob_status_pack(&pkt, packed);
      return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0
                 ? 0
                 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_cmd_uuid.u) == 0) {
      uint8_t idle = 0;
      return os_mbuf_append(ctxt->om, &idle, sizeof(idle)) == 0
                 ? 0
                 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_info_uuid.u) == 0) {
      if (s_info_cb != NULL) {
        s_info_cb(s_info);
      }
      return os_mbuf_append(ctxt->om, s_info, sizeof(s_info)) == 0
                 ? 0
                 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_config_uuid.u) == 0) {
      meet_fob_sleep_config_t cfg;
      uint8_t payload[MEET_FOB_CONFIG_LEN];
      meet_fob_sleep_config_default(&cfg);
      if (s_config_read_cb != NULL) {
        s_config_read_cb(&cfg);
      }
      meet_fob_config_pack(&cfg, payload);
      return os_mbuf_append(ctxt->om, payload, sizeof(payload)) == 0
                 ? 0
                 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(ctxt->chr->uuid, &s_ota_ctrl_uuid.u) == 0) {
      meet_fob_ota_status_t st;
      uint8_t payload[MEET_FOB_OTA_STATUS_LEN];
      meet_ota_get_status(&st);
      meet_fob_ota_status_pack(&st, payload);
      return os_mbuf_append(ctxt->om, payload, sizeof(payload)) == 0
                 ? 0
                 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
  }

  if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
      ble_uuid_cmp(ctxt->chr->uuid, &s_status_uuid.u) == 0) {
    uint8_t payload[MEET_FOB_STATUS_LEN] = {MEET_FOB_STATUS_WAIT,
                                           MEET_FOB_CAM_UNKNOWN,
                                           MEET_FOB_MODE_FACE,
                                           MEET_FOB_CHAR_LUMA};
    uint16_t len = 0;
    meet_fob_status_pkt_t pkt;
    const int rc =
        ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len);
    if (rc != 0 || !meet_fob_status_unpack(payload, len, &pkt)) {
      return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    s_status = pkt.status;
    s_camera = pkt.camera;
    s_mode = pkt.mode;
    s_character = pkt.character;
    ESP_LOGI(TAG, "helper status %u camera %u mode %u character %u",
             (unsigned)s_status, (unsigned)s_camera, (unsigned)s_mode,
             (unsigned)s_character);
    if (s_status_cb != NULL) {
      s_status_cb(s_status, s_camera, s_mode, s_character);
    }
    return 0;
  }

  if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
      ble_uuid_cmp(ctxt->chr->uuid, &s_ota_ctrl_uuid.u) == 0) {
    uint8_t payload[MEET_FOB_OTA_START_LEN] = {0};
    uint16_t len = 0;
    const int rc =
        ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len);
    if (rc != 0 || len < 1) {
      return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (payload[0] == MEET_FOB_OTA_OP_START) {
      uint32_t size = 0;
      uint8_t sha[MEET_FOB_OTA_SHA_LEN];
      if (!meet_fob_ota_start_unpack(payload, len, &size, sha) ||
          !meet_ota_start(size, sha)) {
        return BLE_ATT_ERR_UNLIKELY;
      }
      return 0;
    }
    if (payload[0] == MEET_FOB_OTA_OP_COMMIT) {
      return meet_ota_commit_async() ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    if (payload[0] == MEET_FOB_OTA_OP_ABORT) {
      meet_ota_request_abort();
      return 0;
    }
    return BLE_ATT_ERR_UNLIKELY;
  }

  if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
      ble_uuid_cmp(ctxt->chr->uuid, &s_ota_data_uuid.u) == 0) {
    uint8_t payload[MEET_FOB_OTA_DATA_HDR + 244];
    uint16_t len = 0;
    const int rc =
        ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len);
    if (rc != 0 || len <= MEET_FOB_OTA_DATA_HDR) {
      return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    const uint32_t offset = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                            ((uint32_t)payload[2] << 16) |
                            ((uint32_t)payload[3] << 24);
    if (!meet_ota_write_async(offset, payload + MEET_FOB_OTA_DATA_HDR,
                              (uint16_t)(len - MEET_FOB_OTA_DATA_HDR))) {
      return BLE_ATT_ERR_UNLIKELY;
    }
    return 0;
  }

  if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
      ble_uuid_cmp(ctxt->chr->uuid, &s_config_uuid.u) == 0) {
    uint8_t payload[MEET_FOB_CONFIG_LEN] = {0};
    uint16_t len = 0;
    meet_fob_sleep_config_t cfg;
    const int rc =
        ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len);
    if (rc != 0 || !meet_fob_config_unpack(payload, len, &cfg)) {
      return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (s_config_cb == NULL || !s_config_cb(&cfg)) {
      return BLE_ATT_ERR_UNLIKELY;
    }
    ESP_LOGI(TAG, "sleep config enabled=%u dim=%u off=%u deep=%u",
             (unsigned)cfg.enabled, (unsigned)cfg.dim_s, (unsigned)cfg.off_s,
             (unsigned)cfg.deep_s);
    return 0;
  }

  (void)attr_handle;
  return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &s_cmd_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                    .val_handle = &s_cmd_handle,
                },
                {
                    .uuid = &s_status_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                             BLE_GATT_CHR_F_WRITE_NO_RSP,
                },
                {
                    .uuid = &s_info_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                    .val_handle = &s_info_handle,
                },
                {
                    .uuid = &s_config_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE,
                },
                {
                    .uuid = &s_ota_ctrl_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                             BLE_GATT_CHR_F_NOTIFY,
                    .val_handle = &s_ota_ctrl_handle,
                },
                {
                    .uuid = &s_ota_data_uuid.u,
                    .access_cb = meet_ble_gatt_access,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                },
                {0},
            },
    },
    {0},
};

static void meet_ble_advertise_now(void) {
  if (s_stopping) {
    return;
  }
  struct ble_hs_adv_fields fields;
  memset(&fields, 0, sizeof(fields));
  fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  fields.name = (uint8_t *)MEET_FOB_DEVICE_NAME;
  fields.name_len = strlen(MEET_FOB_DEVICE_NAME);
  fields.name_is_complete = 1;
  fields.uuids128 = (ble_uuid128_t *)&s_svc_uuid;
  fields.num_uuids128 = 1;
  fields.uuids128_is_complete = 1;

  int rc = ble_gap_adv_set_fields(&fields);
  if (rc != 0) {
    ESP_LOGE(TAG, "adv fields rc=%d", rc);
    return;
  }

  struct ble_gap_adv_params params;
  memset(&params, 0, sizeof(params));
  params.conn_mode = BLE_GAP_CONN_MODE_UND;
  params.disc_mode = BLE_GAP_DISC_MODE_GEN;
  params.itvl_min = 32; /* 20 ms */
  params.itvl_max = 48; /* 30 ms */
  rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params,
                         meet_ble_gap_event, NULL);
  if (rc != 0) {
    ESP_LOGE(TAG, "adv start rc=%d", rc);
  } else {
    ESP_LOGI(TAG, "advertising as %s", MEET_FOB_DEVICE_NAME);
  }
}

static void meet_ble_speed_up(uint16_t conn_handle) {
  const struct ble_gap_upd_params conn = {
      .itvl_min = 12, /* 15 ms */
      .itvl_max = 24, /* 30 ms */
      .latency = 0,
      .supervision_timeout = 600,
      .min_ce_len = 0,
      .max_ce_len = 0,
  };
  int rc = ble_gap_update_params(conn_handle, &conn);
  if (rc != 0) {
    ESP_LOGW(TAG, "conn update rc=%d", rc);
  }

  rc = ble_gap_set_data_len(conn_handle, 251, 2120);
  if (rc != 0) {
    ESP_LOGW(TAG, "data len rc=%d", rc);
  }

  rc = ble_gap_set_prefered_le_phy(conn_handle, BLE_GAP_LE_PHY_2M_MASK,
                                   BLE_GAP_LE_PHY_2M_MASK, 0);
  if (rc != 0) {
    ESP_LOGW(TAG, "phy rc=%d", rc);
  }
}

static int meet_ble_gap_event(struct ble_gap_event *event, void *arg) {
  (void)arg;
  switch (event->type) {
  case BLE_GAP_EVENT_CONNECT:
    if (event->connect.status == 0) {
      s_conn_handle = event->connect.conn_handle;
      ESP_LOGI(TAG, "helper connected");
      meet_ble_speed_up(s_conn_handle);
      if (s_conn_cb != NULL) {
        s_conn_cb(true);
      }
    } else {
      meet_ble_advertise_now();
    }
    return 0;
  case BLE_GAP_EVENT_DISCONNECT:
    ESP_LOGI(TAG, "helper disconnected");
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    if (meet_ota_active()) {
      meet_ota_request_abort();
    }
    if (s_conn_cb != NULL) {
      s_conn_cb(false);
    }
    if (!s_stopping) {
      meet_ble_advertise_now();
    }
    return 0;
  case BLE_GAP_EVENT_ADV_COMPLETE:
    meet_ble_advertise_now();
    return 0;
  case BLE_GAP_EVENT_CONN_UPDATE: {
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(event->conn_update.conn_handle, &desc) == 0) {
      ESP_LOGI(TAG, "conn itvl=%u latency=%u", (unsigned)desc.conn_itvl,
               (unsigned)desc.conn_latency);
    }
    return 0;
  }
  default:
    return 0;
  }
}

static void meet_ble_on_sync(void) {
  int rc = ble_hs_util_ensure_addr(0);
  if (rc != 0) {
    ESP_LOGE(TAG, "ensure addr rc=%d", rc);
    return;
  }
  rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
  if (rc != 0) {
    ESP_LOGE(TAG, "infer addr rc=%d", rc);
    return;
  }
  (void)ble_gap_set_prefered_default_le_phy(BLE_GAP_LE_PHY_2M_MASK,
                                            BLE_GAP_LE_PHY_2M_MASK);
  meet_ble_advertise_now();
}

static void meet_ble_on_reset(int reason) {
  ESP_LOGW(TAG, "nimble reset reason=%d", reason);
}

static void meet_ble_host_task(void *param) {
  (void)param;
  nimble_port_run();
  nimble_port_freertos_deinit();
}

void meet_ble_notify_cmd(uint8_t cmd) {
  if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || !meet_fob_cmd_valid(cmd)) {
    return;
  }
  struct os_mbuf *om = ble_hs_mbuf_from_flat(&cmd, sizeof(cmd));
  if (om == NULL) {
    return;
  }
  const int rc = ble_gatts_notify_custom(s_conn_handle, s_cmd_handle, om);
  if (rc != 0) {
    ESP_LOGW(TAG, "notify rc=%d", rc);
  }
}

void meet_ble_notify_mute_tap(void) {
  meet_ble_notify_cmd(meet_fob_cmd_mute_tap());
}

void meet_ble_set_power_cbs(meet_ble_config_cb_t on_config,
                            meet_ble_cfg_read_cb_t on_config_read,
                            meet_ble_info_cb_t on_info) {
  s_config_cb = on_config;
  s_config_read_cb = on_config_read;
  s_info_cb = on_info;
}

void meet_ble_publish_info(const uint8_t info[MEET_FOB_INFO_LEN]) {
  if (info == NULL) {
    return;
  }
  memcpy(s_info, info, MEET_FOB_INFO_LEN);
  if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
    return;
  }
  struct os_mbuf *om = ble_hs_mbuf_from_flat(s_info, sizeof(s_info));
  if (om == NULL) {
    return;
  }
  const int rc = ble_gatts_notify_custom(s_conn_handle, s_info_handle, om);
  if (rc != 0) {
    ESP_LOGW(TAG, "info notify rc=%d", rc);
  }
}

static void meet_ble_send_ota_notify(void) {
  uint8_t payload[MEET_FOB_OTA_STATUS_LEN];
  if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
    return;
  }
  meet_fob_ota_status_pack(&s_ota_status, payload);
  struct os_mbuf *om = ble_hs_mbuf_from_flat(payload, sizeof(payload));
  if (om == NULL) {
    return;
  }
  const int rc = ble_gatts_notify_custom(s_conn_handle, s_ota_ctrl_handle, om);
  if (rc != 0) {
    ESP_LOGW(TAG, "ota notify rc=%d", rc);
  }
}

static void meet_ble_ota_ev(struct ble_npl_event *ev) {
  (void)ev;
  meet_ble_send_ota_notify();
}

void meet_ble_publish_ota(const meet_fob_ota_status_t *status) {
  if (status == NULL || !s_ota_ev_ready) {
    return;
  }
  s_ota_status = *status;
  ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_ota_ev);
}

void meet_ble_stop(void) {
  s_stopping = true;
  if (ble_gap_adv_active()) {
    (void)ble_gap_adv_stop();
  }
  if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
    (void)ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
  }
}

bool meet_ble_connected(void) {
  return s_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}

void meet_ble_advertise(void) {
  if (!ble_gap_adv_active()) {
    meet_ble_advertise_now();
  }
}

void meet_ble_init(meet_ble_status_cb_t on_status, meet_ble_conn_cb_t on_conn) {
  s_status_cb = on_status;
  s_conn_cb = on_conn;

  ESP_ERROR_CHECK(nimble_port_init());
  ble_hs_cfg.reset_cb = meet_ble_on_reset;
  ble_hs_cfg.sync_cb = meet_ble_on_sync;
  ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

  ble_svc_gap_init();
  ble_svc_gatt_init();
  ESP_ERROR_CHECK(ble_gatts_count_cfg(s_gatt_svcs) == 0 ? ESP_OK : ESP_FAIL);
  ESP_ERROR_CHECK(ble_gatts_add_svcs(s_gatt_svcs) == 0 ? ESP_OK : ESP_FAIL);
  ESP_ERROR_CHECK(ble_svc_gap_device_name_set(MEET_FOB_DEVICE_NAME) == 0
                      ? ESP_OK
                      : ESP_FAIL);
  ble_store_config_init();
  ble_npl_event_init(&s_ota_ev, meet_ble_ota_ev, NULL);
  s_ota_ev_ready = true;
  nimble_port_freertos_init(meet_ble_host_task);
}
