# POCSAG Dashboard Upgrade — Tab5 Hardware Validation

**Validation date:** 2026-12-01
**Branch:** `codex/pocsag-dashboard-upgrade`
**Base:** `origin/feature/dmr-digital-voice-foundation`
**Target:** M5Stack Tab5 / ESP32-P4 revision 1.3 / 16 MiB flash
**Connection:** COM39, Espressif USB Serial/JTAG
**Receiver:** RTL-SDR Blog V4, R828D profile

## Result

The upgraded application flashed successfully and booted on the Tab5. The new POCSAG dashboard opened, the actual touchscreen frequency editor and HOME VFO recall passed, and POCSAG frequency/baud/polarity/VFO preferences survived a controlled reboot.

The device was left on the POCSAG SIGNAL tab at **173.700 MHz**, with baud and polarity restored to **AUTO**.

This run did **not** receive a valid live pager message. The tested frequencies and discovery candidates produced no BCH-valid codewords. This is a no-traffic result, not evidence of a decoder regression.

## Build and flash evidence

| Item | Result |
|---|---|
| ESP-IDF | 5.5.4 |
| esptool | 4.14.0 |
| Firmware-reported build | `v0.6.0`, Nov 30 2026 23:28:20 |
| ESP32-P4 | Revision 1.3 |
| Physical flash | 16,777,216 bytes |
| Application image | 6,009,456 bytes (`0x5bb270`) |
| Factory app partition | 6,291,456 bytes (`0x600000`) |
| App partition remaining | 282,000 bytes (`0x44d90`, approximately 4%) |
| App SHA-256 | `7076153727FA7B17DB0703501E246DA577E59930710B2BE6D7A098E3416CD68C` |
| Partition-table SHA-256 | `9C5666389DC34DFAA3F7D8539BE3D3356B9A16B5B1CA4652554BF1E8838D9001` |

Before writing, the complete 16 MiB flash was read to a local backup. The device partition table at offset `0x8000` matched the build partition table byte-for-byte.

The flash operation used ESP-IDF's **application-only** `app-flash` target. The generated `app-flash_args` contained only the application write at offset `0x10000`. Esptool wrote 6,009,456 bytes and reported **Hash of data verified**.

No bootloader, partition table, NVS, or ESP32-C6 firmware partition was written.

Full-device backup:

- Path: `F:\Ai\OrcSDR-Temp\pocsag-device-backups\COM39-fullflash-before-pocsag-20261130.bin`
- Size: 16,777,216 bytes
- SHA-256: `3326D8667BF487BD6FDD2160676006FEB6C39457FC4FC4A9F4CD97FE78A8F378`

The full flash backup contains device NVS and pairing material. Keep it local and private; do not commit or upload it.

## Host-side tests

| Test | Result |
|---|---|
| POCSAG decoder core, optimized | PASS |
| POCSAG decoder core, ASan/LSan/UBSan | PASS |
| POCSAG storage tests | PASS |
| POCSAG dashboard command-recording renderer test | PASS |
| Firmware compilation and linking | PASS |
| `git diff --check` | PASS |

The dashboard renderer harness is a host-side command-recording M5GFX mock. It is **not** a pixel renderer or a screenshot. It verifies that the SIGNAL view issues Symbol Lattice/spectrum drawing primitives, advances waterfall rows, updates changed decoder values without full-screen clears, and handles frequency entry, HOME VFO, exit, and re-entry.

## Hardware tests

### Boot and receiver

- POCSAG self-check passed at boot.
- POCSAG preferences loaded successfully.
- ESP32-C6 / ESP-Hosted initialized; Wi-Fi connected after one retry.
- RTL-SDR Blog V4 was detected and streamed successfully.
- Receiver reported no USB short transfers, overruns, or consumer drops in the captured support reports.

### Frequency editor and HOME VFO

The authenticated UI test performed actual Tab5 touchscreen taps:

1. Set Home/BROWSE to 173.700 MHz.
2. Entered the POCSAG dashboard.
3. Opened the frequency editor and selected HOME VFO.
4. Confirmed `RTL_POCSAG_STATUS frequency_hz=173700000`.
5. Reopened the editor, cleared the field, entered `173.700`, and applied it.
6. Confirmed the receiver again reported `frequency_hz=173700000`.

Both HOME VFO recall and manual frequency entry passed on hardware.

### Preference persistence

The test selected 1200 baud and NORMAL polarity, then issued a controlled `RTL_RESET`. On the next boot, the firmware logged:

```text
RTL_POCSAG_CONFIG_LOAD frequency_hz=173700000 baud=1200 polarity=1 vfo_hz=173700000
```

This confirms persistence of:

- POCSAG monitor frequency (`pg_freq`)
- Baud override (`pg_baud`)
- Polarity override (`pg_pol`)
- Home VFO return frequency (`pg_vfo`)

The test then restored baud and polarity to AUTO and confirmed the final POCSAG state at 173.700 MHz.

### SIGNAL view and stream health

The SIGNAL tab (view index 2) was selected through the authenticated touchscreen-input command. The UI and screen controller reported the POCSAG dashboard as active.

During an eight-second observation:

| Metric | Result |
|---|---:|
| Target sample rate | 960,000 S/s |
| Effective sample rate | 959,917 S/s |
| Short transfers | 0 |
| USB overruns | 0 |
| Consumer drops | 0 |
| Valid codewords | 0 |
| Messages | 0 |

The shared RTL stream remained healthy while the SIGNAL view was selected. The local bridge does not provide a pixel screenshot of the Tab5 display, so physical visual inspection of the rendered spectrum/waterfall is still desirable.

### Frequency sweep and discovery

The validation runner tested seven candidates for 15 seconds each:

- 454.025 MHz
- 454.225 MHz
- 454.350 MHz
- 929.6125 MHz
- 929.6625 MHz
- 929.9375 MHz
- 152.240 MHz

Each reported zero valid codewords, zero corrected codewords, and zero messages.

The FIND PAGERS discovery pass examined nine candidates and reported:

```text
RTL_POCSAG_DISCOVERY_DONE found=0 confidence=none ... valid=0 corrected=0 messages=0
```

The selected 173.700 MHz target also produced no valid codewords during this session. No live POCSAG transmission was confirmed, so this run does not add a new RF-decoding claim beyond the earlier 1200-baud validation recorded in `POCSAG_DECODER_VALIDATION.md`.

## Observations and remaining checks

1. The app partition has approximately 4% free space. The bootloader partition is also close to its configured size limit (approximately 2% free in the build report). Monitor firmware growth carefully.
2. Several transient USB host EP0 STALL messages appeared during RTL-SDR retunes. Each retune completed and the stream restarted; the support reports showed zero short transfers, overruns, and consumer drops. Keep this as an observation for the next longer RF session, not a confirmed receiver fault.
3. The host-side renderer test uses synthetic data and a command-recording mock. It proves rendering logic and update behavior, not pixel fidelity or real RF signal appearance.
4. A known active POCSAG transmission or controlled transmitter is still needed to validate live Symbol Lattice traces, waterfall response to a real carrier, and message reception on this upgraded dashboard.
5. The Tab5 hardware guidance warns against leaving the PC USB Serial/JTAG cable connected during extended radio operation because of the board's USB/VBUS power path. Disconnect the PC cable before a longer RF session and use the normal device power arrangement.

## Local evidence

All device backups and logs are stored outside the repository under:

`F:\Ai\OrcSDR-Temp\pocsag-device-backups\`

Relevant logs:

- `COM39-app-flash-20261130.log`
- `COM39-pocsag-validation-20261201.log`
- `COM39-ui-frequency-test-20261201-003945.log`
- `COM39-signal-view-test-20261201-004152.log`

The working branch has not been committed or pushed.
