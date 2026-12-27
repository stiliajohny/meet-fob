/** BLE and running-app USB OTA writers for Meet Fob. */
import {
    CDC_HDR_LEN,
    CDC_MAGIC0,
    CDC_MAGIC1,
    OTA_CTRL_UUID,
    OTA_DATA_UUID,
    OTA_OP_ABORT,
    OTA_OP_COMMIT,
    OTA_OP_DATA,
    OTA_OP_HELLO,
    OTA_OP_START,
    OTA_OP_STATUS,
    OTA_STATE_ERROR,
    OTA_STATE_READY,
    OTA_STATE_REBOOT,
    crc16,
    otaErrorText,
    packCdcFrame,
    packOtaData,
    packOtaStart,
    unpackOtaStatus,
} from "./protocol.js";

const BLE_CHUNK = 180;
const CDC_CHUNK = 512;

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function throwIfError(status) {
  if (status && status.state === OTA_STATE_ERROR) {
    throw new Error(otaErrorText(status.err));
  }
}

async function waitForStatus(readStatus, predicate, timeoutMs, label) {
  const start = Date.now();
  while (Date.now() - start < timeoutMs) {
    const status = await readStatus();
    throwIfError(status);
    if (status && predicate(status)) return status;
    await sleep(80);
  }
  throw new Error(`${label} timed out`);
}

/**
 * Stream an app image over BLE OTA characteristics.
 * @param {BluetoothRemoteGATTService} service
 * @param {Uint8Array} image
 * @param {Uint8Array} sha256
 * @param {(status: object) => void} onProgress
 */
export async function flashBle(service, image, sha256, onProgress) {
  const ctrl = await service.getCharacteristic(OTA_CTRL_UUID);
  const data = await service.getCharacteristic(OTA_DATA_UUID);
  let last = unpackOtaStatus(await ctrl.readValue());
  const onNotify = (event) => {
    last = unpackOtaStatus(event.target.value) || last;
    if (onProgress && last) onProgress(last);
  };
  if (ctrl.properties.notify) {
    await ctrl.startNotifications();
    ctrl.addEventListener("characteristicvaluechanged", onNotify);
  }
  const readStatus = async () => {
    last = unpackOtaStatus(await ctrl.readValue()) || last;
    if (onProgress && last) onProgress(last);
    return last;
  };

  try {
    await ctrl.writeValue(packOtaStart(image.byteLength, sha256));
    await waitForStatus(
      readStatus,
      (status) =>
        status.state === OTA_STATE_READY || status.state === OTA_STATE_WRITING,
      60000,
      "BLE OTA start",
    );
    for (let offset = 0; offset < image.byteLength; offset += BLE_CHUNK) {
      const chunk = image.subarray(
        offset,
        Math.min(offset + BLE_CHUNK, image.byteLength),
      );
      const payload = packOtaData(offset, chunk);
      await data.writeValue(payload);
      if (offset === 0 || offset + chunk.byteLength >= image.byteLength) {
        await readStatus();
      } else if (onProgress) {
        onProgress({
          state: 2,
          err: 0,
          percent: Math.floor(
            ((offset + chunk.byteLength) * 100) / image.byteLength,
          ),
          received: offset + chunk.byteLength,
          size: image.byteLength,
        });
      }
    }
    await waitForStatus(
      readStatus,
      (status) => status.received === image.byteLength,
      15000,
      "BLE OTA write",
    );
    await ctrl.writeValue(Uint8Array.of(OTA_OP_COMMIT));
    await waitForStatus(
      readStatus,
      (status) => status.state === OTA_STATE_REBOOT,
      30000,
      "BLE OTA commit",
    );
  } catch (err) {
    try {
      await ctrl.writeValue(Uint8Array.of(OTA_OP_ABORT));
    } catch (_abortErr) {
      /* Device may already have dropped the link. */
    }
    throw err;
  } finally {
    ctrl.removeEventListener("characteristicvaluechanged", onNotify);
  }
}

class CdcReader {
  constructor(port) {
    this.port = port;
    this.buffer = new Uint8Array();
    this.status = null;
    this.closed = false;
    this.reader = port.readable.getReader();
    this.loop = this.pump();
  }

  async pump() {
    try {
      while (!this.closed) {
        const { value, done } = await this.reader.read();
        if (done) break;
        if (!value || value.byteLength === 0) continue;
        const next = new Uint8Array(this.buffer.byteLength + value.byteLength);
        next.set(this.buffer, 0);
        next.set(value, this.buffer.byteLength);
        this.buffer = next;
        this.consume();
      }
    } catch (_err) {
      this.closed = true;
    }
  }

  consume() {
    while (this.buffer.byteLength >= CDC_HDR_LEN + 2) {
      if (this.buffer[0] !== CDC_MAGIC0 || this.buffer[1] !== CDC_MAGIC1) {
        this.buffer = this.buffer.subarray(1);
        continue;
      }
      const len = this.buffer[3] | (this.buffer[4] << 8);
      const need = CDC_HDR_LEN + len + 2;
      if (this.buffer.byteLength < need) return;
      const frame = this.buffer.subarray(0, need);
      const got = frame[need - 2] | (frame[need - 1] << 8);
      const expect = crc16(frame.subarray(0, CDC_HDR_LEN + len));
      this.buffer = this.buffer.subarray(need);
      if (got !== expect || frame[2] !== OTA_OP_STATUS) continue;
      this.status = unpackOtaStatus(
        new DataView(frame.buffer, frame.byteOffset + CDC_HDR_LEN, len),
      );
    }
  }

  async close() {
    this.closed = true;
    try {
      await this.reader.cancel();
    } catch (_err) {
      /* Port may already be closed. */
    }
    try {
      this.reader.releaseLock();
    } catch (_err) {
      /* Ignore a released reader. */
    }
    await this.loop;
  }
}

async function writeFrame(port, frame) {
  const writer = port.writable.getWriter();
  try {
    await writer.write(frame);
  } finally {
    writer.releaseLock();
  }
}

/**
 * Stream an app image over the running Meet Fob CDC port.
 * @param {SerialPort} port
 * @param {Uint8Array} image
 * @param {Uint8Array} sha256
 * @param {(status: object) => void} onProgress
 */
export async function flashCdc(port, image, sha256, onProgress) {
  await port.open({ baudRate: 115200 });
  const reader = new CdcReader(port);
  const readStatus = async () => {
    if (onProgress && reader.status) onProgress(reader.status);
    throwIfError(reader.status);
    return reader.status;
  };
  try {
    await writeFrame(port, packCdcFrame(OTA_OP_HELLO));
    await waitForStatus(
      readStatus,
      (status) => Boolean(status),
      4000,
      "USB CDC hello",
    );
    const start = new Uint8Array(4 + sha256.byteLength);
    start[0] = image.byteLength & 0xff;
    start[1] = (image.byteLength >> 8) & 0xff;
    start[2] = (image.byteLength >> 16) & 0xff;
    start[3] = (image.byteLength >> 24) & 0xff;
    start.set(sha256, 4);
    await writeFrame(port, packCdcFrame(OTA_OP_START, start));
    await waitForStatus(
      readStatus,
      (status) =>
        status.state === OTA_STATE_READY || status.state === OTA_STATE_WRITING,
      60000,
      "USB CDC start",
    );
    for (let offset = 0; offset < image.byteLength; offset += CDC_CHUNK) {
      const chunk = image.subarray(
        offset,
        Math.min(offset + CDC_CHUNK, image.byteLength),
      );
      await writeFrame(
        port,
        packCdcFrame(OTA_OP_DATA, packOtaData(offset, chunk)),
      );
      await waitForStatus(
        readStatus,
        (status) => status.received >= offset + chunk.byteLength,
        10000,
        "USB CDC write",
      );
    }
    await writeFrame(port, packCdcFrame(OTA_OP_COMMIT));
    await waitForStatus(
      readStatus,
      (status) => status.state === OTA_STATE_REBOOT,
      30000,
      "USB CDC commit",
    );
  } catch (err) {
    try {
      await writeFrame(port, packCdcFrame(OTA_OP_ABORT));
    } catch (_abortErr) {
      /* Port may already be gone after reboot. */
    }
    throw err;
  } finally {
    await reader.close();
    try {
      await port.close();
    } catch (_err) {
      /* Ignore close after reboot. */
    }
  }
}

/**
 * Ask Chrome for the running Meet Fob CDC port.
 * @returns {Promise<SerialPort>}
 */
export async function requestAppPort() {
  if (!navigator.serial) {
    throw new Error("This Chrome build does not support Web Serial");
  }
  return navigator.serial.requestPort({
    filters: [{ usbVendorId: 0x303a, usbProductId: 0x80f0 }],
  });
}
