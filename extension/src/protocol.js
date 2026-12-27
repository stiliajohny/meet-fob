/** Shared Meet fob GATT constants. Keep in sync with protocol/meet_fob_protocol.h */
export const DEVICE_NAME = "Meet Fob";
export const SVC_UUID = "7e4d6565-7446-6f62-a001-000000000001";
export const CMD_UUID = "7e4d6565-7446-6f62-a001-000000000002";
export const STATUS_UUID = "7e4d6565-7446-6f62-a001-000000000003";
export const INFO_UUID = "7e4d6565-7446-6f62-a001-000000000004";
export const CONFIG_UUID = "7e4d6565-7446-6f62-a001-000000000005";
export const OTA_CTRL_UUID = "7e4d6565-7446-6f62-a001-000000000006";
export const OTA_DATA_UUID = "7e4d6565-7446-6f62-a001-000000000007";

export const CMD_MUTE_TAP = 0x01;
export const CMD_CAMERA_TAP = 0x02;
export const CMD_MEET_YES = 0x03;
export const CMD_MEET_NO = 0x04;
export const CMD_REACT_BASE = 0x10;
export const REACT_COUNT = 9;

export const STATUS_WAIT = 0x00;
export const STATUS_LIVE = 0x01;
export const STATUS_MUTED = 0x02;
export const STATUS_PAIRING = 0x03;

export const CAM_UNKNOWN = 0x00;
export const CAM_ON = 0x01;
export const CAM_OFF = 0x02;

export const STATUS_LEN = 4;
export const MODE_FACE = 0x00;
export const MODE_PROMPT = 0x01;
export const MODE_MEET = 0x02;

export const CHAR_LUMA = 0x00;
export const CHAR_MOCHI = 0x01;
export const CHAR_BIT = 0x02;

export const CHARACTERS = [
  { id: CHAR_LUMA, key: "luma", name: "Luma" },
  { id: CHAR_MOCHI, key: "mochi", name: "Mochi" },
  { id: CHAR_BIT, key: "bit", name: "Bit" },
];

export const PROTO_VER = 1;
export const INFO_LEN = 8;
export const CONFIG_LEN = 8;
export const BATT_UNKNOWN = 255;

export const INFO_FLAG_CHARGING = 0x01;
export const INFO_FLAG_USB = 0x02;
export const INFO_FLAG_SLEEP_EN = 0x04;
export const INFO_FLAG_OTA = 0x08;

export const OTA_OP_HELLO = 0x00;
export const OTA_OP_START = 0x01;
export const OTA_OP_COMMIT = 0x02;
export const OTA_OP_ABORT = 0x03;
export const OTA_OP_DATA = 0x04;
export const OTA_OP_STATUS = 0x10;

export const OTA_STATE_IDLE = 0;
export const OTA_STATE_READY = 1;
export const OTA_STATE_WRITING = 2;
export const OTA_STATE_VERIFY = 3;
export const OTA_STATE_REBOOT = 4;
export const OTA_STATE_ERROR = 5;

export const OTA_SHA_LEN = 32;
export const OTA_STATUS_LEN = 12;
export const OTA_DATA_HDR = 4;
export const CDC_MAGIC0 = 0xa5;
export const CDC_MAGIC1 = 0x5a;
export const CDC_HDR_LEN = 5;

export const USB_VID = 0x303a;
export const USB_PID_APP = 0x80f0;
export const USB_PID_JTAG = 0x1001;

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

export function modeValid(mode) {
  return mode === MODE_FACE || mode === MODE_PROMPT || mode === MODE_MEET;
}

export function characterValid(character) {
  return (
    character === CHAR_LUMA ||
    character === CHAR_MOCHI ||
    character === CHAR_BIT
  );
}

export function characterId(value) {
  if (typeof value === "number" && characterValid(value)) return value;
  const key = String(value || "").toLowerCase();
  const found = CHARACTERS.find((item) => item.key === key);
  return found ? found.id : CHAR_LUMA;
}

export function characterName(id) {
  const found = CHARACTERS.find((item) => item.id === characterId(id));
  return found ? found.name : "Luma";
}

export function packStatus(status, camera, mode, character) {
  return Uint8Array.of(
    typeof status === "number" ? status : STATUS_WAIT,
    typeof camera === "number" ? camera : CAM_UNKNOWN,
    modeValid(mode) ? mode : MODE_FACE,
    characterValid(character) ? character : CHAR_LUMA,
  );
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
    ota: (flags & INFO_FLAG_OTA) !== 0,
    stage,
    firmware: `${view.getUint8(4)}.${view.getUint8(5)}.${view.getUint8(6)}`,
  };
}

/** CRC-16/CCITT-FALSE matching the firmware CDC framer. */
export function crc16(bytes) {
  let crc = 0xffff;
  for (const value of bytes) {
    crc ^= value << 8;
    for (let bit = 0; bit < 8; bit += 1) {
      crc = crc & 0x8000 ? ((crc << 1) ^ 0x1021) & 0xffff : (crc << 1) & 0xffff;
    }
  }
  return crc;
}

export function unpackOtaStatus(view) {
  if (!view || view.byteLength < OTA_STATUS_LEN || view.getUint8(0) !== PROTO_VER) {
    return null;
  }
  const state = view.getUint8(1);
  if (state > OTA_STATE_ERROR) return null;
  return {
    state,
    err: view.getUint8(2),
    percent: view.getUint8(3),
    received: view.getUint32(4, true),
    size: view.getUint32(8, true),
  };
}

export function packOtaStart(size, sha256) {
  const bytes = new Uint8Array(5 + OTA_SHA_LEN);
  bytes[0] = OTA_OP_START;
  bytes[1] = size & 0xff;
  bytes[2] = (size >> 8) & 0xff;
  bytes[3] = (size >> 16) & 0xff;
  bytes[4] = (size >> 24) & 0xff;
  bytes.set(sha256, 5);
  return bytes;
}

export function packOtaData(offset, chunk) {
  const bytes = new Uint8Array(OTA_DATA_HDR + chunk.byteLength);
  bytes[0] = offset & 0xff;
  bytes[1] = (offset >> 8) & 0xff;
  bytes[2] = (offset >> 16) & 0xff;
  bytes[3] = (offset >> 24) & 0xff;
  bytes.set(chunk, OTA_DATA_HDR);
  return bytes;
}

export function packCdcFrame(type, payload = new Uint8Array()) {
  const frame = new Uint8Array(CDC_HDR_LEN + payload.byteLength + 2);
  frame[0] = CDC_MAGIC0;
  frame[1] = CDC_MAGIC1;
  frame[2] = type;
  frame[3] = payload.byteLength & 0xff;
  frame[4] = (payload.byteLength >> 8) & 0xff;
  frame.set(payload, CDC_HDR_LEN);
  const crc = crc16(frame.subarray(0, CDC_HDR_LEN + payload.byteLength));
  frame[frame.length - 2] = crc & 0xff;
  frame[frame.length - 1] = (crc >> 8) & 0xff;
  return frame;
}

export function otaErrorText(err) {
  switch (err) {
    case 1:
      return "Fob is already updating";
    case 2:
      return "Firmware image size is invalid";
    case 3:
      return "Firmware chunk offset mismatch";
    case 4:
      return "Fob could not write flash";
    case 5:
      return "Firmware hash mismatch";
    case 6:
      return "Fob rejected the new image";
    case 7:
      return "OTA was not ready for that step";
    case 8:
      return "OTA protocol error";
    default:
      return "OTA failed";
  }
}
