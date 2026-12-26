# Picco Hardware Tester

Universal bare-metal diagnostic firmware for **Onyx Boox Picco** e-readers (`ESP32-S3`, 16 MB Flash, 8 MB Octal PSRAM).

## Warning: Low-Level Flashing Only (`0xE0000`)

Do **not** run `pio run -t upload` with a default PlatformIO layout. Always flash strictly to **`0xE0000`** (`ota_1` slot) to protect the factory bootloader (`0x0`), partition table (`0x8000`), `otadata` (`0x15000`), and stock Boox OS (`0x10000`):

```bash
pio run
python -m esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write-flash 0xe0000 .pio/build/picco_tester/firmware.bin
```

## Universal Auto-Detection

* **E-Ink Displays**: Probes 3-wire SPI (`0x70` / `0x2E`) and automatically drives `SE0400NQW47` (`SSD2677`) as well as `YRD0426`, `DEPG0397`, and `OPM040B3` (`SSD1677`).
* **Chargers**: Automatically detects `AW32001` (`0x49`) or `SGM41562` (`0x03`) on I2C.
* **Touch & Frontlight**: Configures `TMA525C` (`0x24`) and the dual-channel LED driver (`0x38`).

## Pinout Overview

* **Power & Battery**: Latch `GPIO4`, Peripherals `GPIO0`, Battery ADC `GPIO1`.
* **Buttons & Switch**: Power `GPIO2`, Confirm `GPIO5`, Down `GPIO9`, Up `GPIO21`, Slide `GPIO6`.
* **I2C & Touch**: SDA `GPIO7`, SCL `GPIO8`, Touch RST `GPIO10`, Touch INT `GPIO11`.
* **Display (SPI)**: BUSY `GPIO15`, RST `GPIO16`, DC `GPIO17`, CS `GPIO18`, MOSI `GPIO47`, SCLK `GPIO48`.
* **microSD (4-bit SDMMC)**: CD `GPIO38`, CLK `GPIO41`, CMD `GPIO42`, D0..D3 `GPIO40, 39, 44, 43`.

## Controls & Serial CLI (`115200` baud)

* **Device Buttons**: `UP` cycles LED modes, `DOWN` toggles charging, `CONFIRM` runs a full screen refresh, `POWER` triggers Deep Sleep (hold 3s to power off).
* **USB Commands**: `h` help, `s` scan I2C and charger registers, `l` cycle LEDs, `c` toggle charging, `f` full refresh, `d` list flash partitions, `z` Deep Sleep.
