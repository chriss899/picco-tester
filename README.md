# Picco Hardware Tester

Universal bare-metal hardware diagnostic firmware for **Onyx Boox Picco (BOOX Tiles)** e-readers (`ESP32-S3`, 16 MB Flash, 8 MB Octal PSRAM).

## Features

* **Live E-Ink & USB Telemetry**: Displays real-time hardware status directly on the E-Ink screen (2.5s auto-refresh via Fast LUT) and streams non-blocking `[STAT]` logs over USB Serial (`115200` baud).
* **Full I²C & Charger Diagnostics**: Scans `0x01..0x7E`, reads Li-Po 4.20V battery voltage (`GPIO1` ADC), monitors USB `PG_STAT` / `CHG_STAT`, and dumps raw registers (`0x00..0x0B`).
* **Interactive Hardware Testing**: Tests dual-channel frontlight LEDs (`0x38` Cool/Warm), toggles battery charging (`CEB`), verifies 4-bit microSD capacity & 8 MB PSRAM, tracks live touchscreen coordinates with a crosshair, and tests Deep Sleep / hard power-off.

## Warning: Low-Level Flashing Only (`0xE0000`)

Do **not** run `pio run -t upload` with a default PlatformIO partition layout. Always flash strictly to **`0xE0000`** (`ota_1` slot) to keep the factory bootloader (`0x0`), partition table (`0x8000`), `otadata` (`0x15000`), and stock Boox OS (`0x10000`) intact:

```bash
pio run
python -m esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write-flash 0xe0000 .pio/build/picco_tester/firmware.bin
```

## Universal Auto-Detection

* **E-Ink Displays**: Probes 3-wire SPI (`0x70` / `0x2E`) and automatically drives `SE0400NQW47` (`SSD2677`) as well as `YRD0426`, `DEPG0397`, and `OPM040B3` (`SSD1677`).
* **Chargers**: Automatically detects `AW32001` (`0x49`) or `SGM41562` (`0x03`) on I2C.
* **Touch & Frontlight**: Initializes `TMA525C` (`0x24`) and the dual-channel LED driver (`0x38`).

## Pinout Overview

* **Power & Battery**: Latch `GPIO4`, Peripherals `GPIO0`, Battery ADC `GPIO1`.
* **Buttons & Switch**: Power `GPIO2`, Confirm `GPIO5`, Down `GPIO9`, Up `GPIO21`, Slide `GPIO6`.
* **I2C & Touch**: SDA `GPIO7`, SCL `GPIO8`, Touch RST `GPIO10`, Touch INT `GPIO11`.
* **Display (SPI)**: BUSY `GPIO15`, RST `GPIO16`, DC `GPIO17`, CS `GPIO18`, MOSI `GPIO47`, SCLK `GPIO48`.
* **microSD (4-bit SDMMC)**: CD `GPIO38`, CLK `GPIO41`, CMD `GPIO42`, D0..D3 `GPIO40, 39, 44, 43`.

## Controls & USB Serial CLI (`115200` baud)

### On-Device Buttons

* **`UP` (`GPIO21`)**: Cycle frontlight LED modes (`OFF` → `COOL 50%` → `WARM 50%` → `MAX 100%`).
* **`DOWN` (`GPIO9`)**: Toggle battery charging enable (`CEB` / `CHG_CONFIG` on `AW32001` or `SGM41562`).
* **`CONFIRM` (`GPIO5`)**: Trigger a full E-Ink waveform refresh (`FULL LUT`) to clear ghosting.
* **`POWER` (`GPIO2`)**:
  * **Short press**: Cut peripheral rail (`GPIO0 = HIGH`) and enter **Deep Sleep** (wake with `POWER`).
  * **Hold 3 seconds**: Release `POWER_LATCH` (`GPIO4 = LOW`) for complete hardware power-off.
* **Touchscreen (`TMA525C`)**: Displays live `X, Y` coordinates and draws a crosshair at the last touch point.

### USB Serial Commands

Open a serial monitor at **`115200` baud** (`pio device monitor --port /dev/ttyACM0`) and send single-character commands followed by `Enter`:

* **`h`** — Show the help message with all available USB commands.
* **`s`** — Run a full I²C bus scan (`0x01..0x7E`) and dump all charger registers (`0x00..0x0B`).
* **`l`** — Cycle frontlight LED modes (`OFF` → `COOL 50%` → `WARM 50%` → `MAX 100%`).
* **`c`** — Toggle battery charging on or off.
* **`f`** — Force a full E-Ink screen refresh.
* **`d`** — Dump ESP32-S3 Flash / OTA application partitions and offsets.
* **`z`** — Cut peripherals and put the device into Deep Sleep.
