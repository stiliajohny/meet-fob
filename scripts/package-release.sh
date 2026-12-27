#!/usr/bin/env bash
# Pack firmware binaries, version.json, and the Chrome helper for a GitHub release.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(tr -d '[:space:]' < "${ROOT}/VERSION")"
BUILD="${ROOT}/firmware/build"
OUT="${ROOT}/dist/release"
TAG="v${VERSION}"

if [ ! -f "${BUILD}/esp32s3_meet_fob.bin" ]; then
    echo "Firmware binary missing. Run make build first." >&2
    exit 1
fi

rm -rf "${OUT}"
mkdir -p "${OUT}/firmware"

cp "${BUILD}/bootloader/bootloader.bin" "${OUT}/firmware/"
cp "${BUILD}/partition_table/partition-table.bin" "${OUT}/firmware/"
cp "${BUILD}/esp32s3_meet_fob.bin" "${OUT}/firmware/"
if [ ! -f "${BUILD}/ota_data_initial.bin" ]; then
    echo "ota_data_initial.bin missing. OTA partition builds must produce it." >&2
    exit 1
fi
cp "${BUILD}/ota_data_initial.bin" "${OUT}/firmware/"
if [ -f "${BUILD}/flash_args" ]; then
    cp "${BUILD}/flash_args" "${OUT}/firmware/"
fi

if command -v esptool.py >/dev/null 2>&1; then
    ESPTOOL=(esptool.py)
    elif python3 -c "import esptool" >/dev/null 2>&1; then
    ESPTOOL=(python3 -m esptool)
else
    ESPTOOL=()
fi

if [ "${#ESPTOOL[@]}" -gt 0 ]; then
    "${ESPTOOL[@]}" --chip esp32s3 merge_bin \
    -o "${OUT}/firmware/meet-fob-full.bin" \
    --flash_mode qio \
    --flash_freq 80m \
    --flash_size 32MB \
    0x0 "${OUT}/firmware/bootloader.bin" \
    0x8000 "${OUT}/firmware/partition-table.bin" \
    0xf000 "${OUT}/firmware/ota_data_initial.bin" \
    0x20000 "${OUT}/firmware/esp32s3_meet_fob.bin"
fi

cat > "${OUT}/firmware/FLASH.txt" << EOF
Meet Fob firmware ${VERSION}

USB flash (device in download mode: power off, hold BOOT, power on):

  python -m esptool --chip esp32s3 -p PORT write_flash \\
    0x0 bootloader.bin \\
    0x8000 partition-table.bin \\
    0xf000 ota_data_initial.bin \\
    0x20000 esp32s3_meet_fob.bin

Or, if meet-fob-full.bin is present:

  python -m esptool --chip esp32s3 -p PORT write_flash 0x0 meet-fob-full.bin
EOF

cat > "${OUT}/version.json" << EOF
{
  "firmware": "${VERSION}",
  "tag": "${TAG}",
  "helper": "${VERSION}"
}
EOF

cp "${ROOT}/extension/dist/meet-fob-helper.zip" "${OUT}/meet-fob-helper.zip"
cp "${OUT}/version.json" "${OUT}/firmware/version.json"

(
    cd "${OUT}/firmware"
    zip -qr "${OUT}/meet-fob-firmware-${VERSION}.zip" .
)

echo "Packed release artifacts in ${OUT}"
