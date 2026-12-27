/**
 * @file meet_fob_protocol.h
 * @brief Shared Meet fob GATT bytes, USB IDs, and status helpers.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEET_FOB_DEVICE_NAME "Meet Fob"

/** Custom GATT, not BLE HID. Chrome helper talks to this service. */
#define MEET_FOB_SVC_UUID "7e4d6565-7446-6f62-a001-000000000001"
#define MEET_FOB_CMD_UUID "7e4d6565-7446-6f62-a001-000000000002"
#define MEET_FOB_STATUS_UUID "7e4d6565-7446-6f62-a001-000000000003"
#define MEET_FOB_INFO_UUID "7e4d6565-7446-6f62-a001-000000000004"
#define MEET_FOB_CONFIG_UUID "7e4d6565-7446-6f62-a001-000000000005"

#define MEET_FOB_CMD_MUTE_TAP 0x01u
#define MEET_FOB_CMD_CAMERA_TAP 0x02u
#define MEET_FOB_CMD_REACT_BASE 0x10u
#define MEET_FOB_REACT_COUNT 9u

#define MEET_FOB_STATUS_WAIT 0x00u
#define MEET_FOB_STATUS_LIVE 0x01u
#define MEET_FOB_STATUS_MUTED 0x02u
#define MEET_FOB_STATUS_PAIRING 0x03u

#define MEET_FOB_CAM_UNKNOWN 0x00u
#define MEET_FOB_CAM_ON 0x01u
#define MEET_FOB_CAM_OFF 0x02u

#define MEET_FOB_USB_VID 0x303Au
#define MEET_FOB_USB_PID 0x80F0u

#define MEET_FOB_HID_REPORT_MUTE 0x01u
#define MEET_FOB_HID_REPORT_LED 0x02u

#define MEET_FOB_PROTO_VER 1u
#define MEET_FOB_INFO_LEN 8u
#define MEET_FOB_CONFIG_LEN 8u
#define MEET_FOB_BATT_UNKNOWN 255u

#define MEET_FOB_INFO_FLAG_CHARGING 0x01u
#define MEET_FOB_INFO_FLAG_USB 0x02u
#define MEET_FOB_INFO_FLAG_SLEEP_EN 0x04u

#define MEET_FOB_SLEEP_ACTIVE 0u
#define MEET_FOB_SLEEP_DIM 1u
#define MEET_FOB_SLEEP_OFF 2u

#define MEET_FOB_TIMEOUT_MIN_S 5u
#define MEET_FOB_TIMEOUT_MAX_S 3600u
#define MEET_FOB_DIM_DEFAULT_S 15u
#define MEET_FOB_OFF_DEFAULT_S 30u
#define MEET_FOB_DEEP_DEFAULT_S 120u

#define MEET_FOB_FW_MAJOR 1u
#define MEET_FOB_FW_MINOR 1u
#define MEET_FOB_FW_PATCH 0u

/** Device telemetry reported on the Info characteristic. */
typedef struct {
  uint8_t battery;
  uint8_t flags;
  uint8_t stage;
  uint8_t fw_major;
  uint8_t fw_minor;
  uint8_t fw_patch;
} meet_fob_info_t;

/** Sleep enable flag and idle timeouts in seconds. */
typedef struct {
  uint8_t enabled;
  uint16_t dim_s;
  uint16_t off_s;
  uint16_t deep_s;
} meet_fob_sleep_config_t;

/** True when @p status is a known helper/UI status byte. */
static inline bool meet_fob_status_valid(uint8_t status) {
  return status <= MEET_FOB_STATUS_PAIRING;
}

/** True when @p camera is a known camera-state byte. */
static inline bool meet_fob_camera_valid(uint8_t camera) {
  return camera <= MEET_FOB_CAM_OFF;
}

/** True when @p cmd is a helper action the fob can notify. */
static inline bool meet_fob_cmd_valid(uint8_t cmd) {
  if (cmd == MEET_FOB_CMD_MUTE_TAP || cmd == MEET_FOB_CMD_CAMERA_TAP) {
    return true;
  }
  return cmd >= MEET_FOB_CMD_REACT_BASE &&
         cmd < (uint8_t)(MEET_FOB_CMD_REACT_BASE + MEET_FOB_REACT_COUNT);
}

/** Encode a one-byte mute-tap command. */
static inline uint8_t meet_fob_cmd_mute_tap(void) { return MEET_FOB_CMD_MUTE_TAP; }

/** Encode a Meet reaction command for index 0..8. */
static inline uint8_t meet_fob_cmd_react(uint8_t index) {
  return (uint8_t)(MEET_FOB_CMD_REACT_BASE + index);
}

/** Fill default sleep settings: enabled, 15 s / 30 s / 120 s. */
static inline void meet_fob_sleep_config_default(meet_fob_sleep_config_t *cfg) {
  if (cfg == NULL) {
    return;
  }
  cfg->enabled = 1u;
  cfg->dim_s = MEET_FOB_DIM_DEFAULT_S;
  cfg->off_s = MEET_FOB_OFF_DEFAULT_S;
  cfg->deep_s = MEET_FOB_DEEP_DEFAULT_S;
}

/** True when timeouts are in range and strictly increasing. */
static inline bool meet_fob_sleep_config_valid(const meet_fob_sleep_config_t *cfg) {
  if (cfg == NULL) {
    return false;
  }
  if (cfg->enabled > 1u) {
    return false;
  }
  if (cfg->dim_s < MEET_FOB_TIMEOUT_MIN_S || cfg->dim_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  if (cfg->off_s < MEET_FOB_TIMEOUT_MIN_S || cfg->off_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  if (cfg->deep_s < MEET_FOB_TIMEOUT_MIN_S ||
      cfg->deep_s > MEET_FOB_TIMEOUT_MAX_S) {
    return false;
  }
  return cfg->dim_s < cfg->off_s && cfg->off_s < cfg->deep_s;
}

/** Pack Info into an 8-byte GATT payload. */
static inline void meet_fob_info_pack(const meet_fob_info_t *info,
                                      uint8_t out[MEET_FOB_INFO_LEN]) {
  memset(out, 0, MEET_FOB_INFO_LEN);
  if (info == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = info->battery;
  out[2] = info->flags;
  out[3] = info->stage;
  out[4] = info->fw_major;
  out[5] = info->fw_minor;
  out[6] = info->fw_patch;
}

/** Unpack an 8-byte Info payload. Returns false on bad length or version. */
static inline bool meet_fob_info_unpack(const uint8_t *in, uint16_t len,
                                        meet_fob_info_t *info) {
  if (in == NULL || info == NULL || len < MEET_FOB_INFO_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  info->battery = in[1];
  info->flags = in[2];
  info->stage = in[3];
  info->fw_major = in[4];
  info->fw_minor = in[5];
  info->fw_patch = in[6];
  return info->stage <= MEET_FOB_SLEEP_OFF;
}

/** Pack sleep config into an 8-byte GATT payload. */
static inline void meet_fob_config_pack(const meet_fob_sleep_config_t *cfg,
                                        uint8_t out[MEET_FOB_CONFIG_LEN]) {
  memset(out, 0, MEET_FOB_CONFIG_LEN);
  if (cfg == NULL) {
    return;
  }
  out[0] = MEET_FOB_PROTO_VER;
  out[1] = cfg->enabled;
  out[2] = (uint8_t)(cfg->dim_s & 0xffu);
  out[3] = (uint8_t)((cfg->dim_s >> 8) & 0xffu);
  out[4] = (uint8_t)(cfg->off_s & 0xffu);
  out[5] = (uint8_t)((cfg->off_s >> 8) & 0xffu);
  out[6] = (uint8_t)(cfg->deep_s & 0xffu);
  out[7] = (uint8_t)((cfg->deep_s >> 8) & 0xffu);
}

/** Unpack and validate an 8-byte Config payload. */
static inline bool meet_fob_config_unpack(const uint8_t *in, uint16_t len,
                                          meet_fob_sleep_config_t *cfg) {
  if (in == NULL || cfg == NULL || len < MEET_FOB_CONFIG_LEN) {
    return false;
  }
  if (in[0] != MEET_FOB_PROTO_VER) {
    return false;
  }
  cfg->enabled = in[1];
  cfg->dim_s = (uint16_t)in[2] | ((uint16_t)in[3] << 8);
  cfg->off_s = (uint16_t)in[4] | ((uint16_t)in[5] << 8);
  cfg->deep_s = (uint16_t)in[6] | ((uint16_t)in[7] << 8);
  return meet_fob_sleep_config_valid(cfg);
}

#ifdef __cplusplus
}
#endif
