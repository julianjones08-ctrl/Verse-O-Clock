#!/usr/bin/env bash
# Put this fork's firmware on a clock over USB, keeping its Wi-Fi and settings.
#
# A clock running upstream firmware only takes over-the-air updates from
# upstream's releases, so the first move onto this fork has to go over USB.
# After that it updates itself from this fork.
#
# Only the firmware is written. Wi-Fi credentials, timezone and the other
# settings (NVS) and the verse files (LittleFS) are left alone; on its first
# start the new firmware replaces the verse files with this fork's collection.
#
# Usage:
#   helpers/flash_usb.sh                      # XIAO ESP32-C3 panel, port auto-detected
#   helpers/flash_usb.sh reterminal_e1001     # another device
#   helpers/flash_usb.sh xiao_esp32c3_7p5 /dev/cu.usbmodem1101 path/to/firmware.bin
#
# Needs esptool:  pip install esptool
set -euo pipefail

DEVICE_ID="${1:-xiao_esp32c3_7p5}"
PORT="${2:-}"
FIRMWARE="${3:-}"

REPO="julianjones08-ctrl/Verse-O-Clock"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"

# Both partition layouts in this repo put these in the same place.
OTADATA_OFFSET=0xE000
OTADATA_SIZE=0x2000
APP0_OFFSET=0x10000

if [[ -x "$ROOT/.venv/bin/esptool.py" ]]; then
  ESPTOOL=("$ROOT/.venv/bin/esptool.py")
elif command -v esptool.py >/dev/null 2>&1; then
  ESPTOOL=(esptool.py)
elif command -v esptool >/dev/null 2>&1; then
  ESPTOOL=(esptool)
else
  ESPTOOL=(python3 -m esptool)
fi

if [[ -z "$PORT" ]]; then
  shopt -s nullglob
  ports=(/dev/cu.usbmodem* /dev/cu.usbserial* /dev/cu.wchusbserial* /dev/ttyACM* /dev/ttyUSB*)
  shopt -u nullglob
  if (( ${#ports[@]} == 0 )); then
    echo "No USB serial device found. Plug the clock in with a USB-C data cable" >&2
    echo "(reTerminal: power switch ON). If it still doesn't show up, hold BOOT while plugging in." >&2
    exit 1
  fi
  if (( ${#ports[@]} > 1 )); then
    echo "More than one USB serial device found; pass the port as the second argument:" >&2
    printf '  %s\n' "${ports[@]}" >&2
    exit 1
  fi
  PORT="${ports[0]}"
fi

if [[ -z "$FIRMWARE" ]]; then
  FIRMWARE="$(mktemp -t voc_firmware).bin"
  trap 'rm -f "$FIRMWARE"' EXIT
  echo "Downloading the latest ${DEVICE_ID} firmware from ${REPO} ..."
  curl -fsSL -o "$FIRMWARE" "https://github.com/${REPO}/releases/latest/download/${DEVICE_ID}_firmware.bin"
fi

echo "Port:     $PORT"
echo "Firmware: $FIRMWARE ($(wc -c < "$FIRMWARE" | tr -d ' ') bytes)"

# Forget which update slot was active, so the bootloader starts the first one,
# then write the firmware there.
"${ESPTOOL[@]}" --port "$PORT" --after no_reset erase_region "$OTADATA_OFFSET" "$OTADATA_SIZE"
"${ESPTOOL[@]}" --port "$PORT" write_flash "$APP0_OFFSET" "$FIRMWARE"

echo
echo "Done. The clock restarts, rejoins Wi-Fi and fetches the verse collection."
echo "If the screen doesn't change within a minute, unplug it and plug it back in."
