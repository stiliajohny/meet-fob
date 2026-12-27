/** BOOT-mode USB flash using vendored esptool-js. */
import { ESPLoader, Transport } from "../vendor/esptool-js/bundle.js";

/**
 * Ask Chrome for an ESP download-mode serial port.
 * @returns {Promise<SerialPort>}
 */
export async function requestBootPort() {
  if (!navigator.serial) {
    throw new Error("This Chrome build does not support Web Serial");
  }
  return navigator.serial.requestPort({
    filters: [{ usbVendorId: 0x303a }],
  });
}

/**
 * Flash a merged Meet Fob image at offset 0 while the chip is in BOOT mode.
 * @param {SerialPort} port
 * @param {Uint8Array} image
 * @param {(written: number, total: number) => void} onProgress
 */
export async function flashBoot(port, image, onProgress) {
  const transport = new Transport(port, false);
  const loader = new ESPLoader({
    transport,
    baudrate: 115200,
    romBaudrate: 115200,
    terminal: {
      clean() {},
      writeLine(text) {
        console.log(text);
      },
      write(text) {
        console.log(text);
      },
    },
  });
  try {
    await loader.main();
    await loader.writeFlash({
      fileArray: [{ data: image, address: 0 }],
      flashMode: "keep",
      flashFreq: "keep",
      flashSize: "keep",
      eraseAll: false,
      compress: true,
      reportProgress(_fileIndex, written, total) {
        if (onProgress) onProgress(written, total);
      },
    });
    await loader.after("hard_reset");
  } finally {
    try {
      await transport.disconnect();
    } catch (_err) {
      /* Port may already be closed after reset. */
    }
  }
}
