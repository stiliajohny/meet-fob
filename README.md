# Meet Fob

Google Meet controller for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.

Mute, camera, and Meet reactions work while the Meet tab is in the background. Keyboard shortcuts are not used.

## Paths

- **USB Call control**: plug the fob in, then in Meet open Settings → Audio → Call control → Connect device. Chrome talks to the fob over WebHID. This path is mute only.
- **BLE + helper**: install the Chrome helper, keep the session tab open, and connect the fob. The helper clicks Meet mute, camera, and reactions, then writes state back to the round screen.
- If both are available, USB wins for mute so one tap cannot mute twice. Camera and reactions still go through the helper.

Meet’s own Bluetooth Call control is ChromeOS-only. This fob uses custom BLE GATT plus the helper on macOS and Linux.

## Hardware

- Board: Waveshare 1.75C, 466×466 CO5300, CST9217 touch
- ESP-IDF 5.5.1
- GPIO14 is I2C SCL. Do not reuse other mute-button pin maps.

## Firmware releases

Tagged builds are published on [GitHub Releases](https://github.com/stiliajohny/meet-fob/releases). Each release includes:

- `version.json` — firmware version the Chrome helper checks
- `meet-fob-firmware-<version>.zip` — bootloader, partition table, OTA data, app, and flash notes
- `meet-fob-helper.zip` — Chrome helper
- loose `.bin` files, including `ota_data_initial.bin` and a merged `meet-fob-full.bin` when esptool can merge them

To publish a release, bump `VERSION`, `firmware/CMakeLists.txt` (`PROJECT_VER`), and `MEET_FOB_FW_*` in `protocol/meet_fob_protocol.h` to the same `major.minor.patch`, then tag `vX.Y.Z`.

## Build

Install ESP-IDF 5.5.1, then:

```bash
. "$IDF_PATH/export.sh"
make build
make flash PORT=/dev/cu.usbmodem101
make monitor PORT=/dev/cu.usbmodem101
```

`make help` lists every target. Override the toolchain with `IDF_EXPORT=/path/to/esp-idf/export.sh`.

After the app starts, USB switches from Serial/JTAG to TinyUSB CDC+HID. If the monitor port disappears, run `make list-ports` and use the new CDC port.

A later flash cannot use `/dev/cu.usbmodem175C1`. Power the fob off, hold the bottom **BOOT** button, power it on, keep holding BOOT, then run `make flash`. If the battery keeps the screen on after USB unplug, hold **PWR** about 4 seconds to power off first.

## Chrome helper

1. Open `chrome://extensions`, enable Developer mode, Load unpacked, and select `extension/`.
2. Click the Meet Fob toolbar icon. That opens the session tab.
3. Click **Connect Meet Fob** and pick the device. Long-press the round screen if it is not advertising.
4. Leave the session tab open while using BLE. The same page shows device info, sleep settings, and firmware install.

The helper reads the fob firmware over BLE and compares it with the latest GitHub release. If a newer firmware is available, the toolbar icon shows a yellow exclamation mark. The session page lists published GitHub releases and can install the selected image:

- **Install over BLE** after the helper is connected. Needs firmware 1.2.0 or newer on the fob.
- **Install over USB** while the fob is running. Chrome asks for the Meet Fob CDC port. Needs firmware 1.2.0 or newer.
- **Flash BOOT mode** writes the merged `meet-fob-full.bin`. Power the fob off, hold the bottom **BOOT** button, power it on, then pick the download port. Use this for 1.1.0 devices, partition-table changes, and recovery.

Flash is blocked during a Meet call. After a 1.1.0 fob is BOOT-flashed to 1.2.0 or newer, later updates can use BLE or running USB.

Linux Chrome still treats Web Bluetooth as experimental. Enable `chrome://flags/#enable-experimental-web-platform-features`.

## Linux USB

```bash
make linux-udev
sudo cp linux/99-meet-fob.rules /etc/udev/rules.d/
sudo udevadm control --reload
sudo udevadm trigger
```

Then reconnect the fob so Chrome can open the HID device.

## Screens

Tap the disc to mute or unmute. The first screen also has camera and reaction buttons with icons. Content stays inside the 66 px round margin. Swipe left for camera, then swipe left again for reactions. Swipe right to go back.

- LIVE: green, microphone on
- MUTED: red, microphone off
- WAIT: dim, no Meet link
- PAIRING: blue, helper connecting
- USB icon: bright when the cable is mounted
- Bluetooth icon: bright when the Chrome helper is connected
- CAMERA: tap the disc to turn the camera on or off
- REACT: Meet’s standard reaction emoji: 💖 👍 🎉 👏 😂 😮 😢 🤔 👎

Camera and reactions need the Chrome helper. USB Call control stays mute-only.

Hold the disc to enter pairing when USB Meet is not in a call.

## Sleep

Idle sleep runs during a call and while waiting. Defaults: dim at 15 s, screen off at 30 s, deep sleep at 120 s. A tap or the top **PWR** button wakes dim and screen-off. Deep sleep wakes only with **PWR**; Bluetooth and USB drop until the fob boots again.

The helper session page shows firmware, battery, USB/charging, and the current sleep stage. Sleep enable and the three timeouts are saved on the fob over BLE.

## License

Meet Fob application code is MIT. Board support under `firmware/components/` keeps the upstream Waveshare / Apache licenses shipped with those files.
