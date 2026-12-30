# Burned: Surveillance Detector — ESP32 companion firmware

Receive-only companion firmware for the Burned Flipper Zero app. The
ESP32 passively listens to Bluetooth LE adverts and 2.4 GHz Wi-Fi frames and
streams compact text lines over UART; the Flipper app classifies them.
A match is a clue, not proof.

## Receive-only statement

* BLE scanning is **passive** (`setActiveScan(false)`): no scan requests are sent.
* Wi-Fi runs in promiscuous **receive** mode only: no transmitted frames, no
  probe requests (`esp_wifi_scan_start` is never called), no connecting, no
  deauthentication, no injection.
* The only thing the ESP32 transmits is text on the UART wire to the Flipper.

## Supported boards

| Board | Wi-Fi | BLE | `config.h` preset |
|---|---|---|---|
| **ESP32-WROOM-32** boards (Flipper WROOM add-ons, DevKitC, DevKit V1) | yes | yes | `PR_BOARD_ESP32_WROOM` (**default**) |
| Flipper Zero Wi-Fi devboard (ESP32-S2) | yes | no (caps `W`) | `PR_BOARD_FLIPPER_DEVBOARD_S2` |
| ESP32-S3 DevKitC, XIAO ESP32-S3, C3 / C5 / C6 | yes | yes | `PR_BOARD_CUSTOM` + pins |

Edit `config.h` (see its comments for presets).

## ESP32-WROOM quick start (default preset)

`config.h` ships set up for ESP32-WROOM boards, so normally you change nothing.

**Wiring.** The firmware talks on **UART0 (GPIO1 TX / GPIO3 RX)**, the same pins ESP32
Marauder uses. A WROOM board that already works with Marauder on your Flipper needs
**no rewiring**. On a bare DevKit: Flipper pin 13 → GPIO3 (RX0), pin 14 ← GPIO1 (TX0),
pin 8 or 11 → GND, pin 1 (5V) → VIN. If your board is wired to GPIO16/17 instead,
uncomment `PR_WROOM_WIRED_UART2` in `config.h`.

**Build in the Arduino IDE**
1. Boards Manager: install **esp32 by Espressif Systems** (3.3.x or 4.0.x).
2. Tools → Board → esp32 → **ESP32 Dev Module**. If you pick another board, the build
   stops with an error from `config.h` that tells you what to change.
3. Tools → Partition Scheme → **Huge APP (3MB No OTA/1MB SPIFFS)**. Wi-Fi + Bluetooth
   together don't fit the default 1.2 MB app slot on a classic ESP32 ("Sketch too big").
   Leave Tools → **Core Debug Level** at **None** (the default). Debug logs would share UART0
   with the Flipper link. The Flipper drops corrupted lines by checksum, but you'd lose
   detections.
4. Then either:
   * **Upload over USB**: plug the board into the PC (disconnect it from the Flipper
     first; UART0 is shared with the USB chip) and click Upload; or
   * **Flash from the Flipper**: Sketch → **Export Compiled Binary**. The IDE writes a
     `build/esp32.esp32.esp32/` folder next to the sketch. Copy these to the Flipper SD card
     (e.g. `SD:/apps_data/esp_flasher/burned/`):

     | File | Offset |
     |---|---|
     | `burned_esp32.ino.bootloader.bin` | `0x1000` |
     | `burned_esp32.ino.partitions.bin` | `0x8000` |
     | `boot_app0.bin` (*) | `0xE000` |
     | `burned_esp32.ino.bin` | `0x10000` |

     (*) Momentum already has this file on the SD card:
     `SD:/apps_data/esp_flasher/assets/marauder/boot_app0.bin`. It's the standard Arduino
     boot_app0, so the same file works here.

     On the Flipper: **Apps → GPIO → ESP → ESP Flasher → Manual Flash**. Pick the four
     files (its default slots use exactly these offsets) and put the ESP32 in bootloader
     mode: hold **BOOT**, tap **RESET/EN**, release BOOT. (Boards that ESP Flasher lists as
     "WROOM (auto bootloader)" do this by themselves.) Then flash.
5. Check it: in Burned, set **Settings → Backend → Burned FW** and start a scan.
   The header shows `W` and `B` as filled boxes, and **Radio status** shows the Burned firmware
   version (1.1.0) with Bluetooth Available. In a PC serial monitor at 115200 the first line
   is `$PR,HELLO,1.1.0,ESP32,WB*..`.

**Going back to Marauder**: ESP Flasher → **Quick Flash** → your WROOM type
("WROOM (auto bootloader)" or "Other ESP32-WROOM") → Marauder. That restores Marauder's own
partition table too. Then set Backend → Marauder in the app. You can keep one
board on each firmware and swap between them.


## Building the .bin files from the command line (arduino-cli)

Run these on your own computer (internet needed the first time):

```bash
# 1. Install arduino-cli (Windows: winget install ArduinoSA.CLI · macOS: brew install arduino-cli
#    · Linux: curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh | sh)

# 2. One-time: add Espressif's board package and install the ESP32 core
arduino-cli config init
arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.13

# 3. Build for ESP32-WROOM ("ESP32 Dev Module", Huge APP partitions, no debug logs)
cd burned/esp32_companion
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=huge_app,DebugLevel=none \
    --export-binaries burned_esp32
```

The files land in `burned_esp32/build/esp32.esp32.esp32/`:

| File | Use |
|---|---|
| `burned_esp32.ino.bootloader.bin` | ESP Flasher @ `0x1000` |
| `burned_esp32.ino.partitions.bin` | ESP Flasher @ `0x8000` |
| `boot_app0.bin` | ESP Flasher @ `0xE000` |
| `burned_esp32.ino.bin` | ESP Flasher @ `0x10000` |
| `burned_esp32.ino.merged.bin` | everything in one image, for flashing from a PC at `0x0` |

Flash straight over USB instead: `arduino-cli upload -p <port> --fqbn esp32:esp32:esp32:PartitionScheme=huge_app,DebugLevel=none burned_esp32`
(`<port>` = e.g. `COM5` or `/dev/ttyUSB0`; `arduino-cli board list` shows it). Or with the merged image:
`esptool --chip esp32 write-flash 0x0 burned_esp32.ino.merged.bin`.

Core 4.0.0 also works (`esp32:esp32@4.0.0`). The sketch supports both BLE APIs.

## Arduino IDE setup

1. Install the **esp32 by Espressif Systems** board package. Tested API
   targets: **core 3.3.x and 4.0.x**. The BLE library API differs between
   them; the sketch selects the right one with `ESP_ARDUINO_VERSION_MAJOR`
   (all BLE code is in the "BLE adapter" section of the `.ino`). The Wi-Fi
   promiscuous API (`esp_wifi.h`) is the same on both. No third-party libraries.
2. Open `burned_esp32.ino` (keep it in a folder with the same name).
3. Select your board and the matching `config.h` preset. On a classic ESP32 (WROOM),
   use Partition Scheme **Huge APP**. S3/C3/C6 boards with 4 MB+ flash usually fit the
   default scheme; if you see "Sketch too big", pick Huge APP there too.
4. Board settings for S3 / C3 / C6 boards with native USB:
   * **USB CDC On Boot: Enabled** makes `Serial` the USB port, so the header
     pins are NOT `Serial`; use `#define PR_USE_SERIAL1` and pins in `config.h`.
   * With USB CDC On Boot disabled, `Serial` is UART0 on the board's TX/RX pins
     (usable directly for the Flipper, but then no USB monitor).
5. Upload.

## Wiring to the Flipper Zero GPIO

Cross TX and RX. Use 3.3 V logic only.

| Flipper pin | Function | ESP32 |
|---|---|---|
| 13 | USART TX | ESP RX (`PR_UART_RX_PIN`) |
| 14 | USART RX | ESP TX (`PR_UART_TX_PIN`) |
| 15 / 16 | LPUART TX / RX (alternative, select in app Settings) | ESP RX / TX |
| 9 | 3V3 | 3V3 (small boards) |
| 1 | 5V | 5V / VIN (or enable "5V power" in app Settings) |
| 8, 11, 18 | GND | GND (any one) |

Do not power the board from two sources at once (USB and Flipper 5V) unless
your board has the protection diode for it.

## Flashing

* **Arduino IDE**: Upload over USB.
* **Flipper ESP Flasher app**: see the WROOM quick start above. On S3/C3 the
  bootloader goes at `0x0` instead of `0x1000`; ESP Flasher's chip setting handles it.

## Watching raw output on a PC (for teaching)

Connect the board over USB (use the UART that `config.h` selects - with
`Serial1` use a USB-serial adapter on those pins) at **115200 8N1** and open
any serial monitor. Lines look like:

```
$PR,HELLO,1.0.0,ESP32-S3,WB*6E
$PR,BLE,6A:11:22:33:44:55,-70,R,0D53,-,Ray-Ban*25
$PR,WAP,60:60:1F:AA:BB:CC,-55,6,TELLO-ABC123,263712*HH
```

You can type commands (checksum optional): `$PR,CMD,START,A`, `START,B`
(BLE only), `START,W` (Wi-Fi only), `$PR,CMD,STOP`, `$PR,CMD,PING`. Boot-ROM
text from the chip is ignored by the Flipper app. Protocol: `DESIGN.md` section 3.

## Tests (no ESP32 needed)

```
cd host_tests
make test          # unit tests with ASan/UBSan
./cross_check.sh   # formatter output parsed by the Flipper core parser
```
