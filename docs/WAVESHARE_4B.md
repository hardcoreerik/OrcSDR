# Waveshare ESP32-P4-WIFI6-Touch-LCD-4B

Build target `ws4b`. It shares the CoreP4X 480x480 screens ([COREP4X_DASHBOARDS.md](COREP4X_DASHBOARDS.md)).

```powershell
apps\orcsdr-tab5\tools\build-ws4b-idf.ps1
```

## Hardware

Source: Waveshare BSP `esp32_p4_wifi6_touch_lcd_4b` 3.0.2, the board schematic, and `esptool` on one unit.

| Part | Detail |
|---|---|
| SoC | ESP32-P4NRW32 rev v1.3, 32 MB PSRAM, 32 MB flash |
| Display | ST7703, 720x720, 2 DSI lanes at 480 Mbps, 38 MHz pixel clock; reset GPIO27, backlight GPIO26 (PWM, active low) |
| Touch | GT911 on I2C (SDA 7, SCL 8), reset GPIO23, no interrupt line |
| Audio | ES8311 codec (MCLK 13, BCLK 12, LRCK 10, DOUT 9), amplifier enable GPIO53; ES7210 microphones (DIN 11) |
| SD card | SDMMC slot 0 (D0-D3 39-42, CLK 43, CMD 44), power switch GPIO45, low = on |
| Wi-Fi | ESP32-C6-MINI-1 over SDIO (CLK 18, CMD 19, D0-D3 14-17, enable GPIO54) |
| Serial | UART0 through a CH343 bridge, 115200 |
| Not fitted | I/O expander, motion sensor, RTC chip, battery gauge, Ethernet |

## Screen

The screens are drawn into a 480x480 buffer and enlarged 1.5x onto the panel (every 2x2 block becomes 3x3, the
added pixels averaged). Touch is mapped back to 480x480, so `RTL_UI TAP` uses 0..479 coordinates.

## Powering an RTL-SDR

The high-speed USB Type-C port has sink resistors on its CC pins and a diode that blocks output on VBUS, so the board
should not supply 5 V to a dongle. Use a powered hub or a powered OTG adapter. This is read from the schematic;
how the dongle on the test unit is powered has not been checked.

## Wi-Fi needs new ESP32-C6 firmware

The factory C6 firmware reports version `0.0.0` and esp-hosted 3.0.6 refuses it. The test unit was updated over SDIO,
with no wiring, and Wi-Fi then scanned and joined a network.

**This is not yet a procedure you can follow from this repository:** the temporary updater app in step 2 is not
included, so you would have to write it yourself. These were the steps:

1. Build the stock coprocessor example `examples/wifi/sta/cp` from esp-hosted 3.0.6 (source revision as in
   `tools/release/hosted-c6-release.json`) for `esp32c6`.
2. Build a temporary P4 app on esp-hosted host 2.13.1 that embeds that image and calls
   `esp_hosted_slave_ota_begin/write/end` (FUNC_BOARD pins). The 2.x host can still talk to the factory firmware.
3. Flash it, let it finish, then flash OrcSDR again.

That image is Wi-Fi only: no Bluetooth and no OrcDial ESP-NOW relay, so OrcDial will not work on this board with it.
Do not flash the Tab5 C6 image to this board.

## Checked on one unit

Boot, display and touch, the palette and speed buttons on Home (screenshot), FM stereo from a Blog V4, and the
speaker. Not checked: SD card, the visualizer, and the Shortwave, Airband, CB, POCSAG, FT8, ACARS, SSTV, Dead Air,
AIS and Maps screens.

## Not supported yet

- Keeping time across a restart (no clock chip). The time is fetched over Wi-Fi once connected.
- The on-board microphones (Dead Air ambient audio).
- Native 720x720 layouts and fonts.
