# Handoff: esp-rtl-sdr retune reliability testing on the Tab5 (2026-12-05, about 12:10 local)

For the next agent. Read this first; it assumes no knowledge of the earlier testing.

## What this is

OrcSDR's Digital Voice scanner (M5Stack Tab5, ESP32-P4, ESP-IDF 5.5.4, RTL-SDR Blog V4L, 240 kS/s) retunes about
2 to 3 times a second. A faster acquisition setting in the `esp-rtl-sdr` driver, which cancelled USB transfers early,
crashed the Tab5 with an assert in ESP-IDF's USB host code (`_buffer_parse_bulk`, `hcd_dwc.c`). The driver session
published a fix that waits for transfers to finish instead. The current task is to prove it on hardware.

## Where things stand

| Item | State |
|---|---|
| Worktree / branch | `F:\AI\OrcSDR-Temp\dv-driver-p0-baseline`, `antigravity/dv-driver-p0-baseline` |
| Firmware on the COM17 Tab5 | driver `6208f01ec020507ede93fe5e68ba8bd24f11d6d0` (`fix/p0-retune-recovery-handoff`, full-UI OrcSDR `0C729E5A`) |
| Pin | `idf_component.yml` and `dependencies.lock` are pinned to `6208f01ec020507ede93fe5e68ba8bd24f11d6d0`, matching the unit when written; the source pin has since moved to `v0.99` (see `CHANGELOG.md`), not yet flashed |
| Status | `e2a8504` (`4x16384` 10k), `7760112` (`4x16384` 10k + geometry screens), and `6208f01` P0 full-UI receive + conducted PlutoSDR DMR/mix/terra tests all **PASS** |
| Pluto | disconnected from COM17; COM17 Tab5 is now connected to the 144/440 MHz antenna (do NOT transmit on Pluto without re-confirming a cabled conducted path) |

## Results so far on `e2a8504` (setting `metadata=1 grace=2 guard=10000 bytes=16384 count=4 interval=280`)

Receive only, 9-channel range 444.95-445.05 MHz, reuse off.

| Checkpoint | Retunes | Failed | Gaps / losses / ring drops / USB errors | Driver fault or disconnect messages | Request to first IQ, median / p95 / max |
|---|---|---|---|---|---|
| 10 | 11 | 0 | 0 | none | 202 / 210 / 223 ms |
| 100 | 106 | 0 | 0 | none | 204 / 210 / 223 ms |
| 2,000 | 2,007 (868 s) | 0 | 0 | none | 204 / 213 / 217 ms |
| 3,636 (12:04:57) | 3,636 | 0 | 0 | none | 204 / 215 / 219 ms |

Latency breakdown at 2,007 retunes (last 256 retunes, milliseconds):

| Phase | min | median | p95 | p99 | max |
|---|---|---|---|---|---|
| queue | 0.5 | 8.3 | 15.7 | 19.2 | 21.0 |
| drain (natural) | 104.0 | 120.0 | 133.0 | 134.0 | 134.1 |
| tuner registers | 24.3 | 24.4 | 26.5 | 26.5 | 26.8 |
| front end | 6.9 | 6.9 | 7.0 | 7.1 | 7.3 |
| FIFO reset | 3.3 | 3.3 | 3.3 | 3.3 | 3.4 |
| resume to first IQ | 33.8 | 34.0 | 34.2 | 34.2 | 34.2 |
| request to first IQ | 179.8 | 203.5 | 213.5 | 215.4 | 217.0 |
| request to guard passed | 214.2 | 238.0 | 247.9 | 249.9 | 251.5 |

Memory: 33,855 bytes internal free. Decoder worker busy about 31 % (`worker_busy_pm`); whole-core CPU is **not measured**
(FreeRTOS run-time stats are off).

Reading: past the earlier crash window (6 to 11 minutes) with no error. The drain is now the largest part, so this is
much slower than the old cancel-early setting (see `DV_DRIVER_ACQUISITION_INTEGRATION.md`). Smaller transfers should
shorten the drain.

**Interruption to disclose:** at 12:04:21 the PC script stopped on a garbled serial status line (`KeyError: 'tune'`).
No reboot, disconnect or fault was logged and the scan kept running. The script was fixed and rejoined at about 12:05
(two rejoin attempts failed only because the first script still held COM17). The checkpoint labelled `failure` at 3,562
is that host event, not a device failure.

## What to do next

Completed on 2026-12-05 / 2026-12-06 (historical checklist):
- `e2a8504` `4x16384` 10,000-retune soak: **PASS**.
- `7760112` `4x16384` 10,000-retune soak and `4x8192` / `4x4096` / `4x2048` / `2x4096` 2,000-retune screens (receive-only): **PASS**.
- `6208f01` (`fix/p0-retune-recovery-handoff`, full-UI OrcSDR `0C729E5A`) pinned in `idf_component.yml` / `dependencies.lock` and verified on `COM17` across receive-only `4x4096` / `4x16384`, conducted 40-call DMR (`seed=1`), 10-station `mix.npz`, and real DMR `terra_152p685_call_cc8.cu8`: **PASS**.

Active follow-ups on `6208f01`:
1. High-rate dashboard screens (Home/FM/POCSAG/ADS-B) under `4x4096`.
2. Unplug/reconnect recovery verification on `6208f01`.
3. OrcSDR AUTO scanner hold-on-sync dwell promotion (`11–21` calls per `40` heard with `dmr_ev > 0` without holding) and hardware qualification of `REUSE ON` / `REUSE JUDGE`.

Driver messages to investigate if seen: `bulk stream fault:`, `bulk pause deferred:`, `bulk recovery flush failed:`,
`bulk recovery clear failed:`, `bulk resume submit`, `resume completion failed`, `bulk startup completion failed`.
A logged recovery counts as success only if acquisition actually resumes.

## Rules from the owner (keep them)

- COM17 is the dev Tab5. Never auto-detect the port. Do not touch COM39 without asking.
- Pluto: TX1 > cable > 30 dB attenuator > the COM17 Tab5's dongle, **no antenna**; the owner confirmed this unchanged on
  2026-12-05 (about 11:30) for the planned comparison. Ask again after any gap. Never radiate. Tell the owner if the
  Pluto needs a reboot; the owner logs into it.
- Do not push, open a PR, merge or file issues without approval. Keep the experimental EP0 optimisation off.
- Report `esp-rtl-sdr` problems to the owner for the driver session; OrcSDR adapts to the driver, not the reverse.
- Preserve raw logs and crash evidence. No audio of real third parties in git. No new code in `main.cpp`.
- A reboot drops stored lab acquisition settings after 3 boots without `RTL_DV ACQ STATUS`. Default setting:
  `RTL_DV ACQ DEFAULT` then `RTL_DV ACQ APPLY` (restarts the Tab5).

## Build and test facts that bite

- Build in PowerShell (not from Git Bash): `apps\orcsdr-tab5\tools\build-tab5-idf.ps1`.
- Changing the driver commit in `idf_component.yml` does **not** re-pin. Load ESP-IDF `export.ps1`, run
  `idf.py -B build-native-hosted3 update-dependencies`, check that only the `esp_rtl_sdr` entry and manifest hash changed.
- Test build uses a stock `hcd_dwc.c`. OrcSDR's older root-port recovery patch (hub.c, usb_host.c) is still applied, as in
  every earlier build. The local ESP-IDF tree has one unrelated modified file (`sdio_slave.c`).
- Panic text does not reach the USB serial port; read the core dump (`esptool read_flash 0x750000 0x40000`, resets the
  unit) and decode with the matching ELF using `riscv32-esp-elf-gdb`.
- Serial commands need the Digital Voice screen open and authentication; key file `F:/Ai/OrcSDR/.orclink/ui-doc.key`.
- Host Python with numpy/iio/serial: `C:\Users\hardc\AppData\Local\Programs\Python\Python314\python.exe`.
- Serial status lines are occasionally garbled in transit.

## Evidence and tools

- This round: `F:\Ai\OrcSDR-Temp\drv-rel-2026-12-05\`
  - `r16k4-serial.log` (raw), `r16k4.out`, `r16k4-attach.out`, `r16k4-checkpoints.jsonl`,
    `r16k4-timing-rows-at-3562.txt`, `*-port-busy*.out` (failed rejoins)
  - `fw\` (`e2a8504` bin/elf, bin SHA-256 `1D495AFA6F309334...`), `fw-7760112\` (bin SHA-256 `261AAE2B3BDAB8E3...`)
  - build and dependency logs
  - `tools\`: `ladder.py` (receive-only retune ladder; run from the evidence folder with `PYTHONPATH` set to `tools`),
    `catch_ab.py` / `catch_blocks.py` / `tee_catch.py` (conducted catch test, **transmits**), `pluto_read.py` (read-only),
    `soak.py`, `peek.py`, `check.py`, `restore.py`. `catch_ab.py` has this worktree's path and the wiring text hard-coded.
- Earlier round: `F:\Ai\OrcSDR-Temp\drv-acq-2026-12-04\` (`crash\` core dumps, ELFs, the discarded experimental HCD
  restart; `catch\` comparison; `soak\`; `bench\`, `stream\`, `app\`).
- Documents: `docs/DV_DRIVER_ACQUISITION_INTEGRATION.md` (integration and crash history), `docs/DV_SCAN_BENCHMARK.md`,
  driver `docs/RETUNE_USB_RELIABILITY.md`. Driver checkout: `F:\Ai\esp-rtl-sdr\orcsdr-integration\esp_rtl_sdr`.
- Driver findings note sent earlier:
  `C:\Users\hardc\AppData\Local\Claude-Data\claude_pzs8sxrjxfjjc\side-session-notes\local_8a9c92ab-414e-4a52-a91c-918ce040bd9f\esp-rtl-sdr-driver-issues-2026-12-05.md`

## Not established

High-rate dashboards (Home/FM/POCSAG/ADS-B/FT8/rtl_tcp/SD recording) under `4x4096`, unplug/reconnect recovery on `6208f01`, and `REUSE ON` / `REUSE JUDGE` hardware catch-rate equivalence on `6208f01`.
