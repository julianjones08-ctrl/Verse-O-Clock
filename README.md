# Verse O’ Clock — e‑Paper Bible Verse Clock (ESP32)

[![Build](https://github.com/kingbutter/Verse-O-Clock/actions/workflows/build-release.yml/badge.svg)](https://github.com/kingbutter/Verse-O-Clock/actions/workflows/build-release.yml)
[![Latest Release](https://img.shields.io/github/v/release/kingbutter/Verse-O-Clock?label=release)](https://github.com/kingbutter/Verse-O-Clock/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

A beautiful, ultra‑low‑power Bible verse display that shows **real KJV verses** matching the current time (e.g., John 3:16 at 03:16). Features captive Wi‑Fi/timezone setup, NTP auto‑sync, over‑the‑air updates from GitHub Releases, and full offline Bible storage.

Runs on the **Seeed XIAO 7.5″ ePaper Panel (ESP32‑C3)** and the **Seeed reTerminal E1001 / E1002 (ESP32‑S3)**.

---

## Features

- **Time‑Matched Verses** – Displays a real KJV verse corresponding to the hour:minute (e.g., 04:13 → Philippians 4:13)
- **Famous Overrides** – Iconic verses at special times (John 3:16, Jeremiah 29:11, etc.)
- **Captive Portal Setup** – First boot opens a setup Wi‑Fi AP for SSID, password, timezone, and preferences
- **Accurate Timekeeping** – NTP sync on startup with periodic drift correction
- **e‑Paper Optimized** – 800×480 displays, refreshes only when needed
- **OTA Updates** – Device‑driven firmware updates from GitHub Releases, safe to run from a phone
- **Offline Bible** – Entire KJV stored locally in LittleFS using compressed binary files; downloaded automatically on first Wi‑Fi connect
- **Offline Mode** – Run with a manually set clock and no Wi‑Fi at all

---

## Supported Devices

| Device | `DEVICE_ID` | MCU | Display | Flash | Status |
| --- | --- | --- | --- | --- | --- |
| [Seeed XIAO 7.5″ ePaper Panel](https://www.seeedstudio.com/XIAO-7-5-ePaper-Panel-p-6416.html) | `xiao_esp32c3_7p5` | ESP32‑C3 | 7.5″ B&W (GDEY075T7) | 4 MB | ✅ Supported — original reference device |
| [Seeed reTerminal E1001](https://wiki.seeedstudio.com/getting_started_with_reterminal_e1001/) | `reterminal_e1001` | ESP32‑S3R8 | 7.5″ B&W (GDEY075T7) | 8 MB used | ✅ Supported — OTA verified on hardware |
| Seeed reTerminal E1002 | `reterminal_e1002` | ESP32‑S3R8 | 7.3″ Spectra 6 color (GDEP073E01) | 8 MB used | 🧪 Builds in CI; not yet tested on hardware |

All devices are all‑in‑one units: **no wiring required**.

> 💡 **Want to add your device?** See [Contributing](#contributing). New devices are very welcome.

<details>
<summary>Wiring for a bare XIAO ESP32‑C3 + separate 7.5″ panel (SPI)</summary>

| e‑Paper | XIAO GPIO |
| ------- | --------- |
| VCC     | 3.3V      |
| GND     | GND       |
| CS      | 2         |
| DC      | 1         |
| RST     | 3         |
| BUSY    | 0         |
| CLK     | 8         |
| DIN     | 6         |

</details>

---

## Quick Start: Flash a Release (no toolchain needed)

Every release publishes a ready‑to‑flash factory image per device: `<DEVICE_ID>_full_flash.bin`. It contains everything (bootloader, partition table, firmware, and the full KJV verse data), so an erase + one flash gives you a factory‑fresh device.

1. Download `<DEVICE_ID>_full_flash.bin` from the [latest release](https://github.com/kingbutter/Verse-O-Clock/releases/latest).
2. Plug the device in over USB‑C (reTerminal: power switch **ON**).
3. Open the [Espressif web flasher](https://espressif.github.io/esptool-js/) in Chrome or Edge, click **Connect**, and pick the serial port.
4. Click **Erase Flash** and wait for it to finish.
5. Add the `.bin` file at address **`0x0`**.
   > ⚠️ The tool defaults to `0x1000`. That's the address for the original ESP32 only. **The ESP32‑C3 and ESP32‑S3 need `0x0`.** Flashing at `0x1000` leaves the old bootloader in place and the device crash‑loops.
6. Click **Program**, then **power‑cycle** the device (S3 boards can stay in download mode until power is removed).

Then follow [First Boot & Setup](#first-boot--setup). The verse data is already on the device, so it works even before it joins Wi‑Fi.

> 📦 **Shipping or gifting a device?** Erase + flash `_full_flash.bin`, power‑cycle once to confirm the **VerseOClock** setup screen, then switch it off **without** connecting to it. The e‑paper keeps showing the setup instructions while unpowered.

If the device won't connect to the flasher, hold **BOOT** while plugging in USB, then try again.

---

## First Boot & Setup

1. Power on the device
2. A Wi‑Fi AP named **VerseOClock** appears
3. Connect and open `192.168.4.1`
4. Configure:
   - Wi‑Fi
   - Timezone
   - Location (for weather)
   - Units (°F / °C)
   - Clock format
5. Save → device reboots, syncs time, and downloads verse data if it's missing

Once connected to your network, the settings page is at the device's IP address (shown on the setup page and in the serial log).

---

## OTA Updates (HTTP / GitHub Releases)

Verse O’Clock updates itself from GitHub Releases. No API token or update server is required.

How it works:

- The device queries `releases/latest` on this repo and looks for the asset `<DEVICE_ID>_firmware.bin`.
- If the release tag differs from the running `FW_VERSION`, it streams that file into the spare OTA app slot, verifies it, switches slots, and reboots.
- The update is **device‑driven**: the browser only polls `/ota_status`, so a phone can lock, sleep, or lose Wi‑Fi mid‑update without breaking anything.
- If an update fails, the device keeps running the current firmware.

### Triggering an update

1. Open the device's settings page.
2. In the **Firmware** section, click **Check for update**.
3. If an update is available, click **Apply update**. The device downloads it, reboots, and the page settles on **Up to date (vX.Y.Z)**.

Wi‑Fi settings, timezone, and verse data are preserved. Only the firmware is replaced.

> OTA is disabled while **Offline mode** is enabled.

---

## Building From Source (Arduino IDE)

### Software Prerequisites

- Arduino IDE **v2.x**
- ESP32 board package **3.3.9** (the version CI is pinned to) via Boards Manager URL:
  ```
  https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
  ```

### Required Libraries

- `GxEPD2` (Jean‑Marc Zingg)
- `Adafruit GFX Library`
- `WiFiManager` (tzapu)
- `Unishox` — install from [siara-cc/Unishox_Arduino_lib](https://github.com/siara-cc/Unishox_Arduino_lib) (Sketch → Include Library → Add .ZIP Library)
- `HTTPClient`, `LittleFS`, `Update` (included with the ESP32 core)

### Board Settings

Open `devices/<DEVICE_ID>/<DEVICE_ID>.ino`. The sketch folder's `partitions.csv` overrides the IDE's partition menu automatically.

| Setting | XIAO ESP32‑C3 panel | reTerminal E1001 / E1002 |
| --- | --- | --- |
| **Board** | `XIAO_ESP32C3` | `XIAO_ESP32S3` |
| **Flash Size** | 4MB | 8MB |
| **Flash Mode** | default | QIO 80MHz |
| **PSRAM** | n/a | **OPI PSRAM** |
| **Partition Scheme** | any (sketch `partitions.csv` wins) | any (sketch `partitions.csv` wins) |

> ⚠️ **reTerminal:** PSRAM must be **OPI PSRAM**. The ESP32‑S3R8 has octal PSRAM built in, and Seeed's Arduino guide calls for this setting.

Select the port and **Upload** (`Ctrl/Cmd + U`). Open the Serial Monitor at **115200 baud** to watch it boot.

### Verse Data (optional)

You don't need to build or upload verse data by hand. If `/toc.bin`, `/entries.bin`, or `/texts.bin` are missing from LittleFS, the device downloads them from [Verse-O-Clock-Content](https://github.com/kingbutter/Verse-O-Clock-Content) after it joins Wi‑Fi.

To pre‑load data (for example, a device that will run in Offline mode), generate it and upload it as LittleFS:

```bash
cd devices/<DEVICE_ID>
pip install -r ../../helpers/requirements.txt
python ../../helpers/build_verses_unishox.py   # writes data/*.bin
```

Then use the **ESP32 LittleFS Data Upload** plugin, or flash the `<DEVICE_ID>_littlefs.bin` release asset at the `littlefs` offset in the [Flash Layout](#flash-layout) table (`0x310000` on the XIAO, `0x610000` on the reTerminal).

---

## Flash Layout

Each device folder ships its own `partitions.csv` with two OTA app slots plus LittleFS:

| Partition | XIAO ESP32‑C3 (4 MB) | reTerminal (8 MB) |
| --- | --- | --- |
| `nvs` | `0x9000` · 20 KB | `0x9000` · 20 KB |
| `otadata` | `0xE000` · 8 KB | `0xE000` · 8 KB |
| `app0` (ota_0) | `0x10000` · 1.5 MB | `0x10000` · 3 MB |
| `app1` (ota_1) | `0x190000` · 1.5 MB | `0x310000` · 3 MB |
| `littlefs` | `0x310000` · 896 KB | `0x610000` · 1.9 MB |
| `coredump` | `0x3F0000` · 64 KB | `0x7F0000` · 64 KB |

---

## Repository Layout

```
Verse-O-Clock/
├─ common/
│  ├─ voc_shared.ino          # all app logic (display, Wi-Fi, web UI, OTA)
│  ├─ voc_shared.h
│  └─ qrcodegen.c / .h
├─ devices/
│  ├─ xiao_esp32c3_7p5/
│  ├─ reterminal_e1001/
│  └─ reterminal_e1002/
│     ├─ <DEVICE_ID>.ino       # pins, display driver, vocDeviceBegin()
│     ├─ partitions.csv
│     └─ verseoclock_version.h # DEVICE_ID + FW_VERSION
├─ helpers/
│  ├─ build_verses_unishox.py
│  └─ gen_ota_manifest.py
├─ releases/                   # release notes, one file per tag (required by CI)
├─ devices.json                # build matrix: board, options, partitions, driver
└─ .github/workflows/build-release.yml
```

Each device sketch is a thin stub: it defines its pins and display object, implements `vocDeviceBegin()`, and then includes `common/voc_shared.ino`.

---

## Releasing

CI builds every device in `devices.json` on each `v*` tag.

1. Add release notes at `releases/vX.Y.Z.md`. The first line becomes the release title. **CI fails without this file.**
2. Commit, then tag and push:
   ```bash
   git tag vX.Y.Z && git push origin vX.Y.Z
   ```
3. CI attaches three files per device:

   | Asset | Purpose |
   | --- | --- |
   | `<DEVICE_ID>_firmware.bin` | OTA app image. The device fetches this by name |
   | `<DEVICE_ID>_full_flash.bin` | Factory image (bootloader + partitions + app + verse data), flash at `0x0` after an erase |
   | `<DEVICE_ID>_littlefs.bin` | Verse data on its own, to restore it without touching the firmware or settings |

   Verse content is published separately to [Verse-O-Clock-Content](https://github.com/kingbutter/Verse-O-Clock-Content), which devices download from. Manual (non-tag) workflow runs still upload the full `dist/` as a build artifact for debugging.

Release builds set `FW_VERSION` from the tag. Local builds report `dev`, so any real release shows as an available update.

---

## Troubleshooting

- **Boot loop / `Guru Meditation` right after flashing** → you probably flashed at `0x1000`. Erase and flash `_full_flash.bin` at **`0x0`**.
- **reTerminal boot loop after building it yourself** → set **PSRAM: OPI PSRAM** and **Flash Size: 8MB**.
- **No `VerseOClock` Wi‑Fi after flashing** → power‑cycle the device; S3 boards can stay in download mode until power is removed.
- **OTA: "asset not found"** → the latest release has no `<DEVICE_ID>_firmware.bin`. Check the Actions run for that tag.
- **Black screen / no verses** → the device needs Wi‑Fi once to download verse data (or pre‑load LittleFS).
- **LittleFS FAIL** → wrong flash layout; reflash `_full_flash.bin`.
- **Wrong time** → check the timezone selection.

---

## Contributing

Contributions are **very welcome** 🙌. We'd love to see Verse O’Clock running on more devices.

- Other ESP32 variants (ESP32‑S3, ESP32‑C6, etc.)
- Different e‑Paper sizes/vendors
- Layout improvements, power optimizations, and battery‑first changes
- Additional Bible translations or verse selection strategies

### Adding a New Device

1. Copy an existing folder under `devices/` and rename the folder and `.ino` to your new `DEVICE_ID`.
2. Set `DEVICE_ID` in `verseoclock_version.h`. **OTA uses this to pick the firmware asset**, so it must be unique.
3. Adjust pins, the display driver, and `vocDeviceBegin()`.
4. Provide a `partitions.csv` with **two OTA app slots** (`ota_0`, `ota_1`) and a `littlefs` partition sized for your flash.
5. Add an entry to `devices.json`: `board`, any `board_options` (e.g. `{"PSRAM": "opi"}`), `partition_scheme`, and the display `driver_class`.
6. Push a branch and run the workflow manually (**Actions → Build & Release → Run workflow**) to confirm it builds.

If you're unsure where to start, open an issue and we'll help.

---

## License & Credits

- **License**: MIT
- **Bible Text**: King James Version (public domain)
- **Compression**: Unishox
- **Display Driver**: GxEPD2
