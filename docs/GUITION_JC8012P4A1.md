# Guition JC8012P4A1 (10.1")

Build target `guition10`. It shows the Tab5's 1280x720 screens at full size; the panel is 1280x800 on its side, so
the picture sits in the middle with a 40-pixel black strip above and below.

```powershell
apps\orcsdr-tab5\tools\build-guition10-idf.ps1
```

## Touch needs one file from your own board

The GSL3680 touch controller has no flash, so OrcSDR must load the controller's program at every start. That program
carries no licence that lets OrcSDR distribute it. Read it from your board **before** flashing OrcSDR:

```powershell
esptool --port COMx --baud 921600 read-flash 0x0 0x570000 factory.bin
python apps\orcsdr-tab5\tools\extract-gsl3680-firmware.py factory.bin
```

This writes `apps/orcsdr-tab5/local/gsl3680_fw.bin`, which git ignores, and the next build includes it. Without the file
the build still works, but touch is off. A firmware image built with it must not be published.

## Hardware

Sources: Guition's board support package `guition/guition_boards` 0.3.0, and `esptool` plus the factory boot log of one
unit.

| Part | Detail |
|---|---|
| SoC | ESP32-P4 rev v3.2, 32 MB PSRAM, 16 MB flash. Tab5 and Waveshare 4B images (rev < 3) do not run on it |
| Display | JD9365, 800x1280, 2 DSI lanes at 1500 Mbps, 70 MHz pixel clock; reset GPIO27, backlight GPIO23 (PWM) |
| Touch | GSL3680 on I2C (SDA 7, SCL 8, address 0x40), reset GPIO22, interrupt GPIO21 (not used, polled) |
| Audio | ES8311 codec (MCLK 13, BCLK 12, LRCK 10, DOUT 9, DIN 11), amplifier enable GPIO20, high = on |
| SD card | SDMMC slot 0 (D0-D3 39-42, CLK 43, CMD 44), on-chip LDO 4 |
| Wi-Fi | ESP32-C6 over SDIO (CLK 18, CMD 19, D0-D3 14-17, reset GPIO54) |
| Battery | IP5306 charger; battery + reaches GPIO52 (ADC2 channel 3) through 68K over 100K |
| Serial | UART0 through a CH340 bridge, 115200 |

### Panel versions

Guition ships two panels that need different settings, and publishes no way to tell them apart. OrcSDR supports version 2.
A unit's factory image shows which one it has: its JD9365 table sets page 1 register `0x01` to `0x44` for version 2 and
`0x39` for version 1.

## Checked on one unit

- By eye: the picture. It was upside down with the Tab5 default, so this board starts the other way up, at full brightness
  (255, a 100% backlight signal). Settings can change both, and a saved value wins over the default. The centred picture
  was also checked by eye, on the version that introduced it.
- From the serial log: the board starts, the display and touch controllers and the audio codec answer, all start-up
  self-checks pass, and an RTL-SDR Blog V4 on USB is detected and receives FM at 2.56 MS/s with no USB or audio drops.
- By ear: test tones through the speaker.
- Wi-Fi connects and gets an address with the factory ESP32-C6 firmware.
- Not confirmed: touch position (including after the picture was centred), the battery reading, and an SD card.

The factory firmware leaves the ES8311 codec muted (register 0x31 = 0x60), and the codec keeps that through an ESP32
restart, so OrcSDR clears it whenever the speaker starts. `AUDIO_CODEC` on the serial port prints codec registers in
decimal (r49 is 0x31, 0 means not muted) and the amplifier pin.

## Battery level

OrcSDR estimates the level from the battery's voltage, and shows `--` when none is connected. The charger has no data line
to the ESP32-P4, so OrcSDR cannot tell whether it is charging. With USB power connected the charger holds the voltage up,
so the level reads high.

## Not supported yet

- Keeping time across a restart. A device answers at I2C address 0x32, a common clock chip address, but it is not
  identified and OrcSDR does not use it. The time is fetched over Wi-Fi once connected.
- The camera (address 0x36) and the microphone.
- The factory ESP32-C6 firmware (esp-hosted 2.3.0) is older than the 3.0.6 OrcSDR uses. Wi-Fi connected with it on one
  unit; long use is not tested. Do not flash the Tab5 C6 image to this board.
- Screens drawn for the full 1280x800; the 40-pixel strips above and below the picture stay black.
