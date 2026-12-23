# Burned: Surveillance Detector for Flipper Zero
A Momentum firmware counter-surveillance educational proof-of-concept.

![Burned Scanning Screenshot](burned_scan.png)

## BLUF
**Burned: Surveillance Detector** is a **listen-only** teaching tool designed for the Flipper Zero running Momentum firmware. It listens to the Bluetooth LE and 2.4 GHz Wi-Fi broadcasts around you and labels the ones that match public signatures using either custom ESP32 firmware (recommended) or Marauder (limited). The compiled FAP file is located in `/release/` and the Burner firmware is in `/esp32_companion/`.

#### Burner scans for...
| Category | Code | Evidence Used |
|---|---|---|
| Body-worn cameras (Axon, Digital Ally, WatchGuard, BodyWorn) | `BCAM` | Public BLE/Wi-Fi MAC prefixes (OUIs) |
| Camera smart/AI glasses (Ray-Ban/Oakley Meta, Snap Spectacles, Vuzix) | `GLAS` | BLE manufacturer company IDs, Meta service UUID |
| MDT/MDC and in-vehicle police networking (Cradlepoint, Sierra Wireless AirLink, Motorola Solutions...) | `MDT ` | OUIs, default router SSIDs |
| Drones | `DRON` | **ASTM F3411 Remote ID** (BLE + Wi-Fi beacon + NAN), DJI DroneID beacon IE, DJI/Parrot/Skydio OUIs |
| Hidden / IP cameras | `HCAM` | IP-camera vendor OUIs, cheap Wi-Fi-module OUIs, camera SSIDs (incl. *clients* on your Wi-Fi) |
| ALPR / fixed surveillance (Flock, Vigilant, ShotSpotter) | `ALPR` | OUIs, BLE names, SSIDs |

### Install
1. **ESP32**: with Marauder already installed, skip this step. For the Burned firmware on an **ESP32-WROOM** board, follow the
   *ESP32-WROOM quick start* in `esp32_companion/README.md`. That's the default preset, needs no rewiring from Marauder, and can be flashed from the Flipper. Other boards: flash `esp32_companion/burned_esp32/` with the Arduino IDE (Espressif esp32 core 3.x). See that folder's README for board settings and pin presets. You can also export the compiled `.bin` and flash it from the Flipper's **ESP Flasher** app.
2. **Flipper**: copy `burned.fap` to `SD:/apps/GPIO/ESP/` and keep that file name, because the Flipper derives the app's data folder (`apps_data/burned/`) from it. It's built for Momentum API 87.1 (mntm-012 and current dev). To rebuild:
   ```
   cd Momentum-Firmware
   ln -s /path/to/burned/flipper_app applications_user/burned
   ./fbt fap_burned          # or: ./fbt launch APPSRC=burned
   ```
3. Open **Apps → GPIO → ESP → Burned → Start scan**. No ESP32 yet? Turn on **Settings → Demo mode**. It plays a realistic scripted scene through the same code path. Be sure to select firmware version in settings!

### Use
* **Radio indicators**: the scan screen header shows `W` (Wi-Fi), `B` (Bluetooth) and `R` (drone Remote ID). A filled box means available, a struck-through letter means unavailable, `?` means still detecting, and a hollow box means turned off in Settings. Category boxes show `n/a` when nothing in that category can be detected with the radios you have (e.g. glasses without Bluetooth). A corner tick means partial coverage. Press **Right** (or Start menu → **Radio
  status**) for the full explanation.
* **Scan screen**: six category boxes light up with counts. The bottom line shows the strongest/highest-confidence detection with RSSI. Press **OK** for the list.
* **Detections → item**: category, confidence, the exact rule that matched, MAC, name/SSID, RSSI now/max, first/last seen. For drones it also shows the Remote ID serial plus the drone and operator position. That information is broadcast publicly by design.
* **Settings**: UART, 5V power, scan mode (All/BLE/Wi-Fi), min RSSI, min confidence, alerts (vibrate/sound) and the alert threshold, expiry, **Safe mode** (redacts MACs and coordinates, which is useful on a projector), CSV logging, demo mode, and per-category toggles.
* **Signatures**: the rules live in `SD:/apps_data/burned/signatures.txt`. The shipped defaults live in `SD:/apps_assets/burned/signatures_default.txt`; the app copies them to the file above on first run. You or your students can edit the first file, then use **Reload from SD**. **Restore defaults** copies the shipped defaults over it again. The format is one rule per line, `CATEGORY|CONFIDENCE|TYPE|VALUE|LABEL`. For example:
  ```
  BODYCAM|HIGH|OUI|00:25:DF|Axon bodycam/Taser
  GLASSES|HIGH|CID|0x0D53|Luxottica (Ray-Ban Meta)
  DRONE|HIGH|IEOUI|26:37:12|DJI DroneID beacon
  HIDDENCAM|MED|SSID|hdwificam|HDWiFiCam AP
  ```
* **Hit log**: `SD:/apps_data/burned/hits.csv` always holds the **100 most recent hits**, oldest first. A hit is a device that was newly detected, or whose label was upgraded. Repeat sightings of the same device don't count; a device that disappears and comes back counts again. To view it, connect the Flipper and open **qFlipper → File manager** (or **lab.flipper.net → File manager**). Go to `SD Card/apps_data/burned/`, copy `hits.csv` to your computer, and open it in any spreadsheet. Columns: time, event, category, confidence, label, reason, source, mac, name, rssi, channel, lat, lon, backend. To empty it early: **Start menu → Hit log → Clear**. Turn on **Safe mode** before scanning if the log will be shared. Network names and device names can identify people's devices.
* **Session logs** (optional, off by default): `SD:/apps_data/burned/logs/pr_<time>.csv`, one file per scan with every event, including drone position updates.

Every detection shows **why** it matched (the rule) and a confidence level
(Low/Med/High). **A match is a clue, not proof.** Always remember, silence isn't proof of absence!

### ESP32 Setup
The Flipper Zero can't scan for BLE from apps and has no Wi-Fi, so an ESP32 does the listening and streams text lines to the Flipper over UART. IMPORTANT: Choose the ESP32 firmware in **Settings → Backend**:

* **Burned FW** (Burned firmware): the bundled companion sketch (`esp32_companion/`). It gives fuller detection and is strictly passive. Compatible with all categories (see below).
* **Marauder** (default): works with the stock ESP32 Marauder firmware already on many boards. No reflashing is needed. The app drives Marauder's own listening commands and reads its output. Not compatible with all categories (see below).
* **Demo**: no hardware at all.

BUG COMMENT: You may need to select Settings > Backend, BACK, then repeat to get the firmware names to show.

### Burner Companion ESP Firmware vs. Marauder
| | Burned firmware | Marauder |
|---|---|---|
| Smart glasses | BLE company IDs (incl. Snap) + service UUID | Marauder's built-in Meta/Luxottica filter (Med) |
| Body cams (Axon etc.) | BLE address prefix | only when the device has no BLE name (Marauder prints the name *instead of* the address) or by name |
| Drones | Remote ID + DJI DroneID IE + OUIs/SSIDs | Remote ID needs **Marauder v1.18+**. Older versions only get DJI/Parrot OUIs + SSIDs |
| Hidden cams / MDT / ALPR on Wi-Fi | APs + clients with RSSI | APs + clients (no RSSI for clients) |
| Flock | rules | Marauder's built-in Flock filter (High) |
| Radio behaviour | fully passive | Wi-Fi listen-only. **BLE scans are active**: Marauder sends BLE scan requests, the same thing a phone does when it looks for Bluetooth devices |

Momentum's ESP Flasher bundles Marauder **v1.14.3**. Update to the latest Marauder (v1.21.0 at the time of writing) to get drone Remote ID. The official Wi-Fi devboard (ESP32-S2) has no Bluetooth under either firmware. Close the Momentum **Marauder** app before starting Burned, because both use the same UART.

| Board | Wi-Fi | BLE | Notes |
|---|---|---|---|
| Official Flipper Wi-Fi Devboard (ESP32-S2) | ✓ | ✗ | Plug-and-play. No glasses/body-cam BLE detection. |
| ESP32 / ESP32-S3 / C3 / C5 / C6 board | ✓ | ✓ | **Recommended**: full detection. Wire to GPIO (below). |

Wiring (Flipper GPIO header → ESP32):

| Flipper pin | Signal | ESP32 |
|---|---|---|
| 13 (TX) | UART TX | RX |
| 14 (RX) | UART RX | TX |
| 1 (5V) or 9 (3V3) | power | 5V/VIN or 3V3 |
| 8 / 11 / 18 | GND | GND |

Pins 15/16 (LPUART) also work. Pick them in the app's Settings → UART, or leave it on **Auto**, which uses the ESP channel set in Momentum → Protocols → GPIO.

### Limitations
* **MAC randomization.** Phones and many wearables use random BLE addresses, so OUI rules only work on *public* addresses. Body cams and Tasers have historically used public ones. BLE **company IDs** can't be randomized, which is why they're used for glasses.
* **Vendor ≠ device.** A Meta company ID could also be a Quest headset. A Cradlepoint router could be on a city bus. A Hikvision OUI could be a doorbell. That's why confidence levels exist.
* **RSSI ≠ distance.** Walls, bodies and antennas change signal strength a lot.
* **Not everything transmits.** Wired, SD-card-only, cellular-only or switched-off devices are invisible. 5 GHz Wi-Fi is only covered by ESP32-C5 boards. OcuSync/O4 drone links aren't Wi-Fi.
* **Signatures age.** Vendors change chips and OUIs. Treat the default list as a starting point to verify in the field.

### Ethical Use
This tool only **listens** to public broadcasts. It never connects, deauths, spoofs or decodes private content. With the Burned firmware it transmits nothing at all. With Marauder, the only transmissions are the standard BLE scan requests Marauder's Bluetooth scan sends, which every phone sends when it looks for Bluetooth devices. No attack commands are ever sent: the app has a hard-coded allowlist. Laws on intercepting radio traffic differ by country. Passively receiving advertising/beacon frames is generally lawful, but check your local rules and organizational policies. Use it to understand your own environment. **Don't use it to follow, confront, expose or harass anyone.** That includes officers, drone pilots and people wearing glasses.

### License
Copyright (C) 2026 T. Corven.

Burned is free software: you can redistribute it and/or modify it under the terms of the **GNU General Public License, version 3 or (at your option) any later version** (`GPL-3.0-or-later`); see [`LICENSE`](LICENSE). It comes with no warranty.

* **Flipper app** (`flipper_app/`): GPL-3.0-or-later.
* **ESP32 companion firmware** (`esp32_companion/`): GPL-3.0-or-later **with an additional
  permission** to link with Espressif's precompiled Wi-Fi/Bluetooth libraries, so compiled `.bin` files can be shared. See [`esp32_companion/LICENSE-EXCEPTION.md`](esp32_companion/LICENSE-EXCEPTION.md).
* **Third-party data** (eye-spy, Apache-2.0; the IEEE OUI listing via flock-you, MIT) keeps its own license. See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and [`third_party/`](third_party/). The default signature file is therefore `GPL-3.0-or-later AND Apache-2.0`.

Every source file starts with an `SPDX-License-Identifier` line.

### Credits
Signature research builds on public work: Nearby Glasses (Y. Jeanrenaud) for glasses company IDs, RFParty / DEF CON 31 for the Axon OUI, eye-spy by SimeonOnSecurity (https://github.com/simeononsecurity/eye-spy, Apache-2.0) and flock-you for Flock/ALPR indicators, OpenDroneID / ASTM F3411 for Remote ID, and the IEEE OUI registry.

See **THIRD_PARTY_NOTICES.md** for licenses of the data, libraries and interfaces used.
