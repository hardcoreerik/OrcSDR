# Handoff: esp-rtl-sdr retune reliability testing on the Tab5 (2026-12-05, about 12:07 local)

For the next agent. Read this first; it assumes no knowledge of the earlier testing.

## What this is

OrcSDR's Digital Voice scanner (M5Stack Tab5, ESP32-P4, ESP-IDF 5.5.4, RTL-SDR Blog V4L, 240 kS/s) retunes about
2 to 3 times a second. A faster acquisition setting in the `esp-rtl-sdr` driver, which cancelled USB transfers early,
crashed the Tab5 with an assert in ESP-IDF's USB host code (`_buffer_parse_bulk`, `hcd_dwc.c`). The driver session
published a fix that waits for transfers to finish instead. The current task is to prove it on hardware.

## Where things stand

| Item | State |
|---|---|
| Worktree / branch | `F:\Ai\OrcSDR\.claude\worktrees\eager-snyder-f52a6e`, `claude/eager-snyder-f52a6e`, **local only, not pushed** |
| Firmware on the COM17 Tab5 | driver `e2a8504fd8d25a6b161ee8db2b87dff47bc1dcd2` |
| Newer driver | `77601129b8c28b397b074aa57605091598e13397` (supersedes `e2a8504`): **built, not flashed, not tested** |
| Uncommitted | `apps/orcsdr-tab5/main/idf_component.yml` and `dependencies.lock`, pinned to `7760112` (copy in the evidence folder, `pin-7760112-uncommitted.diff`) |
| Running now | 10,000-retune test on `e2a8504`, 3,895 retunes at 12:06:40, 0 failed. Expected to finish about 12:50 |
| Pluto | not transmitting (read-only check about 11:38: TX attenuators -89.75 dB, TX LO off) |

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

1. **Let the running test finish.** Result: `r16k4-attach.out` (`PASS` or `FAIL`). On PASS it stops the scan and turns
   the splash gate on. If the launching session died and killed the script, the Tab5 keeps scanning; rejoin with
   `ladder.py r16k4 10000 "<setting>" --attach` from the evidence folder.
2. Flash `7760112` and repeat 10 / 100 / 2,000 / 10,000 on 4 x 16384:
   from `apps/orcsdr-tab5/build-native-hosted3`:
   `python -m esptool --chip esp32p4 -p COM17 -b 460800 --before default_reset --after hard_reset write_flash "@flash_args"`
   (the build directory holds `7760112`; confirm with `managed_components/esp_rtl_sdr` containing `resume completion failed`).
3. Then 4 x 8192, 4 x 4096, 4 x 2048, 2 x 4096 (only `bytes=` / `count=` change). Note: OrcSDR's retune window judge
   wants blocks of at least 16384 bytes and has only 3 IQ ring slots, so watch `ring_drops` and the judge counters.
4. Conducted call-capture comparison on the stable settings (earlier, inconclusive: 9 vs 15 caught of the same 38 calls).
5. Record results in `docs/DV_DRIVER_ACQUISITION_INTEGRATION.md` and `CHANGELOG.md`; report the best stable setting.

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

Stability of `e2a8504` to 10,000 retunes (running), anything about `7760112` or smaller transfers on hardware, reception
equivalence, unplug/reconnect recovery, other dashboards (P25, rtl_tcp, FT8, SD recording) with the new driver.
