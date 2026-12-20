# Verse O’ Clock — e‑Paper Bible Verse Clock (ESP32)

[![Build](https://github.com/julianjones08-ctrl/Verse-O-Clock/actions/workflows/build-release.yml/badge.svg)](https://github.com/julianjones08-ctrl/Verse-O-Clock/actions/workflows/build-release.yml)
[![Latest Release](https://img.shields.io/github/v/release/julianjones08-ctrl/Verse-O-Clock?label=release)](https://github.com/julianjones08-ctrl/Verse-O-Clock/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

A beautiful, ultra‑low‑power Bible verse display. This is the **Comfort & Hope** fork of [kingbutter/Verse-O-Clock](https://github.com/kingbutter/Verse-O-Clock): instead of the whole Bible, the clock shows only a hand‑picked collection of **KJV verses of comfort, strength, healing and hope**, chosen for someone walking through a hard illness. Where a verse's reference matches the time, it still appears at that minute (John 3:16 at 03:16, Philippians 4:13 at 04:13).

On the XIAO 7.5″ panel it runs by default in **Daily verse mode**: the date and one verse, changed once a day, with the device asleep the rest of the time so it can live on its battery. The original minute‑by‑minute clock is still there as a setting.

Everything else is upstream's work: captive Wi‑Fi/timezone setup, NTP auto‑sync, over‑the‑air updates from GitHub Releases, and offline verse storage.

> **What's different in this fork**
> - The verse list is a plain text file, [`content/verses.txt`](content/verses.txt). Read the whole collection in [`content/VERSES.md`](content/VERSES.md).
> - Edit that list and the clock picks up the change by itself within a day. See [Changing the verses](#changing-the-verses).
> - **Daily verse mode** for battery use: one verse a day, deep sleep in between. See [Daily verse mode and battery](#daily-verse-mode-and-battery).
> - The clock updates its firmware from this fork's releases, not upstream's.

Runs on the **Seeed XIAO 7.5″ ePaper Panel (ESP32‑C3)** and the **Seeed reTerminal E1001 / E1002 (ESP32‑S3)**.

---

## Features

- **A Curated Collection** – Several hundred KJV verses of comfort, strength, healing and hope, each read in full and checked to fit the screen
- **Time‑Matched Where It Can Be** – A listed verse whose chapter:verse equals the hour:minute shows at that minute (04:13 → Philippians 4:13); every other minute rotates evenly through the whole collection, never the same verse twice in a row
- **Daily Verse Mode** – The date and one verse in large type, changed at 3:00 AM; the chip and the panel are in deep sleep the rest of the day (XIAO 7.5″ panel)
- **Self‑Updating Verse List** – Edit one text file on GitHub; the clock fetches the new set on its own
- **Captive Portal Setup** – First boot opens a setup Wi‑Fi AP for SSID, password, timezone, and preferences
- **Accurate Timekeeping** – NTP sync on startup with periodic drift correction
- **e‑Paper Optimized** – 800×480 displays, refreshes only when needed
- **OTA Updates** – Device‑driven firmware updates from GitHub Releases, safe to run from a phone
- **Stored On The Device** – The verse set lives in LittleFS as compressed binary files, so the clock keeps working if the internet goes away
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

| e‑Paper | XIAO pin (GPIO) |
| ------- | --------------- |
| VCC     | 3.3V            |
| GND     | GND             |
| RST     | D0 (GPIO2)      |
| CS      | D1 (GPIO3)      |
| BUSY    | D2 (GPIO4)      |
| DC      | D3 (GPIO5)      |
| CLK     | D8 (GPIO8)      |
| DIN     | D10 (GPIO10)    |

This is the wiring of Seeed's all‑in‑one panel and what the firmware uses. BUSY matters: without it the firmware cannot tell when a refresh has finished.

</details>

---

## Quick Start: Flash a Release (no toolchain needed)

Every release publishes a ready‑to‑flash factory image per device: `<DEVICE_ID>_full_flash.bin`. It contains everything (bootloader, partition table, firmware, and the verse collection), so an erase + one flash gives you a factory‑fresh device.

1. Download `<DEVICE_ID>_full_flash.bin` from the [latest release](https://github.com/julianjones08-ctrl/Verse-O-Clock/releases/latest).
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

## Daily Verse Mode and Battery

The XIAO 7.5″ panel has a 2000 mAh battery inside. A clock that redraws every minute has to keep its processor and Wi‑Fi on, and empties that battery in a day or two. Daily verse mode is built for the battery instead:

- At **3:00 AM** the device wakes, draws the date and that day's verse, switches the panel fully off, and goes back to deep sleep. Wi‑Fi stays off. Measured on the panel: **about 2.5 seconds awake**.
- Every few days (once a week by default) the same wake also joins Wi‑Fi to set its clock and pick up a changed verse list. Measured: **about 6.5 seconds awake**.
- e‑Paper holds its picture with no power, so the verse stays on screen all day.

Each date has its own verse. [`content/DAILY.md`](content/DAILY.md) is the calendar; [`content/daily_start.txt`](content/daily_start.txt) sets the start date and the verses that open the cycle.

**Reaching the settings page.** Asleep, the device is off the network. Press **Reset** (behind the stand) or switch the power off and on: it starts normally, shows `Settings: http://<ip>/` at the bottom of the screen, and stays awake for 5 minutes after the last time you used the page (30 minutes at most). The page has a **Sleep now** button, a picture of what the screen is showing, and a **Wake history**. Firmware updates are applied from this page too.

**Switching modes.** Settings → **How it runs** → Mode. *Clock* is the original minute‑by‑minute face and should stay plugged in.

**How long a charge lasts.** The firmware's own share is small: at the measured wake times, the daily refresh and a weekly check‑in together use well under 0.1 mAh a day. What decides battery life is what the hardware draws while asleep. Seeed quotes about 44 µA for the XIAO ESP32‑C3 in deep sleep (about 1 mAh a day), and "up to 3 months" for the whole panel when it wakes with Wi‑Fi four times a day. Nobody has measured this firmware's sleep current on the panel with a meter, so treat any figure as an estimate: at least Seeed's three months, plausibly a year or more. Charge it fully, note the date, and the wake history will tell you how it went.

There is no battery gauge on this board (the display uses every analog pin), so the firmware cannot show a charge level. Two things stand in for one:

- The date on screen. If it is not today's, the battery is flat (or the switch is off): plug in USB‑C.
- If the chip browns out, the next screen carries a line asking for the charger, and the device stays off Wi‑Fi for three days.

Charge with the power switch **on**; Seeed notes the battery does not charge with it off.

**What the firmware does for the battery**, for anyone changing it:

- The panel is put into its deep sleep after every refresh, and the chip checks on waking that it stayed there (BUSY is held low by a sleeping panel). RST and CS are held high through deep sleep.
- BUSY is read from the right pin (D2). Upstream reads D4, which is not connected on this panel, so it never waits for a refresh to end and its "power off" command is sent mid‑refresh and ignored. On USB power that only wastes a little current; on battery it would leave the panel's high‑voltage supply running while the chip slept.
- The chip's sleep clock runs off an RC oscillator (measured 0.9 % fast on the test panel, about 12 minutes a day). Each check‑in measures the drift; the rate is stored and used to correct the clock and the length of the following sleeps.
- A quiet wake is cut off after 150 seconds whatever it is doing. Three crash resets in a row put the device to sleep for six hours instead of restarting again. With saved Wi‑Fi that cannot be reached, it gives up after 10 minutes and tries again later rather than waiting in the setup portal.
- The first DNS lookup after joining Wi‑Fi is made before SNTP is started. In arduino‑esp32 3.3 the other order can trip an lwIP assertion and reset the chip.

Daily verse mode is offered on the XIAO panel only; it has not been tested on the reTerminals.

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

> In **Daily verse mode** the device is asleep most of the day: press **Reset** on the back first, then open the settings page.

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

You don't need to build or upload verse data by hand. The device compares the verse set it holds with [`content/manifest.json`](content/manifest.json) in this repo and downloads `toc.bin`, `entries.bin` and `texts.bin` from [`content/`](content) whenever they are missing or out of date.

To pre‑load data (for example, a device that will run in Offline mode), copy the built files into the sketch's `data/` folder and upload it as LittleFS:

```bash
mkdir -p devices/<DEVICE_ID>/data
cp content/toc.bin content/entries.bin content/texts.bin content/content.ver devices/<DEVICE_ID>/data/
```

Then use the **ESP32 LittleFS Data Upload** plugin, or flash the `<DEVICE_ID>_littlefs.bin` release asset at the `littlefs` offset in the [Flash Layout](#flash-layout) table (`0x310000` on the XIAO, `0x610000` on the reTerminal).

---

## Changing the Verses

The collection is one text file: [`content/verses.txt`](content/verses.txt). One verse per line, grouped under section titles:

```
## Strength for today
Isaiah 40:31
Philippians 4:13
```

**From a phone or browser:** open `content/verses.txt` on GitHub, tap the pencil, add or delete lines, and commit. A GitHub Action rebuilds the verse files and commits them a minute or two later. Each clock switches to the new set on its own: a clock in Clock mode checks once a day, one in Daily verse mode at its next Wi‑Fi check‑in (weekly by default). To switch right away, open the clock's settings page (in Daily verse mode, press **Reset** on the back first) and press **Check for new verses**.

**From a computer:**

```bash
pip install unishox2-py3
python helpers/build_curated.py            # rebuilds content/
python helpers/build_curated.py --review   # prints every verse with its on-screen line count
```

Things worth knowing:

- **Verses must fit the screen.** The builder wraps each verse with the display's own font metrics and refuses any that would take more than 5 lines on the clock face (or would not fit the Daily verse screen), so nothing is ever cut off mid‑sentence. If the Action fails after an edit, that (or a mistyped reference) is why; the clock keeps its previous set until the list is fixed.
- **A trailing `*`** (`John 3:16 *`) gives a verse first claim on its clock time when several verses share one (John 3:16 and Ephesians 3:16 both want 03:16). The starred verse gets the morning; the next one gets the afternoon.
- **Text comes from the public‑domain KJV** ([aruljohn/Bible-KJV](https://github.com/aruljohn/Bible-KJV)); you only list references.
- [`content/VERSES.md`](content/VERSES.md) is regenerated on every build so you can read the collection as it will appear.
- **Daily verse order.** [`content/daily_start.txt`](content/daily_start.txt) holds the start date and the verses that open the daily cycle; every other verse follows automatically with the themes mixed. [`content/DAILY.md`](content/DAILY.md) is the resulting date‑by‑date calendar. Adding or removing a verse shifts the dates after it.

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
│  ├─ voc_daily.ino           # Daily verse mode: one verse a day, deep sleep in between
│  ├─ voc_shared.h
│  └─ qrcodegen.c / .h
├─ devices/
│  ├─ xiao_esp32c3_7p5/
│  ├─ reterminal_e1001/
│  └─ reterminal_e1002/
│     ├─ <DEVICE_ID>.ino       # pins, display driver, vocDeviceBegin()
│     ├─ partitions.csv
│     └─ verseoclock_version.h # DEVICE_ID + FW_VERSION
├─ content/
│  ├─ verses.txt              # the verse list: edit this
│  ├─ VERSES.md               # the collection as readable text (generated)
│  ├─ daily_start.txt         # Daily verse mode: start date + opening verses
│  ├─ DAILY.md                # the date-by-date calendar (generated)
│  ├─ toc.bin / entries.bin / texts.bin / daily.bin   # what the clock downloads (generated)
│  └─ manifest.json / content.ver         # version the clock compares against (generated)
├─ helpers/
│  ├─ build_curated.py        # verses.txt -> content/
│  ├─ build_local.sh          # compile a device's firmware on your own computer
│  ├─ flash_usb.sh            # write firmware over USB, keeping Wi-Fi and settings
│  ├─ build_verses_unishox.py # upstream's whole-Bible builder (not used by this fork)
│  └─ gen_ota_manifest.py
├─ releases/                   # release notes, one file per tag (required by CI)
├─ devices.json                # build matrix: board, options, partitions, driver
└─ .github/workflows/
   ├─ build-release.yml        # firmware, on each v* tag
   └─ build-content.yml        # verse files, whenever verses.txt changes
```

Each device sketch is a thin stub: it defines its pins and display object, implements `vocDeviceBegin()` (and the two deep‑sleep hooks, which may be empty), and then includes `common/voc_shared.ino`.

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

   Verse content is not tied to releases: devices download it from this repo's `content/` folder on `main` (see [Changing the Verses](#changing-the-verses)). Manual (non-tag) workflow runs still upload the full `dist/` as a build artifact for debugging.

Release builds set `FW_VERSION` from the tag. Local builds report `dev`, so any real release shows as an available update.

---

## Troubleshooting

- **Boot loop / `Guru Meditation` right after flashing** → you probably flashed at `0x1000`. Erase and flash `_full_flash.bin` at **`0x0`**.
- **reTerminal boot loop after building it yourself** → set **PSRAM: OPI PSRAM** and **Flash Size: 8MB**.
- **No `VerseOClock` Wi‑Fi after flashing** → power‑cycle the device; S3 boards can stay in download mode until power is removed.
- **OTA: "asset not found"** → the latest release has no `<DEVICE_ID>_firmware.bin`. Check the Actions run for that tag.
- **"Getting verses..." on screen** → the device is downloading the verse set; it needs working Wi‑Fi and retries every minute (or pre‑load LittleFS).
- **LittleFS FAIL** → wrong flash layout; reflash `_full_flash.bin`.
- **Wrong time** → check the timezone selection.
- **Settings page won't open / device not on the network (Daily verse mode)** → it is asleep. Press **Reset** behind the stand; the page is up for the next 5 minutes.
- **Yesterday's date still on screen (Daily verse mode)** → the battery is flat or the power switch is off. Plug in USB‑C with the switch on, then press **Reset**.
- **Can't flash over USB while it sleeps** → the USB port disappears in deep sleep. Press **Reset** first (or hold **Boot**, press **Reset**, release both for download mode).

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
- **Original project**: [kingbutter/Verse-O-Clock](https://github.com/kingbutter/Verse-O-Clock). The hardware support, display code, setup portal and OTA are all upstream's
- **Bible Text**: King James Version (public domain)
- **Compression**: Unishox
- **Display Driver**: GxEPD2
