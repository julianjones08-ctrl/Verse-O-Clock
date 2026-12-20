#!/usr/bin/env bash
# Build a device's firmware on this computer, the same way the release
# workflow does (same core and libraries), without pushing anything.
#
#   helpers/build_local.sh [DEVICE_ID] [VERSION]
#
#   DEVICE_ID  defaults to xiao_esp32c3_7p5
#   VERSION    what the firmware reports as its version; defaults to "dev"
#
# The first run downloads arduino-cli, the ESP32 core and the libraries into
# .tools/ in this repo (about 7 GB, mostly the ESP32 core's compilers). Delete
# .tools/ to get the space back. The firmware lands in dist/<DEVICE_ID>_local.bin
# and can be written to a clock with:
#
#   helpers/flash_usb.sh <DEVICE_ID> <PORT> dist/<DEVICE_ID>_local.bin
set -euo pipefail

DEVICE_ID="${1:-xiao_esp32c3_7p5}"
VERSION="${2:-dev}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$ROOT/.tools"
export ARDUINO_DIRECTORIES_DATA="$T/data"
export ARDUINO_DIRECTORIES_DOWNLOADS="$T/staging"
export ARDUINO_DIRECTORIES_USER="$T/user"
export ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS="https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json"
export ARDUINO_LIBRARY_ENABLE_UNSAFE_INSTALL=true
export PATH="$T/bin:$PATH"

CORE_VERSION="3.3.9"   # keep in step with .github/workflows/build-release.yml

if ! command -v arduino-cli >/dev/null 2>&1; then
  echo "Getting arduino-cli..."
  mkdir -p "$T/bin"
  case "$(uname -s)-$(uname -m)" in
    Darwin-arm64)  PKG="macOS_ARM64" ;;
    Darwin-x86_64) PKG="macOS_64bit" ;;
    Linux-x86_64)  PKG="Linux_64bit" ;;
    Linux-aarch64) PKG="Linux_ARM64" ;;
    *) echo "Install arduino-cli yourself and put it on PATH: https://arduino.github.io/arduino-cli/"; exit 1 ;;
  esac
  curl -fsSL "https://downloads.arduino.cc/arduino-cli/arduino-cli_latest_${PKG}.tar.gz" | tar -xz -C "$T/bin" arduino-cli
fi

if ! arduino-cli core list 2>/dev/null | grep -q "^esp32:esp32 *${CORE_VERSION}"; then
  echo "Installing the ESP32 core ${CORE_VERSION} (large download)..."
  arduino-cli core update-index
  arduino-cli core install "esp32:esp32@${CORE_VERSION}"
fi

if [ ! -d "$T/user/libraries/GxEPD2" ] || [ ! -d "$T/user/libraries/Unishox" ]; then
  echo "Installing libraries..."
  arduino-cli lib update-index
  arduino-cli lib install "WiFiManager" "GxEPD2" "Adafruit GFX Library"
  arduino-cli lib install --git-url https://github.com/siara-cc/Unishox_Arduino_lib.git
fi

# Board and options come from devices.json, as in the release workflow.
read -r FQBN BUSY_PATCH DRIVER BUSY_LEVEL < <(python3 - "$ROOT/devices.json" "$DEVICE_ID" <<'PY'
import json, sys
cfg = json.load(open(sys.argv[1]))
for d in cfg["devices"]:
    if d["id"] == sys.argv[2]:
        opts = dict(d.get("board_options") or {})
        if d.get("partition_scheme"):
            opts["PartitionScheme"] = d["partition_scheme"]
        fqbn = d["board"] + (":" + ",".join(f"{k}={v}" for k, v in opts.items()) if opts else "")
        disp = d.get("display") or {}
        print(fqbn, "1" if disp.get("busy_polarity_patch") else "0",
              disp.get("driver_class", "-"), (disp.get("busy_level") or "HIGH").upper())
        break
else:
    sys.exit(f"unknown device {sys.argv[2]}")
PY
)

# The release workflow rewrites the display driver's BUSY level for devices
# that ask for it. Do the same here, and put the library back afterwards.
DRIVER_CPP="$(find "$T/user/libraries/GxEPD2/src" -name "${DRIVER}.cpp" | head -1)"
restore() { [ -f "${DRIVER_CPP}.orig" ] && mv "${DRIVER_CPP}.orig" "$DRIVER_CPP"; return 0; }
trap restore EXIT
if [ "$BUSY_PATCH" = "1" ] && [ -n "$DRIVER_CPP" ]; then
  cp "$DRIVER_CPP" "${DRIVER_CPP}.orig"
  python3 - "$DRIVER_CPP" "$BUSY_LEVEL" <<'PY'
import re, sys
p, want = sys.argv[1], sys.argv[2]
s = open(p).read()
s, n = re.subn(r"(GxEPD2_EPD\(\s*cs\s*,\s*dc\s*,\s*rst\s*,\s*busy\s*,\s*)(HIGH|LOW)(\s*,)", r"\g<1>" + want + r"\3", s, count=1)
assert n == 1, "BUSY level not found in the driver"
open(p, "w").write(s)
PY
fi

SKETCH="$ROOT/devices/$DEVICE_ID"
BUILD="$T/build/$DEVICE_ID"
arduino-cli compile \
  --fqbn "$FQBN" \
  --build-path "$BUILD" \
  --build-property "compiler.cpp.extra_flags=-DFW_VERSION=\"${VERSION}\"" \
  "$SKETCH"

mkdir -p "$ROOT/dist"
cp "$BUILD/$DEVICE_ID.ino.bin" "$ROOT/dist/${DEVICE_ID}_local.bin"
echo "Built dist/${DEVICE_ID}_local.bin  (version ${VERSION})"
