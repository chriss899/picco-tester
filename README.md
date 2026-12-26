# Picco Hardware Tester (`picco-tester`)

Standalone bare-metal hardware diagnostic and verification firmware for the **Onyx Boox Picco (BOOX Tiles)** e-reader (ESP32-S3, 16 MB Flash, 8 MB Octal PSRAM).

---

## ⚠️ CRITICAL: Low-Level Flashing Only (`0xE0000`)

> **DO NOT use `pio run -t upload`!**  
> Standard PlatformIO upload overwrites the factory bootloader (`0x0`), partition table (`0x8000`), and `otadata` (`0xD000`), which breaks the Onyx Boox dual-boot partition layout (where `otadata` resides at `0x15000` and custom firmware runs from `ota_1` at `0xE0000`).

### How to Build & Flash Safely
1. **Build only** (do not upload via PlatformIO):
   ```bash
   pio run
   ```
2. **Flash low-level strictly to `0xE0000`** using `esptool` (leaves `0x0`, `0x8000`, `0xD000`, `0x10000` stock Boox OS, and `0x15000` completely untouched):
   ```bash
   ~/.platformio/penv/bin/python -m esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \
     write-flash 0xe0000 .pio/build/picco_tester/firmware.bin
   ```
3. **Open Serial Monitor**:
   ```bash
   pio device monitor --port /dev/ttyACM0
   ```

---

## Hardware Specification & Verified Pinout

| Subsystem | Signal | GPIO | Notes |
| :--- | :--- | :---: | :--- |
| **Power** | `POWER_LATCH` | **4** | `HIGH` = hold power, `LOW` = hard power off |
| **Power** | `PERIPH_EN` | **0** | `LOW` = enable peripherals (SD, touch), `HIGH` = cut power in Deep Sleep |
| **Battery** | `BAT_ADC` | **1** | Li-Po 4.20V voltage divider (`~1.977x`, `ADC_11db`) |
| **Buttons** | `POWER` | **2** | Active `LOW` (pull-up), supports `EXT0` Deep Sleep wakeup |
| **Buttons** | `CONFIRM` | **5** | Active `LOW` (pull-up) |
| **Buttons** | `DOWN` | **9** | Active `LOW` (pull-up) |
| **Buttons** | `UP` | **21** | Active `LOW` (pull-up) |
| **Switch** | `SLIDE_SW` | **6** | Side slide switch, active `LOW` |
| **I²C Bus** | `SDA` / `SCL` | **7** / **8** | 400 kHz |
| **Touch** | `RST` / `INT` | **10** / **11** | Parade / Cypress **TMA525C** (`0x24`, `480x800`) |
| **E-Ink** | `BUSY` / `RST` / `DC` / `CS` | **15** / **16** / **17** / **18** | **SSD2677** controller (`SE0400NQW47`, `800x480` native, 48 KB 1-bit buffer) |
| **E-Ink** | `MOSI` / `SCLK` | **47** / **48** | 20 MHz SPI + 3-wire ID probe (`0x70`, `0x2E`) |
| **microSD** | `CD` | **38** | Card Detect, active `LOW` |
| **microSD** | `CLK` / `CMD` | **41** / **42** | 4-bit SDMMC |
| **microSD** | `D0`..`D3` | **40, 39, 44, 43** | 4-bit SDMMC data lines |

---

## Verified I²C Devices (`GPIO 7 / 8`)

* **`0x24` — Parade / Cypress TMA525C**: Capacitive touch controller (PIP/HID protocol, switches from bootloader `0xFF` to App mode and wakes via `0x05 0x00 0x00 0x08`).
* **`0x38` — Dual-Channel Frontlight LED Driver**: Independent PWM + current control for Cool (`reg 0x03/0x05`) and Warm (`reg 0x04/0x06`) LED channels.
* **`0x49` — Awinic AW32001**: Li-Po 4.20V battery charger (`REG01` charge enable `CEB`, `REG05` watchdog disable, `REG08` USB `PG_STAT` & `CHG_STAT`).

---

## Controls & USB Serial CLI (`115200` baud)

### On-Device Buttons
* **`UP` (`GPIO21`)**: Cycle frontlight modes (`OFF` → `COOL 50%` → `WARM 50%` → `MAX 100%`)
* **`DOWN` (`GPIO9`)**: Toggle battery charging (`CEB` bit in `AW32001` `REG01`)
* **`CONFIRM` (`GPIO5`)**: Trigger full E-Ink waveform refresh (`FULL LUT`)
* **`POWER` (`GPIO2`)**: Short press = Deep Sleep (`EXT0` wake on `POWER`); Hold 3s = Hard power-off (`GPIO4 = LOW`)

### USB Serial Commands
* `h` — Show help
* `s` — Full I²C bus scan and `AW32001` register dump (`0x00..0x0B`)
* `l` — Cycle frontlight LED modes (`0x38`)
* `c` — Toggle battery charging (`CEB`)
* `f` — Trigger full E-Ink refresh
* `d` — Dump Flash / OTA app partitions
* `z` — Enter Deep Sleep
