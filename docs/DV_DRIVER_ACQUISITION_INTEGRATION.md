# Digital Voice: acquisition-driver integration (Tab5)

**Do not use the faster setting below: it crashed the Tab5** (see "Crash with the faster setting").

Status (2026-12-05): built, host tested (OrcSDR digital voice 22/22, driver 23/23) and measured on a Tab5. **Acquisition
metadata is off by default**: scanning with it is faster only with a shorter drain grace and smaller transfers, and
digital voice reception has not been verified over RF with either. The measurements are receive only, except the
catch comparisons, which used the conducted PlutoSDR path. Measurements were taken 2026-12-04 and 05.

## Driver revision

| Item | Value |
|---|---|
| Previous OrcSDR pin | `8fdcd4de` (`claude/live-rate-change`) |
| Requested branch | `feature/low-latency-acquisition` at `a2869983845eecee619462d6c361479a6badb372` |
| Built against | `ba20ba3` on `feature/low-latency-acquisition-orcsdr`: merge `9c08f8a89cfbd10385dff2b66a0bd0c609264d92` (`a286998` + `8fdcd4d`) plus one memory fix |
| Component location | git pin in `main/idf_component.yml` |
| Driver host tests, merge and memory fix | 23/23 pass (WSL) |

Both driver commits were pushed to that new branch on 2026-12-05 at the owner's request.
`feature/low-latency-acquisition` itself was left at `a286998`; the new branch is two commits ahead of it and can be
fast-forwarded into it. No pull request was opened and nothing was merged into `master`.

### Why a merge was needed

The requested branch was cut before the five commits OrcSDR was pinned to (live sample-rate change, bias tee kept
across stop and start, automatic tuner bandwidth at 2.56 MS/s). Building straight against `a286998` would have removed
them. One conflict, in `apply_pending_retune`: both sides kept, with the pull-ring reset after a live rate change placed
after the FIFO timestamp. Files differing from `a286998`: `CHANGELOG.md`, `include/esp_rtl_sdr.h`,
`src/esp_rtl_sdr.cpp`, `tests/host/uninstall_harness.cpp.in`.

## Hardware

| Item | Value |
|---|---|
| Board | M5Stack Tab5 (ESP32-P4 rev v1.3), COM17 |
| Dongle | RTL-SDR Blog V4L |
| RF connection | cabled to a PlutoSDR through attenuation; no antenna |
| Firmware before this work | backed up, full 16 MB: `F:/Ai/OrcSDR-Temp/drv-acq-2026-12-04/com17-flash-before.bin` (contains NVS, private, not in git), SHA-256 `2D79134926B27D5F8940B56C08D9769A6A91775F7B7984BC57782703E2BD70A8` |

COM39 was not touched.

## How OrcSDR uses the metadata

Before: a retune was taken to be finished when IQ delivery paused and resumed, or after a fixed wait. A USB stall could
look like a finished retune, and old-centre IQ queued behind a stall could be decoded as the new channel.

Now, with acquisition enabled (`ui/dv_acq_gate.hpp`, pure and host tested):

- A block is rejected if the driver reports centre 0 (uncertain), a different centre than requested, a USB error, or a
  block still inside the settling guard.
- With a guard configured, a block whose guard status is unknown is dropped once per epoch.
- A retune has "landed" at the first accepted block after the request. The scanner leaves `settling` on that, or after
  1500 ms if nothing arrives. Delivery pauses play no part.
- Loss or error flags, and any new epoch, reset the decoders. A new epoch in the same tuning generation (a gain or
  similar control) is counted separately and is not a retune.
- A channel inside the already captured window needs no retune and no new landing.

The earlier timing rule (`dv_settle`) is kept as an explicit compatibility path, used only when a stream carries no
metadata (`metadata=0`). The two are never combined on one stream. "Guard passed" means the block is later than the
configured time after the retune; it is not evidence that the RF has settled.

### Files

| File | Role |
|---|---|
| `ui/dv_acq_gate.hpp` | which blocks may be used (pure) |
| `ui/rtl_acq_config.hpp` | settings, parser, percentile spread (pure) |
| `ui/rtl_acq_link.cpp/.hpp` | driver configuration, per-slot metadata, retune timing, serial commands |
| `ui/dv_radio.*`, `ui/dv_scanner.*`, `ui/digital_voice_app.*` | landing-aware retune state |
| `ui/main.cpp` | thin hooks only |
| `tests/digital_voice_live/dv_acq_tests.cpp` | gate, radio, scanner and parser tests |
| `tools/rtl_stream_bench/` | sustained single-receiver throughput test |

Driver calls used: `esp_rtl_sdr_acquisition_config_default`, `esp_rtl_sdr_sample_meta_default`,
`esp_rtl_sdr_configure_acquisition`, `esp_rtl_sdr_read_ex` (stream test), events `IQ_BLOCK_EX` and `RETUNED`, and
`cfg.retune_drain_grace_ms`. In callback mode with acquisition enabled the driver sends both `IQ_BLOCK` and
`IQ_BLOCK_EX`; OrcSDR processes exactly one of them.

## Serial commands

| Command | Effect |
|---|---|
| `RTL_DV ACQ STATUS` | active and next-boot settings, epoch, generation, centre, flags, error and loss counts, gate counts, landing times |
| `RTL_DV ACQ TIMING [DUMP]` | per-phase retune timing: count, min, median, p95, p99, max (`DUMP` adds rows) |
| `RTL_DV ACQ RESET` | clears timing and gate counters |
| `RTL_DV ACQ SET metadata= grace= guard= bytes= count= interval=` | settings for the next boot |
| `RTL_DV ACQ DEFAULT` | restores `metadata=0 grace=0 guard=10000 bytes=32768 count=3 interval=280` |
| `RTL_DV ACQ APPLY` | restarts the Tab5 so the settings take effect |

Settings are stored in NVS until `DEFAULT`, and dropped after three boots with no `STATUS`, so that a setting that
stops the board coming up cannot stay. (RTC memory did not work: OrcSDR turns a software restart into a watchdog reset,
`RTL_RESET_NORMALIZE`, which clears it.) All need an authenticated session and the Digital Voice screen open.
`guard=10000` (microseconds) is the driver's lab input and has not been validated against RF.

## Standalone retune benchmark (driver's `examples/p4_retune_benchmark`)

453.000 / 453.0125 MHz alternating, one configuration per boot, all runs completed with no failures. Times are request to
first IQ delivered, from metadata timestamps only; there is no RF witness. Medians in ms. `gN` is
`retune_drain_grace_ms`; `g0` is the legacy behaviour (800 ms grace).

| Rate, transfers, grace | Hops | First IQ med / p95 / max | Guard passed (10 ms) | Drain | Tuner | Front end | FIFO | Resume to IQ |
|---|---|---|---|---|---|---|---|---|
| 240k 3x32768 g0 (guard 0) | 100 | 307.7 / 307.8 / 326.6 | n/a | 204.0 | 24.8 | 7.1 | 3.3 | 68.0 |
| 240k 3x32768 g0 | 100 | 307.7 / 307.8 / 326.6 | 375.8 | 204.0 | 24.8 | 7.1 | 3.3 | 68.0 |
| 240k 3x32768 g5 | 100 | 109.9 / 111.2 / 126.9 | 178.0 | 6.1 | 24.8 | 7.1 | 3.3 | 68.0 |
| 240k 6x16384 g0 | 50 | 273.5 / 273.7 / 291.4 | 307.6 | 204.0 | 24.8 | 7.1 | 3.3 | 33.9 |
| 240k 4x8192 g0 | 50 | 120.2 / 120.4 / 138.2 | 137.4 | 68.0 | 24.8 | 7.1 | 3.3 | 16.7 |
| 240k 4x4096 g0 | 100 | 77.5 / 77.8 / 94.0 | 94.7 | 34.0 | 24.8 | 7.1 | 3.3 | 8.0 |
| 240k 4x4096 g1 | 50 | 46.3 / 47.1 / 63.4 | 63.6 | 2.1 | 24.8 | 7.1 | 3.3 | 8.6 |
| 240k 4x4096 g2 | 50 | 46.3 / 47.1 / 62.6 | 63.6 | 2.1 | 24.8 | 7.1 | 3.3 | 8.2 |
| 240k 4x4096 g5 | 100 | 49.9 / 51.0 / 67.3 | 67.1 | 6.1 | 24.8 | 7.1 | 3.3 | 8.2 |
| 240k 4x4096 g10 | 50 | 53.7 / 55.0 / 71.2 | 70.9 | 10.1 | 24.8 | 7.1 | 3.3 | 8.0 |
| 240k 4x4096 g20 | 50 | 63.8 / 63.9 / 80.3 | 81.1 | 20.1 | 24.8 | 7.1 | 3.3 | 8.2 |
| 240k 4x4096 g50 | 50 | 77.5 / 77.8 / 94.0 | 94.7 | 34.0 | 24.8 | 7.1 | 3.3 | 8.0 |
| 240k 4x4096 g100 | 50 | 77.4 / 77.8 / 94.0 | 94.7 | 34.0 | 24.8 | 7.1 | 3.3 | 8.0 |
| 240k 4x2048 g0 | 50 | 55.2 / 55.4 / 73.2 | 68.2 | 16.0 | 24.8 | 7.1 | 3.3 | 3.7 |
| 240k 4x1024 g0 | 50 | 45.3 / 45.5 / 63.8 | 55.9 | 8.0 | 24.8 | 7.1 | 3.3 | 1.8 |
| 240k 4x512 g0 (50 stale blocks) | 50 | 42.1 / 42.3 / 59.8 | 52.7 | 6.0 | 24.8 | 7.1 | 3.3 | 0.7 |
| 240k 2x512 g0 (50 stale blocks) | 50 | 40.1 / 40.3 / 57.5 | 50.7 | 4.0 | 24.8 | 7.1 | 3.3 | 0.6 |
| 960k 6x16384 g0 | 50 | 93.8 / 93.8 / 112.6 | 110.8 | 50.0 | 24.8 | 7.1 | 3.3 | 8.2 |
| 1.024M 6x16384 g0 | 50 | 91.2 / 91.3 / 107.6 | 107.2 | 48.0 | 24.8 | 7.1 | 3.3 | 7.7 |
| 2.048M 6x16384 g0 | 50 | 63.2 / 63.3 / 79.5 | 75.2 | 24.0 | 24.8 | 7.1 | 3.3 | 3.7 |
| 2.4M 6x16384 g0 | 50 | 83.4 / 83.5 / 100.3 | 93.7 | 20.0 | 56.6 | in tuner | 3.3 | 3.1 |
| 2.56M 6x16384 g0 | 50 | 81.2 / 81.2 / 99.3 | 94.0 | 18.0 | 56.6 | in tuner | 3.3 | 2.8 |
| 2.8M 6x16384 g0 | 50 | 56.2 / 56.2 / 72.6 | 67.8 | 18.0 | 24.8 | 7.1 | 3.3 | 2.6 |
| 3.2M 6x16384 g0 | 50 | 51.8 / 51.9 / 70.5 | 62.0 | 14.0 | 24.8 | 7.1 | 3.3 | 2.2 |

Findings:

- The legacy 800 ms grace lets queued transfers drain by themselves, about three transfer durations. That is most of the
  retune time. A grace of 1 or 2 ms with 4096-byte transfers gave 46 ms (both drained in about 2 ms).
- Tuner programming is then the largest part: 24.8 ms, or 56.6 ms on the combined bandwidth path used at 2.4 and
  2.56 MS/s.
- A traced run (logging adds a few ms) showed demodulator writes completing in about 1.6 ms each and tuner I2C writes in
  about 2.5 ms, each followed by a read of about 2.6 ms. Submit and task wake were tens of microseconds, so the time is
  in transfer execution. No register write was removed.
- 512-byte transfers produced stale blocks (one per hop) and are not recommended.
- Every boot logged four `EP 0 STALL` lines at start-up; retunes were unaffected.
- Sub-75 ms is reachable in this benchmark. Sub-20 ms is not: tuner, front end and FIFO alone take about 35 ms.

The benchmark's UART console could not receive commands on the Tab5; it was rebuilt with the USB-Serial-JTAG console
(`bench-tab5-console.defaults`). The failed attempt is kept as `failed-uart-console-smoke.log`.

Raw logs: `F:/Ai/OrcSDR-Temp/drv-acq-2026-12-04/bench/`.

## Sustained single-receiver throughput

`tools/rtl_stream_bench` on the same Tab5, read through `esp_rtl_sdr_read_ex`, acquisition on, no settling guard, nothing
else running (no display, DSP or Wi-Fi), so it says nothing about headroom inside OrcSDR.

**10 minutes at 2.56 MS/s, 6 transfers of 16384 bytes:** 3,071,918,080 bytes in 600.001 s (2,559,926 S/s read); driver
counters for known lost samples, gaps, read errors, short transfers, overruns, slot starvation and ring overrun all 0;
internal RAM free 402,467 bytes at every 10 s report; idle time 90.5 % on core 0 and 100 % on core 1; no disconnect, no
watchdog reset. These are host-side counters. The measured rate is 29 ppm under nominal, which this test cannot separate
from clock error, so it is not proof that no sample was lost between the tuner and the host.

**60 seconds per setting**, one boot each. Driver counters for known lost samples, gaps, read errors, short transfers,
overruns, slot starvation and ring overrun were 0 in every run.

| Rate, transfers | Read S/s | Against nominal | Core 0 / core 1 idle | Internal free | PSRAM free |
|---|---|---|---|---|---|
| 240k 3x32768 | 239,991 | -38 ppm | 99.0 / 100 % | 402,491 | 33,156,388 |
| 240k 4x4096 | 239,991 | -38 ppm | 98.4 / 100 % | 484,403 | 33,357,016 |
| 960k 6x16384 | 959,967 | -34 ppm | 96.4 / 100 % | 402,467 | 33,156,160 |
| 2.048M 6x16384 | 2,047,932 | -33 ppm | 92.4 / 100 % | 402,467 | 33,156,160 |
| 2.4M 6x16384 | 2,399,919 | -34 ppm | 91.1 / 100 % | 402,467 | 33,156,160 |
| 2.56M 6x16384 | 2,559,914 | -34 ppm | 90.6 / 100 % | 402,467 | 33,156,160 |
| 2.56M 4x32768 | 2,559,909 | -36 ppm | 91.3 / 100 % | 369,715 | 33,025,240 |
| 2.8M 6x16384 | 2,799,904 | -34 ppm | 89.6 / 100 % | 402,467 | 33,156,160 |
| 3.2M 6x16384 | 3,199,892 | -34 ppm | 88.2 / 100 % | 402,467 | 33,156,160 |

The shortfall is about the same at every rate, which looks like a clock offset rather than dropping data. 3.2 MS/s was
only run for 60 s. Disconnect and recovery were not tested.

Raw logs: `F:/Ai/OrcSDR-Temp/drv-acq-2026-12-04/stream/`.

A first 60 s run (240 kS/s, 3x32768) failed: the board panicked in the second-stage bootloader straight after the reset
that followed flashing, and the USB port dropped. Its log is kept.

## OrcSDR scanner, previous path against metadata path

COM17 Tab5, range 444.95 to 445.05 MHz in 12.5 kHz steps (9 channels), cabled, nothing transmitting, one 60 s run per
row on one build. "Previous" is `metadata=0 grace=0 32768x3`: the earlier timing rule on the new driver. It matches the
earlier measurement on the previous driver (443 to 447 ms per visit with reuse off, 211 to 235 ms with reuse on).
"Listening" is IQ pairs given to the decoders divided by 240,000 per second. Ring drops, losses and gaps were 0 in
every run.

| Setting | Reuse | ms per visit | Visits per minute | Listening | Request to first IQ, med / p95 | Request to guard passed, med / p95 |
|---|---|---|---|---|---|---|
| previous | off | 446 | 135 | 39 % | not available | not available |
| metadata, grace 0, 3x32768 | off | 577 | 104 | 42 % | 308 / 311 ms | 377 / 380 ms |
| metadata, grace 2, 4x16384 | off | 323 | 186 | 69 % | 83 / 94 ms | 118 / 128 ms |
| previous | on | 233 | 258 | 75 % | not available | not available |
| metadata, grace 0, 3x32768 | on | 263 | 228 | 71 % | 312 / 323 ms | 380 / 392 ms |
| metadata, grace 2, 4x16384 | on | 224 | 268 | 89 % | 82 / 94 ms | 117 / 129 ms |

- Metadata with the legacy drain is **slower** than the previous rule (29 % longer visits with reuse off): it waits for a
  block wholly past the guard, and with 32 KB transfers that is the second 68 ms block.
- With a 2 ms drain grace and 16 KB transfers, visits are 28 % shorter than before with reuse off, 4 % shorter with
  reuse on, and the share of time spent listening rises from 39 to 69 % and from 75 to 89 %.
- Old-centre blocks reached the gate and were rejected in every metadata run (19 to 43 per minute). What the previous
  rule did with such blocks was not measured; there is no RF witness here.
- These are quiet channels. They measure speed, not reception.

### Internal memory

| Free internal RAM after stream start | Total | Largest DMA block |
|---|---|---|
| metadata off | 35.6 KB | 15.9 KB |
| metadata on, driver as merged | 18.4 to 18.7 KB | 216 bytes |
| metadata on, with the driver fix below | 33.8 KB | 15.9 KB |

The merged driver reserved 17,120 bytes of internal RAM, almost all of it the 64-entry queue that only read delivery
uses. DMA-capable free memory fell to about 1 KB; in one run OrcDial's start-up then retried endlessly, and in an
earlier run the board once stopped accepting serial input (cause not established). Fixed with a driver commit,
`ba20ba3` on top of the merge, which allocates the queue apart from the internal block (23/23 driver host tests pass).
The stream test results above predate that commit; it does not change the callback path OrcSDR uses.

## Other dashboards with the faster setting

The settings apply to the whole application, so `RTL_DSP STATS` was read on other screens, about 32 s per screen, once
per setting, no antenna.

| Screen (rate) | Previous: IQ drops / driver overruns | grace 2, 4x16384: IQ drops / driver overruns | DSP load |
|---|---|---|---|
| FM (2.4M), Airband (2.4M), CB (2.4M) | 0 / 0 | 0 / 0 | same: 45, 30, 36 % |
| Weather (2.56M) | 0 / 0 | 0 / 0 | 43 and 44 % |
| LoRa (960k), POCSAG (960k) | 0 / 0 | 0 / 0 | 36 and 37 %, 48 and 49 % |
| ADS-B (2.048M) | 6 / 0 | 12 / 2 | 12 % both |

The ADS-B counts are cumulative since the stream started and did not grow over a further 30 s, so they arose while the
screen was opening. The faster setting had more of them, in one observation. `RTL_UI OPEN P25` left the ADS-B stream
running, so P25 was not covered. Not covered at all: rtl_tcp, FT8, SSTV, AIS, ACARS, SD recording.

## Digital voice reception and discovery after the change

**Not measured.** There is no conducted before-and-after catch comparison yet, so no discovery rate, decoder sync
failures, missed transmissions or RF witness latency. Host tests of the production decoders and scanner pass. CPU use of
the scanner screen and USB disconnect and recovery were not measured either.

The comparison was attempted on 2026-12-05 over the owner-confirmed conducted path (TX1, cable, 30 dB attenuator,
dongle) and stopped in its four-call check, both times on the previous setting:

| Attempt | Calls finished | Result |
|---|---|---|
| 1 | 1 (invalid) | not caught, no decoder events; the transmit reported a link error and about twice the planned time on air |
| 2 | 1 | 6.36 s call caught and identified (146 decoder events); the second call's transmit failed |

Both failures were the PC's link to the PlutoSDR (`ERROR: READ LINE: -32`, then `TransmitRefused` with the transmitter
silenced). Afterwards Windows was logging that the PlutoSDR USB network adapter "stopped responding" and was resetting
it, and about half of all pings to the board failed. A read of the board then showed both transmit attenuators at
89.75 dB, the transmit LO powered down and the DDS scales at zero. One call is not a measurement. The sample rate and
filter were not restored by the tool; a PlutoSDR restart clears them.

A third attempt followed a PlutoSDR restart the same morning. The link answered all 172 pings just after the restart,
then stopped answering within about three minutes, before the tool could open the board. No call was transmitted. On
the PC the PlutoSDR sits behind an external USB hub that it shares with another RTL-SDR dongle; whether the hub is the
cause has not been tested.

A fourth run, in restartable blocks, was stopped at the owner's request after 15 calls so that the faster setting could
be tried on the device. All 15 were on the previous setting with reuse off (5 caught). There is no call on the faster
setting, so there is still no comparison. The COM17 Tab5 was then set to the faster setting over serial (stored, not the
firmware default). A 42-second scan of its first preset (seven channels, nothing on the air) made 25 visits, about
1.7 s each; the previous setting was not timed on that preset.

## Crash with the faster setting (2026-12-05)

Conducted catch comparison, reuse off, blocks of 40 calls with the same shuffled order. The block on the previous setting
completed (15 caught). The faster setting (`metadata=1 grace=2 guard=10000 bytes=16384 count=4`) restarted the Tab5 in
all three attempts at the same block, after 5, 6 and 38 calls. The core dump left by the last one:

    assert failed: _buffer_parse_bulk hcd_dwc.c:2404 (desc_status == USB_DWC_HAL_XFER_DESC_STS_SUCCESS)

in ESP-IDF's USB host controller driver (OrcSDR's recovery-patched copy), from the channel interrupt. It was decoded with
the ELF of the later git-pin rebuild, not the flashed image's own ELF; the assert text is read from the dump itself and
the line matches the decoded frame. Only the last dump survives, so the cause of the first two restarts is assumed, not
shown. The faster setting differs from the previous one in cancelling bulk transfers still in flight 2 ms after a retune
(halt, flush, clear), which is the suspected trigger; that is not established.

On the first 38 calls of the block, which both settings ran:

| | Previous | Faster |
|---|---|---|
| Calls caught | 15 | 9 |
| Calls with any decoder event | 26 | 26 |
| Mean time per visit | 473 ms | 334 ms |

11 calls were caught only by the previous setting and 5 only by the faster one. That does not show a difference in
reception, and it does not show there is none.

In a receive-only soak of `metadata=1 grace=0 bytes=4096 count=4` (no early cancel) the PC lost contact with the Tab5
once, after about six minutes: the script stopped getting replies and Windows showed the Tab5's serial port arriving
again. No boot output was captured and no new core dump was written, so this is not shown to have been a restart, and its
cause is unknown. The three restarts on the faster setting are shown by the ROM boot banner and reset reason in the
serial log.

The same soak of `metadata=1 grace=0 bytes=8192 count=4` ran 1,743 visits at about 411 ms each with no restart, but the
dongle dropped off USB about eleven minutes into the twelve (bulk transfers failed, `Enqueue URB error:
ESP_ERR_INVALID_STATE`, `usb disconnected`) and had not come back several minutes later. The soak script counted
restarts only, so its result line reports a clean run; it was not one. Whether the setting, the dongle or the cabling
caused the drop is not known. The faster-setting control and the second 4 KB soak were not run.

## Crash investigation (2026-12-05)

Receive-only soaks with the faster setting reproduced the same assert twice more, with temporary diagnostics in the
generated USB override. Panic output does not reach the Tab5's USB serial port, so the data came from the core dump: the
channel interrupt decoded as a normal completion (no halt requested), the channel was already disabled, and its
descriptor was still marked active, that is, never run. A late channel-disable left over from the previous retune's halt
would explain this; it is not proven.

An experimental change to OrcSDR's USB patch (not committed) restarts that descriptor instead of asserting and counts
the restarts (`RTL_DV_ACQ_USB bulk_restarts`). One soak: two restarts counted, no panic, but after 1,222 visits (about
6.5 minutes) the stream stopped and the Digital Voice screen showed a receiver problem; the driver logged nothing between
the last applied retune and the stop. A new stream then failed with bulk transfer errors and the dongle disconnected
25 seconds later. The restarts were not timestamped, so whether they caused the stop is not known. The change is
therefore not shown to fix anything, and the faster setting stays off.

## Firmware identity

The COM17 Tab5 runs a build of commit `a7bdfae1` without the experimental USB change: `orcsdr_tab5.bin`, 6,094,192
bytes, SHA-256 `7F8030154E66535816D9FC8E477639F13FF4A1D8522EFB63F357A0B16EB5E664` (ELF
`A547B87AF052677A3C3AAB7D91958325378F49705EB682AEE238772A4E3D4FA9`). After flashing it was on the default setting, and a
receive-only scan of the 9-channel test range ran about 2 minutes (273 visits seen in the last status) with the receiver
still receiving. The image described below was the one on the unit before the crash investigation: `orcsdr_tab5.bin`, 6,094,192 bytes, SHA-256
`7D2C5397491450085251296B18604D882CA3F4BE3D2B19873DB920CA421B8B05` (ELF
`500866126E23525F1C3FE6649CED983FE46EBD26C38F7B680D515EB3E25D158A`), built with
`apps/orcsdr-tab5/tools/build-tab5-idf.ps1` from this tree (before it was committed) with the driver at `ba20ba3`.
`compile_commands.json` shows the driver compiled from the local component directory, and the boot log prints
`acquisition metadata reserved` and `RTL_ACQ configure=ESP_OK` when metadata is on. It was flashed and answered with
`metadata=0` and 35,959 bytes of internal RAM free on the Digital Voice screen.

## Recommended configuration

Not adopted yet. The candidate is `metadata=1 grace=2 guard=10000 bytes=16384 count=4 interval=280`:

    RTL_DV ACQ SET metadata=1 grace=2 guard=10000 bytes=16384 count=4 interval=280
    RTL_DV ACQ APPLY

**Withdrawn: this setting crashed the Tab5.** The earlier advice was: make it the default only after the conducted catch test shows reception no worse than the previous setting. Guard values
other than 10 ms, 4096-byte transfers in the app, and `interval` below 280 ms were not measured in OrcSDR.

After the push, the tree was rebuilt with the git pin: the component manager resolved `esp_rtl_sdr` to `ba20ba3`, only
its entry and the manifest hash changed in `dependencies.lock`, and the driver compiled from `managed_components`. That
rebuilt image was not flashed; the unit still runs the image described above.

## Retune reliability testing (2026-12-05)

Receive-only retune ladder on the COM17 Tab5 (ESP32-P4, RTL-SDR Blog V4L, ESP-IDF 5.5.4, stock `hcd_dwc.c`; OrcSDR's existing root-port recovery patch in `hub.c`/`usb_host.c` remains applied; 9-channel range 444.95–445.05 MHz in 12.5 kHz steps, 240 kS/s, reuse off, no Pluto TX). Evidence is in `F:\Ai\OrcSDR-Temp\drv-rel-2026-12-05\`.

### Driver `e2a8504`, `metadata=1 grace=2 guard=10000 bytes=16384 count=4 interval=280` (`r16k4`): PASS (10,000 retunes)

- **10,000-retune soak:** **PASS** at 12:50:24 Pacific (`tune=10002/0`, `blocks=63295`, `gaps=0`, `loss=0`, `ring_drops=0`, `usb_errors=0`, `known_lost=0`, zero fault/disconnect/assert messages in `r16k4-serial.log`).
- At `at-8000` (last complete `RTL_DV_ACQ_PHASE` summary): `request_to_iq` min/med/p95/p99/max `178.7 / 204.1 / 215.0 / 217.7 / 218.2 ms`, `request_to_guard` med/p95/max `238.5 / 249.3 / 252.6 ms`, `drain` med/p95/max `119.0 / 133.0 / 136.2 ms`, `internal_free=33855` bytes.

### Driver `7760112`, `4x16384` 10,000-retune soak and transfer-geometry screens: PASS (receive-only)

- **`4x16384` (`r776-16k4`, 10,000 retunes):** **PASS** (`tune=10002/0`, 427.1 ms/retune, `request_to_iq` med/p95/max `204.3 / 209.8 / 218.1 ms`, `0` gaps/loss/ring drops/USB errors/faults).
- **2,000-retune geometry screens (all PASS with 0 gaps/loss/ring drops/USB errors/faults):**
  - `4x8192` (`r776-8k4`): `2,001` retunes, 330.5 ms/retune, `request_to_iq` med `124.4 ms`.
  - `4x4096` (`r776-4k4`): `2,018` retunes, **287.3 ms/retune**, `request_to_iq` med `84.4 ms`.
  - `4x2048` (`r776-2k4-b`): `2,016` retunes, 291.0 ms/retune, `request_to_iq` med `92.1 ms`.
  - `2x4096` (`r776-4k2`): `2,014` retunes, 290.8 ms/retune, `request_to_iq` med `92.3 ms`.

## Qualified P0 driver baseline (2026-12-06)

OrcSDR Tab5 full-UI app (screen/LVGL ON, app SHA-256 prefix `0C729E5A`) pinned to `esp-rtl-sdr` `fix/p0-retune-recovery-handoff` @ `6208f01ec020507ede93fe5e68ba8bd24f11d6d0` (adds `NOT_STREAMING` vs `TIMEOUT` drain-error classification, sideband recovery deferral, and `DELIVERY_READ` 50→5 ms poll latency). Hardware-verified on `COM17` Tab5 (Blog V4L, conducted PlutoSDR at `ip:192.168.1.228`, `60 dB` TX atten + `30 dB` pad, evidence in `F:\Ai\OrcSDR-Temp\p0-orcsdr-2026-12-06\`).

### Receive-only ladder (9-ch `444.95–445.05 MHz`, `240 kS/s`, `reuse=off`)

- **`4x4096` (`metadata=1 grace=2 guard=10000`):** `2,011` retunes, **284.3 ms/retune**, `request_to_iq` p50 `83.4 ms`, `0` gaps/loss/ring_drops/usb_errors/faults.
- **`4x16384` (`metadata=1 grace=2 guard=10000`):** `2,012` retunes, **427.9 ms/retune**, `request_to_iq` p50 `204.3 ms`, `0` gaps/loss/ring_drops/usb_errors/faults.

### Conducted 40-call DMR catch-rate (`seed=1`, `reuse=off`, `444.95–445.05 MHz`)

| Run | Profile | Caught & ID'd | Heard (`dmr_ev > 0`) | Median quiet visit | Stability / errors |
|---|---|---:|---:|---:|---|
| `p0-prev-off-b1` | `32768x3`, `metadata=0` | `10/40` | `24/40` | `458 ms` | `0` crashes/errors/drops |
| `p0-16k4-off-b1` | `16384x4`, `metadata=1 grace=2` | `6/40` | `25/40` | `436 ms` | `0` crashes (vs `3/3` on `7760112`) |
| `p0-4k4-off-b1` | `4096x4`, `metadata=1 grace=2` | `9/40` | **`30/40`** (`5/10` on 1.32 s calls) | **`300 ms`** (`-34%`) | `0` crashes/usb_errors/ring_drops (`loss=1` / `48,084` blocks, `known_lost=0`) |

### Conducted IQ playbacks on `4x4096` (`0C729E5A`)

- **10-station multi-mode `dv-scene-10/mix.npz`:** AUTO held DMR `445.0125 MHz` (`367` DMR ev / `32` IDs); explicit plan held YSF `445.0875 MHz` (`52` events), `0` drops/errors.
- **Real DMR capture `terra_152p685_call_cc8.cu8`:** held `445.0000 MHz` (`627` DMR ev / `20` IDs), `0` drops/errors.

### Separate P1 (`EP0 PROGRAM` + `PREPARE`) evaluation note

`esp-rtl-sdr` P1 (`research/p1-ep0-execution-engine` @ `4559794`) and `P0+P1` (`8f7f3762`) were qualified separately on Tab5 and full-UI OrcSDR (`3081AE1B`; report on `esp-rtl-sdr` branch `antigravity/p1-tab5-qualification-2026-12-06` @ `d315a61b`, `docs/research/P1_TAB5_QUALIFICATION_2026-12-06.md`). P1 is wire-equivalent and stable (`0` errors/drops), but saved `< 1 ms` per retune (`-0.74 ms` `request_to_iq` in full-UI OrcSDR) with neutral 40-call DMR catch rate (`11/40` SYNC vs `11/40` PROGRAM); it is not included in this P0 baseline.

## Known limits and open items

- High-rate dashboard screens (Home/FM/POCSAG/ADS-B) under `4x4096`, and unplug/reconnect recovery on `6208f01`, remain unverified.
- OrcSDR AUTO scanner hold-on-sync promotion remains the primary catch-rate bottleneck (`11–21` calls per `40` heard with `dmr_ev > 0` without promoting to a hold).
- Survey, capture and discovery paths other than the scanner do not read the metadata yet.
- Not provided by the driver, and not assumed here: request IDs, accepted-request timestamps, realized PLL frequency, a
  verified first-valid-sample flag, sub-20 ms retune, continuous transport.

## For the driver

1. Merge or rebase the acquisition branch over the live-rate commits.
2. Offer a USB-Serial-JTAG console setting for the retune benchmark on the Tab5.
3. Make a short drain grace the tested default, or document why 800 ms remains.
4. Look at control-transfer execution time and the combined bandwidth path at 2.4 and 2.56 MS/s.
5. Take the memory fix (`ba20ba3`), or better, allocate the read queue only in a read delivery mode.
