/** Shared Meet fob GATT constants. Keep in sync with protocol/meet_fob_protocol.h */
export const DEVICE_NAME = "Meet Fob";
export const SVC_UUID = "7e4d6565-7446-6f62-a001-000000000001";
export const CMD_UUID = "7e4d6565-7446-6f62-a001-000000000002";
export const STATUS_UUID = "7e4d6565-7446-6f62-a001-000000000003";
export const INFO_UUID = "7e4d6565-7446-6f62-a001-000000000004";
export const CONFIG_UUID = "7e4d6565-7446-6f62-a001-000000000005";

export const CMD_MUTE_TAP = 0x01;
export const CMD_CAMERA_TAP = 0x02;
export const CMD_REACT_BASE = 0x10;
export const REACT_COUNT = 9;

export const STATUS_WAIT = 0x00;
export const STATUS_LIVE = 0x01;
export const STATUS_MUTED = 0x02;
export const STATUS_PAIRING = 0x03;

export const CAM_UNKNOWN = 0x00;
export const CAM_ON = 0x01;
export const CAM_OFF = 0x02;

export const PROTO_VER = 1;
export const INFO_LEN = 8;
export const CONFIG_LEN = 8;
export const BATT_UNKNOWN = 255;

export const INFO_FLAG_CHARGING = 0x01;
export const INFO_FLAG_USB = 0x02;
export const INFO_FLAG_SLEEP_EN = 0x04;

export const SLEEP_ACTIVE = 0;
export const SLEEP_DIM = 1;
export const SLEEP_OFF = 2;

export const TIMEOUT_MIN_S = 5;
export const TIMEOUT_MAX_S = 3600;

/** Meet standard reaction row, left to right. */
export const REACTIONS = ["💖", "👍", "🎉", "👏", "😂", "😮", "😢", "🤔", "👎"];

export function isReactionCmd(cmd) {
  return cmd >= CMD_REACT_BASE && cmd < CMD_REACT_BASE + REACT_COUNT;
}

export function reactionIndex(cmd) {
  return cmd - CMD_REACT_BASE;
}

export function cameraByte(cameraOn) {
  if (cameraOn === true) return CAM_ON;
  if (cameraOn === false) return CAM_OFF;
  return CAM_UNKNOWN;
}

export function statusName(status) {
  switch (status) {
    case STATUS_LIVE:
      return "live";
    case STATUS_MUTED:
      return "muted";
    case STATUS_PAIRING:
      return "pairing";
    default:
      return "wait";
  }
}

export function sleepStageName(stage) {
  switch (stage) {
    case SLEEP_DIM:
      return "dim";
    case SLEEP_OFF:
      return "screen off";
    default:
      return "active";
  }
}

export function sleepConfigValid(cfg) {
  if (!cfg) return false;
  const enabled = cfg.enabled ? 1 : 0;
  const dim = Number(cfg.dimS);
  const off = Number(cfg.offS);
  const deep = Number(cfg.deepS);
  if (enabled !== 0 && enabled !== 1) return false;
  if (![dim, off, deep].every((n) => Number.isInteger(n))) return false;
  if (dim < TIMEOUT_MIN_S || dim > TIMEOUT_MAX_S) return false;
  if (off < TIMEOUT_MIN_S || off > TIMEOUT_MAX_S) return false;
  if (deep < TIMEOUT_MIN_S || deep > TIMEOUT_MAX_S) return false;
  return dim < off && off < deep;
}

export function packSleepConfig(cfg) {
  const bytes = new Uint8Array(CONFIG_LEN);
  bytes[0] = PROTO_VER;
  bytes[1] = cfg.enabled ? 1 : 0;
  bytes[2] = cfg.dimS & 0xff;
  bytes[3] = (cfg.dimS >> 8) & 0xff;
  bytes[4] = cfg.offS & 0xff;
  bytes[5] = (cfg.offS >> 8) & 0xff;
  bytes[6] = cfg.deepS & 0xff;
  bytes[7] = (cfg.deepS >> 8) & 0xff;
  return bytes;
}

export function unpackSleepConfig(view) {
  if (!view || view.byteLength < CONFIG_LEN || view.getUint8(0) !== PROTO_VER) {
    return null;
  }
  const cfg = {
    enabled: view.getUint8(1) === 1,
    dimS: view.getUint16(2, true),
    offS: view.getUint16(4, true),
    deepS: view.getUint16(6, true),
  };
  return sleepConfigValid(cfg) ? cfg : null;
}

export function unpackInfo(view) {
  if (!view || view.byteLength < INFO_LEN || view.getUint8(0) !== PROTO_VER) {
    return null;
  }
  const stage = view.getUint8(3);
  if (stage > SLEEP_OFF) return null;
  const flags = view.getUint8(2);
  return {
    battery: view.getUint8(1),
    charging: (flags & INFO_FLAG_CHARGING) !== 0,
    usb: (flags & INFO_FLAG_USB) !== 0,
    sleepEnabled: (flags & INFO_FLAG_SLEEP_EN) !== 0,
    stage,
    firmware: `${view.getUint8(4)}.${view.getUint8(5)}.${view.getUint8(6)}`,
  };
}
