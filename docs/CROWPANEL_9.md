# Elecrow CrowPanel Advanced 9.0" (ESP32-P4)

Build target `crowpanel9` (hardware revisions **V1.1 / V1.2 / V1.3**). The panel is 1024x600; OrcSDR draws the Tab5's
1280x720 screens in PSRAM and scales them at 0.8x (1024x576) onto the MIPI-DSI panel, with a 12-pixel black strip above
and below.

macOS / Linux:

```bash
cd apps/orcsdr-tab5
./tools/build-crowpanel9-idf.sh
```

Windows (PowerShell):

```powershell
.\apps\orcsdr-tab5\tools\build-crowpanel9-idf.ps1
```

Save the factory firmware before the first flash (Elecrow also publishes factory images in its GitHub repository):

```bash
esptool --chip esp32p4 --port /dev/cu.wchusbserial110 --baud 460800 read-flash 0x0 0x1000000 factory-crowpanel9.bin
```

## Hardware revisions

Elecrow ships multiple hardware revisions of the CrowPanel Advanced 9.0":

- **V1.1 / V1.2 / V1.3 (supported by this target):** ESP32-P4NRW32 rev v1.3, NS4168 digital I2S amplifier, C6 SDIO
  data lines `D0=17, D1=16, D2=15, D3=14`, `CLK=18, CMD=19, EN=32`.
- **V1.0:** same ESP32-P4 rev v1.3 and display/touch/audio/SD wiring, except C6 SDIO `D0..D3` are `14..17` instead of
  `17..14`.
- **V2.0:** uses ESP32-P4 rev v3.2 with an ES8311 + ES7210 audio codec and RTC; not targeted by this rev < 3 build.

## Hardware (V1.1 / V1.2 / V1.3)

Sources: Elecrow's `ESP32-P4 Display 9.0 inch V1.2.sch` schematic, its V1.2 ESP-IDF examples, and `esptool` on one unit.

| Part | Detail |
|---|---|
| SoC | ESP32-P4NRW32 rev v1.3, 32 MB PSRAM, 16 MB QSPI flash (W25Q128JVSIQ) |
| Internal LDOs | LDO3 = 2.5 V (`VDD_MIPI_DPHY`); LDO4 = 3.3 V (`VDDPST_5` for GPIO39–48: SD card, GT911 touch, LCD reset) |
| Display | EK79007, 1024x600, 2-lane MIPI-DSI at 900 Mbps, 51 MHz pixel clock; software reset; backlight GPIO31 (LEDC PWM 30 kHz) |
| Touch | GT911 on I2C0 (SDA 45, SCL 46, address 0x5D/0x14), reset GPIO40, interrupt GPIO42 |
| Audio | Dual NS4168 digital I2S amplifiers (BCLK 22, LRCLK/WS 21, DOUT 23, no MCLK), enable GPIO30 (P-MOSFET Q10, **active-low**) |
| SD card | SDMMC Slot 0, **1-bit mode** (CLK 43, CMD 44, D0 39, 10 MHz); GPIO40–42 are reserved for touch and LCD reset |
| Wi-Fi | ESP32-C6-MINI-1-N4 on SDIO Slot 1 (CLK 18, CMD 19, D0 17, D1 16, D2 15, D3 14, reset GPIO32 active-low) |
| USB-C (`J1`) | UART0 serial console and flashing through CH340K bridge (GPIO37 TX, GPIO38 RX), 115200 |
| USB-C (`J16`) | Native ESP32-P4 High-Speed USB OTG (`DP`/`DM`) for RTL-SDR — **see power note below** |
| Battery | TP4059 charger + STC8H1K08 helper MCU; no voltage or status line to the ESP32-P4 |

### RTL-SDR USB power note (`J16`)

On the CrowPanel 9 schematic, the USB2 Type-C port (`J16`) connects `+VBUS2` to the board power rail through
reverse-blocking Schottky diodes (`D007`/`D008`), and ties CC1/CC2 to GND via 5.1 kΩ `Rd` resistors (`R96`/`R101`).
As a result, `J16` accepts 5 V input but **outputs 0 V on VBUS** and cannot power a bus-powered USB device or wake up
the upstream VBUS sense of a USB-spec-compliant self-powered hub. Connecting an RTL-SDR dongle to `J16` requires
injecting 5 V onto the `J16` VBUS line — for example with a USB-C PD hub (captive upstream USB-C cable plugged into
`J16`, 5 V/3 A supply on the hub's PD power input, and the RTL-SDR on a downstream USB-A port) or a power-injecting
USB-C OTG Y-cable. Either approach powers both the dongle and the board through `D007`.
`CONFIG_USB_HOST_HUBS_SUPPORTED=y` is enabled in `sdkconfig.defaults.crowpanel9` for setups using a hub with upstream
VBUS present.

## Checked on one unit (V1.2)

- **By eye:** boot splash and OrcSDR's 1280x720 screens scaled 0.8x (1024x576) onto the 1024x600 EK79007 display,
  centred vertically with 12-pixel black strips above and below.
- **By touch:** GT911 capacitive touch on I2C0 (`0x5D`, polled after strapping `RST`/`INT`) with accurate X/Y
  coordinates including the on-screen keyboard.
- **From the serial log (`115200` on `J1`):** ESP32-P4 rev v1.3, 32 MB PSRAM at 200 MHz, all start-up self-checks
  pass, I2C devices `0x2F` and `0x5D` answer, NS4168 I2S speaker path primes (`amp_pin=1`), and the factory ESP32-C6
  coprocessor (esp-hosted `2.12.3`) comes up on SDIO Slot 1 in compatible streaming mode.
- **Wi-Fi:** network scan, joining a WPA2 network, saving the profile in NVS, and auto-reconnecting across reboots
  with the factory ESP32-C6 firmware.
- **MicroSD card (`J5`, 1-bit SDMMC Slot 0):** FAT32-formatted card is recognized and used for storage.
- **RTL-SDR on `J16`:** verified with an RTL-SDR Blog V3 (`blog_v3_r820t2`, High-Speed `hs=1`, `2.4 MS/s`, `3x32768`
  URBs) through a USB-C PD hub (captive upstream cable into `J16`, 5 V/3 A supply on PD input, powering both the
  board and the dongle without `J1` connected). Live ADS-B tracking, FM reception, and waterfall display work cleanly.
- **By ear (speaker audio):** verified live broadcast FM audio through speakers connected to the dual NS4168 digital
  I2S amplifiers (`RTL_SPEAKER_RESUME ok=1 running=1`).
- **Not checked yet:**
  - Hardware revisions V1.0 and V2.0.

## Not supported / notes

- Do **not** flash the Tab5 ESP32-C6 update image to this board (`WithoutC6` is enforced by the build scripts and
  CMake).
- Keeping time across a restart (no RTC chip on V1.1–V1.3; time is fetched over Wi-Fi once connected).
- Battery percentage readout (no voltage or status line from the charger to the ESP32-P4; displays `--`).
- Native 1024x600 layouts; the 12-pixel strips above and below the 0.8x picture stay black.
