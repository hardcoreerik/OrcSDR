# Guition JC1060F570C (7", ESP32-S31)

Build target `guition7`. This board has an **ESP32-S31**, not an ESP32-P4, so images for the other boards do not run on
it and its image does not run on them. The panel is 1024x600. OrcSDR draws the Tab5's 1280x720 screens and shows them
at 0.8x (1024x576), with a 12-pixel black strip above and below.

```powershell
apps\orcsdr-tab5\tools\build-guition7-idf.ps1
```

Save the factory firmware before the first flash; Guition's download is the only other copy:

```powershell
esptool --chip esp32s31 --port COMx --baud 921600 read-flash 0x0 0x1000000 factory.bin
```

## Hardware

Sources: Guition's schematic, its board support package `guition/guition_boards` 0.3.0, and one unit
(JC1060F570C_I_W_Y).

| Part | Detail |
|---|---|
| SoC | ESP32-S31 rev v0.0: two RISC-V cores at 320 MHz, 512 KB internal RAM, 16 MB PSRAM (octal, 200 MHz), 16 MB flash |
| Display | JD9165, 1024x600, 16-bit RGB, 34 MHz pixel clock (about 40 refreshes a second); backlight GPIO52 (PWM) |
| Touch | GT911 on I2C (SDA 2, SCL 3, address 0x5D), polled |
| Audio | ES8389 codec at 0x10 (BCLK 54, WS 47, DOUT 56, DIN 16; no master clock used), amplifier enable GPIO42, high = on |
| Speaker | none on the schematic: the amplifier goes to the 2-pin connector CN1 |
| SD card | 4-bit SDMMC (CLK 24, CMD 25, D0-D3 20-23) |
| Wi-Fi | in the ESP32-S31 itself; there is no ESP32-C6 |
| Battery | IP5306 charger; battery + reaches GPIO57 (ADC2 channel 7) through 100K over 68K |
| USB-C | "Full Speed USB" is flashing and the serial console; "High Speed USB" is for the RTL-SDR |
| Not used | Ethernet (IP101), RS-485, clock chip (0x32), microphones |

OrcSDR does not use the RTL-SDR on battery power alone: the "High Speed USB" port then has no 5 V.

## Checked on one unit

- By eye: the picture. It holds still, with the right colours.
- From the serial log: an RTL-SDR on USB receives FM at 2.4 MS/s; Home draws 33 frames a second while FM plays, with no
  sound dropped; a 32 GB SD card mounts; a Wi-Fi scan finds networks.
- By ear: FM, from a speaker on CN1. The schematic shows no built-in speaker, and none was heard. **The battery connector
  (CN4) is also 2-pin: never plug a speaker in there.** It loads the battery line, and the board dropped off USB.
- FT8 and JS8 run and process every slot, with Wi-Fi connected.
- Not confirmed: the battery level against a meter, an FT8 or JS8 message decoded off the air, and hours of use.

## Faults in ESP-IDF 6.1 that OrcSDR works around here

The workarounds are in `ui/board_guition7.cpp`; the ESP-IDF installation is not changed.

- **The picture shifts sideways and stays shifted.** The panel reads its picture from the PSRAM all the time, and ESP-IDF has
  no restart for this chip when the data comes late. OrcSDR makes the PSRAM serve reads before writes, which prevented it
  in every test since. If it still happens, OrcSDR stops the transfer completely and starts the panel again; the log then says `picture
  realigned`. Restarting without that stop gives wrong colours
  ([espressif/esp-idf issue 19552](https://github.com/espressif/esp-idf/issues/19552), fixed after 6.1).
- **About one screen update a second.** With no SD card, the SDMMC driver deletes a mutex that the calling task still holds. That task
  then keeps every priority boost it ever gets, and starves the task that updates the panel. OrcSDR gives the mutex back first.
- **Crackling and lost sound.** The codec makes its clock from the I2S bit clock, which M5Unified takes from the 40 MHz crystal
  through a fractional divider. OrcSDR uses the audio PLL instead.
- **Lost samples during screen copies.** ESP-IDF lets the USB controller write only 4 bytes to the PSRAM at a time. While the
  chip's copy engine (PPA) was busy, the receiver lost samples, 12% of them on Home, and no counter showed it. OrcSDR sets
  64 bytes. To check, compare `samples_per_s` in `RTL_DSP_STATS` with the receiver's rate.

## Where the code is

Everything that is only for this board is in its own files, so that a change here cannot reach another board:
`ui/board_guition7.*` (screen, touch, sound, SD card), `ui/battery_guition7.cpp`, `ui/panel_memory_guition7.hpp`,
`ui/scale_4x5.hpp`, `sdkconfig.defaults.guition7` and `dependencies.lock.esp32s31`. Shared files only have short branches
on `ORCSDR_BOARD_GUITION7`, or on `ORCSDR_NATIVE_WIFI` for a chip with its own Wi-Fi.

Drawing runs on core 0 with USB. The task that scales the picture onto the panel runs on core 1, in the time the signal
processing leaves. On core 0 it held up the drawing: Home then managed 14 frames a second.

Home's spectrum picture is copied by the PPA in the background (`screen_blit::push_last`). The next drawing on the display
waits for the end of that copy, so it must be the last step of a frame.

## Memory

The board has 16 MB of PSRAM and 512 KB of internal RAM, against 32 MB and 768 KB on the ESP32-P4 boards. The program takes
5 MB of the PSRAM and the screen 3 MB, which leaves about 4.9 MB on Home. FT8 needs about 4 MB of that.

- `ui/memory_budget.hpp` holds the limits for this board: how many heard stations FT8 remembers, that FT8 and JS8 take turns
  with the memory, and that leaving FT8 gives it back.
- `ORCSDR_SMALL_RAM_OBJECT` (`ui/ext_ram_object.hpp`) puts an object in PSRAM on this board only. Use it for large objects
  that no DMA or interrupt touches.
- `RTL_HEALTH` shows what is free. `dma_free` is about 71 KB with Wi-Fi connected.

## Battery level

OrcSDR estimates the level from the battery's voltage, and shows `--` when none is connected. ESP-IDF 6.1 has no ADC
calibration for this chip, so the voltage is less exact than on other boards. The charger has no data line, so OrcSDR cannot
tell whether it is charging, and the level reads high with USB power connected.

## Not supported

- Decoding LoRa messages: the decoder needs more memory than this board has.
- Screenshots (`FT8 SNAP`) while FT8 or JS8 is open: the picture needs almost 3 MB in one piece.
- Keeping time across a restart. The time is fetched over Wi-Fi once connected.
- Ethernet, RS-485 and the microphones.
