# Digital Voice scanning: baseline and comparison (2026-12-04)

Goal set by the owner: verified, measured improvements to scanning, to be the best available against third-party software.
**That goal is not met and not yet shown.** This page records where scanning stands, how good each number is, and what to
measure next.

## Our numbers

| What | Figure | Evidence |
|---|---|---|
| Range or MONITOR sweep, quiet channel, before the 2026-12-04 stall fix | 313 to 383 ms, 77 of 78 range and 94 of 95 MONITOR visits processed no IQ | host test, synthetic IQ |
| Same, after the fix | 623 ms average (610 to 640), every visit heard; about 1.6 channels/s | host test, synthetic IQ; Tab5 figures below |
| DISCOVER wideband pre-screen | about 0.27 s per window at 2.56 MS/s, loss-free | measured on a Tab5 2026-11-25, older firmware |

DISCOVER steps its window by 0.96 MHz (0.375 x 2.56 MS/s), so 0.27 s per window is about 280 channels of 12.5 kHz per
second. It only finds occupied channels; each one found is then decoded one at a time.

## Time for one pass over empty spectrum, 12.5 kHz channels (calculated from the figures above)

| Span | Channels | Our sequential sweep | Our DISCOVER pre-screen | A scanner at 85 channels/s |
|---|---|---|---|---|
| 1 MHz | 80 | 50 s | 0.8 s | 0.9 s |
| 10 MHz | 800 | 498 s | 3.2 s | 9.4 s |
| 24 MHz | 1920 | 1196 s | 7.3 s | 22.6 s |

For a transmission of length D on a channel visited once every pass of length T, the chance of being on it while it is up
is at most about D / T (when D < T). A 3 s call in a 10 MHz sequential sweep: under 1 %.

## On the Tab5 (COM17, 2026-12-04)

The dongle was on the Pluto cable through a 30 dB pad with nothing transmitting, so every channel was silent. About 90 s
per row, `RTL_DV STATUS` counters, one run each. "Before" is the build that was on the unit (PR 279, c26d3a5e); "after" is
this branch with `main` at c82b46d5 merged, built with `-NxdnBenchVoice`.

| Scan | Visits | IQ blocks processed | ms per visit |
|---|---|---|---|
| Range 453-454 MHz, 81 channels, before | 250 | **1** | 399 |
| Range, after | 131 | 136 | 709 |
| MONITOR, 5 entries, before | 268 | **1** | 339 |
| MONITOR, after | 99 | 461 | 941 |

The earlier build scanned without hearing: the stall is confirmed on the device and fixed there. A range pass of those 81
channels now takes about 57 s (calculated). An earlier 39-visit range run measured about 910 ms per visit from the tuner
log, so the per-visit time is not steady between runs. MONITOR processes 4.7 blocks per visit where one should decide a
quiet channel, and it dropped 24 decoder ring slices (decode worker 29 % busy since start); neither is explained.

Neighbour judgement on the device (`RTL_DV WINDOW`, 229 visits across both scans): 7.7 ms per visit (7.5 to 8.1), about
1 % of one core at these visit rates; no silent channel read as occupied (largest margin 2.3 dB against a 5 dB threshold);
channel levels 0.0034 to 0.0071 of full scale. Detection of a signal on the device is in the next section.

## Cabled catch test on the Tab5 (2026-12-04): before and after the decoder rotation fix

Pluto TX1, 30 dB pad, cable, the COM17 Tab5's dongle, receiver gain AUTO. A synthetic DMR call (6.4 s, repeating) on
445.000 MHz for 55 s per run. Level at the dongle about -72 dBm at 60 dB programmed attenuation and -92 dBm at 80 dB,
estimated from the PA figure measured at 145.5 MHz; not measured at 445 MHz.

### Before the rotation fix (build 1c6bd92e, one run each)

| Run | Visits that saw its energy on 445.000 | Holds | DMR events / identity events |
|---|---|---|---|
| Sweep 444.95-445.05 (9 channels), nothing sent | none | 0 | 0 / 0 |
| Sweep, -72 dBm | 8 (50 dB over neighbours) | **0** | **0 / 0** |
| Sweep, -92 dBm | 8 (27 dB over neighbours) | **0** | **1 / 0** |
| Parked on 445.000, -72 dBm | continuous | 1 | 1248 / 158 |
| Parked on 445.000, -92 dBm | continuous | 1 | 1203 / 147 |

The signal and the receive chain are good, and the neighbour judgement marks the busy channel every time. The range sweep
still caught nothing. The suspected cause was the AUTO decoder rotation spending the DMR turn inside the 600 ms discard
after each tune.

At -72 dBm the neighbour judgement also marked adjacent channels in some visits (445.0125 by 20 dB): a strong signal
spills into its neighbours.

### After the rotation fix (build 20c12185, same cable, signal and plan)

The AUTO decoder turns are now counted in IQ processed on the current visit, not in time since the tune.

| 9-channel sweep run | Visits | Holds | DMR events / identity events | Status samples in HOLD |
|---|---|---|---|---|
| Nothing sent | 89 | 0 | 0 / 0 | none |
| -72 dBm, run 1 | 24 | 1 | 907 / 110 | 17 of 29 |
| -72 dBm, run 2 | 24 | 1 | 912 / 111 | 17 of 29 |
| -92 dBm, run 1 | 24 | 1 | 992 / 121 | 19 of 29 |
| -92 dBm, run 2 | 15 | 1 | 1208 / 150 | 24 of 29 |

The sweep now stops on the signal and decodes it in all four runs with a transmission, with no decoder ring drops. The
first DMR event came 8.6 to 9.0 s after the transmit tool was launched; that includes the Pluto's setup time and how long
the sweep took to reach the channel, so it is not a detection time. One further -92 dBm run was lost to a serial
authentication timeout (the scanner's counter showed one hold afterwards) and is not in the table.

What this does not show: the test call repeats with 0.3 s gaps for 55 s, so one hold covers the whole run. It is not a
catch rate for short or occasional calls. One dongle, one frequency, one protocol, estimated levels, and no other scanner
was fed the same signal.

## Short calls: how often the range sweep catches one (Tab5, cabled, 2026-12-04)

`tools/dmr_pluto/catch_rate.py`: 9-channel range sweep 444.95-445.05 MHz (median 804 ms per visit, about 7 s per pass), AUTO
decoders, one synthetic DMR call per trial at a random point in the sweep, 30 trials per length in shuffled order, 60 dB
programmed attenuation (level estimated as above; the 600 kS/s filter path may sit about 6 dB lower). A catch is a rise of the
scanner's hold counter within 3 s after the call.

| Time on air | Caught | 95 % interval | Missed: DMR decoder heard nothing | Missed: DMR events but no hold |
|---|---|---|---|---|
| 1.32 s | 2 of 30 (7 %) | 2-21 % | 28 | 0 |
| 2.04 s | 3 of 30 (10 %) | 3-26 % | 24 | 3 |
| 3.48 s | 4 of 30 (13 %) | 5-30 % | 18 | 8 |
| 6.36 s | 12 of 30 (40 %) | 25-58 % | 6 | 12 |

No holds with nothing on the air, no decoder ring drops, every transmission completed; every catch also gave an identity.
**This replaces the impression left by the "4 of 4 runs" above**, which used a call repeating for 55 s: ordinary single calls
are mostly missed.

Two separate losses: the sweep is not on the channel (1 pass in about 7 s, so a short call is often never visited), and, in 23
of the 99 misses, the DMR decoder saw the call but the scanner did not hold. A hold needs an integrity-checked event, and in
AUTO the DMR decoder gets one 300 ms turn per visit, less than the 360 ms of a voice superframe; many catches came as the call
ended, which fits the terminator being the easy proof. That explanation is not proven. Keeping the DMR decoder on the channel
once it sees sync would at most recover those 23 (to 44 of 120); the rest needs fewer or shorter visits.

## Ten stations at once: Tab5 and a third-party decoder (2026-12-04)

The scene of `tools/dv_pluto/README.md` (ten made-up stations, 25 kHz apart, on a real 445 MHz background that is essentially noise),
cabled into the COM17 Tab5 at 60 dB programmed attenuation (about -95 dBm per station, estimated), 55 s per run, one run each.

| Tab5 run | What the range sweep did |
|---|---|
| AUTO | Held once, on 445.0125 (DMR, station 2), and stayed for the rest of the transmission |
| Decoders forced to YSF and D-STAR | Held once, on 445.0875 (System Fusion, station 2), and stayed |

**This does not score a sweep.** The scene repeats every 6.99 s and the hold time is longer than the gap, so the first station caught keeps the
scanner. It shows that both runs identified one real station and that a busy repeating channel hides every other one until the operator moves on.
NXDN decoders processed nothing in the AUTO run: the empty channels before and after the transmission were left early as quiet, and the rest of
the time was the DMR hold.

On the empty channels after the transmission, a visit took about 0.77 s and about 70 percent of its IQ blocks were discarded as settle time
after the tune (block counters, 8 visits). The discard is a fixed 600 ms. How soon samples are really clean after a retune is not measured.

The same stations, cut out of the buffer, FM-demodulated on the PC by an ideal discriminator and given to DSDcc (third party, GPL, run
separately; no RF, so this compares identity reading, not sensitivity or scanning):

| Station | DSDcc |
|---|---|
| DMR 1 (CC1 TS1) | voice on slot 1, colour code 1; no IDs printed |
| DMR 2 (CC7 TS2) | voice on slot 2, colour code 7, 1002002 > 2002 |
| System Fusion 1 and 2 | both callsign pairs read |
| NXDN96 | 3002 > 4002, RAN 12 (only with the input at half level) |
| NXDN48 | sync only, no identity (DSDcc calls its NXDN support detection only) |
| D-STAR 1 and 2 | header sync, text unreadable at the levels tried. Our own host check reads both headers; which side is wrong is not known |
| P25 1 and 2 | not supported by DSDcc |

## How long a retune really takes (Tab5, cabled, 2026-12-04)

`RTL_DV SETTLE` on the COM17 Tab5 (build c835f523), one steady synthetic carrier at 445.030 MHz (about -81 dBm at the dongle, estimated),
range sweep of 445.0000 to 445.0375 in 12.5 kHz steps, 27 complete retunes in one 55 s transmission.

| After the tune request | What arrived |
|---|---|
| 0 to 17 ms | at most one block, still on the old centre |
| 17 ms to about 240 ms | nothing: the stream pauses |
| 241 to 315 ms (median about 300) | first block on the new centre; only its first 8.5 ms (one part of eight) is unclean |
| later | every part of every block clean |

The Digital Voice radio discards blocks until 600 ms, so about 5 clean blocks (about 340 ms) are thrown away on every visit. If they were
used, an empty-channel visit might fall from about 0.77 s to about 0.45 s. That is an estimate: no changed discard rule has been built or
measured. A shorter fixed time is risky on its own: if the receiver loop applied a retune late, old-centre blocks would be taken as the new
channel's. Waiting for the pause (the first block after a long gap), or for the receiver to report the retune applied, would avoid that.
Measured with this dongle and at 240 kS/s only. The rule now built (`dv_settle.hpp`) opens at the end of the pause, drops the first 1/8
of that block, and keeps the 600 ms wait wherever no pause is seen.

**With that rule on the Tab5** (build 2aa8264f, same carrier and sweep, 45 visits): first block on the new centre 249 to 389 ms after the
request (median 258); discarded blocks per retune fell from about 6.15 to about 0.31. A visit with the signal present fell from about
1.23 s to about 0.92 s (estimated from block counts, not timed). A delivery stall of 150 ms or more that coincided with a late retune
could still admit old data; none was seen.

## A running retune rounds the centre to 5 kHz (confirmed on the Tab5, 2026-12-04)

Digital Voice tunes 60 kHz below the channel. On a running stream `request_hot_retune_for` rounds that centre down to a 5 kHz step
(`kRtlHotRetuneQuantHz`), and the decoders still assume exactly 60 kHz. The serial log showed `lo=444950000` where 444952500 was asked for,
and the carrier moved by about 10 kHz, not 12.5 kHz, between neighbouring channels:

| Channel MHz | Carrier measured | With exact tuning |
|---|---|---|
| 445.0000 | +89587 Hz | +90000 Hz |
| 445.0125 | +79703 Hz | +77500 Hz |
| 445.0250 | +64763 Hz | +65000 Hz |
| 445.0375 | +54654 Hz | +52500 Hz |

So every channel whose centre is not a multiple of 5 kHz (half of a 12.5 kHz raster) is received about 2.5 kHz off. Strong cabled signals
on such channels have still been decoded. The cost in sensitivity and catch rate is not measured.

**Fixed** (an app that tunes for itself now sends its centre unrounded) and measured on the Tab5 with the same carrier: the centres are
exactly 444952500 and 444977500 Hz, and the carrier error on those channels went from about +2.2 kHz to about -0.2 kHz. Channels that
were never rounded read -414 Hz (445.0000) and -238 Hz (445.0250): the remaining offset of this carrier and dongle.

## Short calls after the two retune fixes (Tab5, cabled, 2026-12-04, incomplete run)

Same `catch_rate.py` settings and the same shuffled call order, build 2aa8264f. **The run stopped after 60 of 120 calls** because the
harness got no complete status from the Tab5 for 15 s; the cause is not known (the Tab5 answered the cleanup commands that followed).
No idle holds, no decoder ring drops, every transmission completed.

| Time on air | After (60 calls) | Before, the same first 60 calls | Before, all 120 calls |
|---|---|---|---|
| 1.32 s | 2 of 16 | 0 of 16 | 2 of 30 |
| 2.04 s | 3 of 16 | 0 of 16 | 3 of 30 |
| 3.48 s | 3 of 14 | 0 of 14 | 4 of 30 |
| 6.36 s | 7 of 14 | 7 of 14 | 12 of 30 |
| All | 15 of 60 (25 %) | 7 of 60 (12 %) | 21 of 120 (18 %) |

- Measured: median time per quiet visit fell from 804 ms to 457 ms.
- Measured: the DMR decoder produced events in 31 of 60 calls, against 17 of the same 60 before.
- **Not established: a higher catch rate.** 15 against 7 gives p = 0.10 (Fisher), and against all 120 earlier calls p = 0.24. The other
  60 calls, or a fresh full run, are needed.
- 16 of the 45 misses had DMR events and no hold, including all 7 missed 6.36 s calls: seeing a call and not holding it is now a large
  separate loss.

## Window reuse: sweeping inside the captured window (off by default)

`RTL_DV REUSE ON` (off after every start of the app). During a range sweep, a channel 12.5 to 90 kHz from the tuned centre is selected
by moving the channelizer, with no retune and no settle; a new window is placed with the asking channel near its lower edge. Not used by
DISCOVER, captures, replays or while IQ recording is on.

| 1 MHz of spectrum | Channels | Hardware retunes (calculated by the host test) |
|---|---|---|
| 6.25 kHz raster | 160 | 13 |
| 12.5 kHz raster | 80 | 12 |
| 25 kHz raster | 40 | 5 |

Every channel still gets its own listening time, so this removes retune cost, not listening.

**Timed on the COM17 Tab5** (build 701e3c04, nothing transmitted, 45 s per run, off and on alternated twice):

| Range sweep, 12.5 kHz | Quiet visit, reuse off | Quiet visit, reuse on | IQ taken in per visit, off / on |
|---|---|---|---|
| 9 channels (444.95-445.05) | 447, 443 ms | 235, 234 ms | 165, 168 / 177, 176 ms |
| 81 channels (444.5-445.5) | 447, 435 ms | 211, 214 ms | 160, 152 / 172, 174 ms |

No holds, sample loss, gaps or decoder ring drops in any run. One pass of the 81 channels falls from about 36 s to about 17 s
(calculated from the per-visit times). The time saved is retune pause; listening per visit did not shrink.

**Window positions** (same build, steady carrier at 445.000 MHz on the cable, about -81 dBm at the dongle estimated, two runs each):

| Carrier's position from the tuned centre | Channel level, relative to the retuned +60 kHz case |
|---|---|
| -87.5 kHz | +0.1 dB |
| -37.5 kHz | -0.3 dB |
| -12.5 kHz | +0.2 dB |

Empty channels read the same level at every position, including those next to the centre. A rising sweep only ever uses the lower side
of a window: the channel on the centre cannot be served, forces a retune, and starts the next window there. That is why a 12.5 kHz
raster gets about 7 channels per retune and not 14. Serving the centre channel (a software DC removal) is untried.

**Cost of the neighbour-channel FFT judgement on the Tab5** (`RTL_DV WINDOW`, 8 x 1024-point FFT of one block): 7.7 to 7.8 ms mean,
8.1 ms at most. That is about 11 % of one core if run on every 68 ms block.

### Short calls after the two retune fixes, complete run (reuse off, build 701e3c04)

This replaces the incomplete 60-call run above. All 120 calls, same order as the first run; no idle holds, no decoder ring drops.

| Time on air | Before the fixes | After the fixes |
|---|---|---|
| 1.32 s | 2 of 30 | 1 of 30 |
| 2.04 s | 3 of 30 | 7 of 30 |
| 3.48 s | 4 of 30 | 5 of 30 |
| 6.36 s | 12 of 30 | 14 of 30 |
| All | 21 of 120 (18 %) | 27 of 120 (23 %) |
| Calls with any DMR decoder event | 44 | 63 (p = 0.02) |
| Median quiet visit | 804 ms | 454 ms |

**The catch rate is not shown to have improved** (p = 0.42). The sweep meets more calls (measured), but 36 of the 93 misses had
decoder events and no hold: turning a call that is seen into a hold is now the larger weakness beside sweep time.

### Catch test with reuse on: a failure (build 701e3c04, 2026-12-04)

Same `catch_rate.py` settings, call order and cable as the earlier runs, `--reuse on`, all 120 calls.

| | Reuse on | Earlier run without reuse (before the two retune fixes) |
|---|---|---|
| Caught | **2 of 120** | 21 of 120 |
| By length 1.32 / 2.04 / 3.48 / 6.36 s | 0 / 2 / 0 / 0 of 30 | 2 / 3 / 4 / 12 of 30 |
| Calls during which the DMR decoder reported any event | 85 of 120 | 44 of 120 |
| Median quiet visit | 243 ms | 804 ms |

The faster sweep met the call about twice as often and almost never held it. Cause found afterwards in the code: a channel selected
without a retune is sampled in the same loop pass, and the decoder rotation was then judged on the previous channel's listening
count; if that was 300 ms or more, the new channel's DMR turn was skipped. The channel below the test frequency hears the
transmitter's edge and listens long. A host simulation of the production radio, scanner and rotation
(`dv_reuse_radio_tests.cpp`) skipped the turn on 38 of 95 visits to the signal channel before the fix and on none after. The host
simulation still caught every 6.36 s call even with the fault, so **that the fault explains all of the device result is not
established**; the run has to be repeated on the fixed build.

## Passing quiet channels on the window's spectrum (built, host tested, not run on a device)

`RTL_DV REUSE JUDGE` (off after every start). One spectrum per 68 ms block (8 x 1024-point FFT spread over the block) judges every
raster channel within 90 kHz of the centre, on both sides and on the centre itself (its +-600 Hz bins left out). A channel is passed
without a visit only if it stayed under 5 dB above the floor in every one of the last blocks (at least 2, up to 6); each verdict is
used once per 2 new blocks. Everything else is visited as before. Measurement width follows the raster (6.25 to 12.5 kHz).
`ui/dv_window_judge.hpp`, `tests/digital_voice_live/dv_judge_tests.cpp`: synthetic 4-level FSK in flat noise, two blocks per window,
200 windows per row.

| Signal, SNR in 12.5 kHz | Sent to a visit, continuous | Sent to a visit, DMR-like burst (27.5 of 60 ms) |
|---|---|---|
| 0 dB | 0 % | 0 % |
| 3 dB | 69 % | 2 % |
| 6, 9, 12 dB | 100 % | 100 % |

Empty channels not passed: 0.0 % in these runs. A sweep of 80 empty 12.5 kHz channels in the host model needed 6 hardware retunes,
listened to 6 channels and passed 74. With the Tab5 figures above (about 0.45 s for a visit that retunes) such a pass **might take
about 3 s instead of 17**: a calculation, not a measurement. Not known on a device: the real noise shape and DC spike (above all on
the centre channel), the cost in the receive path (the same FFT measured 7.7 ms per block in the probe), images, and how a strong
neighbour reads. Weak signals below about 6 dB are passed, as the present quiet rule also leaves them.

## Next-generation acquisition driver (Tab5, quiet channels, 2026-12-05)

9 channels, 444.95 to 445.05 MHz, one 60 s run per row, no ring drops or losses. Full method, other measurements and
limits: `DV_DRIVER_ACQUISITION_INTEGRATION.md`.

| Setting | ms per visit, reuse off / on | Listening, reuse off / on | Request to guard passed (median) |
|---|---|---|---|
| previous timing rule (default) | 446 / 233 | 39 / 75 % | not available |
| metadata, old drain, 3x32768 | 577 / 263 | 42 / 71 % | 377 / 380 ms |
| metadata, grace 2 ms, 4x16384 | 323 / 224 | 69 / 89 % | 118 / 117 ms |

Speed only: reception with the new settings has not been verified over RF.

## Third-party figures (reported by others, none measured by us)

| Product | Reported figure | Source and caveat |
|---|---|---|
| Uniden BCD436HP (hardware) | 85 channels/s | [manual page listing](https://www.manualowl.com/m/Uniden/BCD536HP/Manual/403134?page=96), seen through a search summary |
| SDR# Frequency Manager + Scanner v1.31 | 161 channels/s average | [rtl-sdr.com](https://www.rtl-sdr.com/sdrsharp-frequency-manager-scanner-v1-31-update/), the author's PC, old release |
| rfscan (PC, R828D, 2.4 MS/s) | about 20 MHz/s; 28 MHz/s on a Raspberry Pi 4 | [project page](https://rfscan.sq1kw.info/), energy detection, author's figure |
| RTLSDR-Airband scan mode | 5 frequencies/s | [project issue 39](https://github.com/szpajder/RTLSDR-Airband/issues/39) |
| SDRTrunk, trunk-recorder | no scan inside the captured bandwidth: channels there are processed at the same time | [SDRTrunk tuners wiki](https://github.com/DSheirer/sdrtrunk/wiki/Tuners), [trunk-recorder](https://github.com/robotastic/trunk-recorder/); needs a PC, wider spans need more tuners |

These are different jobs (energy search, stored-channel scan, continuous multichannel decode) on different hardware. Compare
rows only after running the same test signal into each.

## Where that leaves us

- The sequential sweep is far behind every figure above.
- The DISCOVER pre-screen is in the range of those products for finding occupied channels in empty spectrum, on one old
  measurement. Detection probability and false hits against them are unmeasured.
- Decoding is one channel at a time. Software that decodes every channel in its bandwidth at once will miss fewer calls.

## Neighbour-channel sensing prototype and the current quiet rule (host, 2026-12-04)

`tests/digital_voice_live/dv_window_tests.cpp`, synthetic 4-level FSK in flat Gaussian noise, one 34 ms block per
judgement, 300 trials per row, three noise levels (1, 3 and 8 LSB per component). SNR is in 12.5 kHz. The prototype
(`ui/dv_window_sense.hpp`) is **not wired into the firmware**.

| | Prototype, 7 dB margin | Prototype, 5 dB margin | Quiet rule now (floor-relative) | Quiet rule before |
|---|---|---|---|---|
| Noise alone read as occupied | 0 % | 0 % (channel under test) | 0 % | 0 %; 100 % at 8 LSB before the rounding fix |
| Signal always found (99 % or more) from | 9 dB | 6 dB | 6 to 9 dB | 12 dB at 1 LSB, 3 dB at 3 LSB, 0 dB at 8 LSB |
| At 6 dB | 18 to 72 % | 100 % | 92.7 to 100 % | 0 % at 1 LSB, 100 % at 3 and 8 LSB |
| At 3 dB | not found | not tabulated here | not found | 0 % at 1 LSB, 100 % at 3 and 8 LSB |

The earlier rule's sensitivity moved with the noise level; the floor-relative rule's and the prototype's do not. The
trade: at the two higher noise levels the earlier rule also stayed on signals of 0 to 3 dB that the new one skips.
Whether either of our decoders can use a signal that weak is not measured.

Retunes for one pass over empty spectrum (time at 623 ms per tune, calculated):

| Channels | Prototype tunes | Prototype pass | Sequential pass |
|---|---|---|---|
| 800 at 12.5 kHz (10 MHz) | 70 | 44 s | 498 s |
| 400 at 25 kHz (10 MHz) | 50 | 31 s | 249 s |

That is 8 to 11 times fewer retunes, still well behind the DISCOVER pre-screen's 3.2 s, which changes the sample rate.
Unmeasured: usable bandwidth of a 240 kS/s window (±100 kHz assumed), the DC spike, images, strong-signal splatter.

## The quiet rule on recorded IQ (2026-12-04)

Seven recordings from the dev Tab5 with an RTL-SDR Blog V4L (AGC), 152 to 463 MHz, cut into 240 kS/s windows by
`tools/dv_scan_realiq.py`. They hold third-party transmissions, so they are private and only energy statistics are used.
This is not the device's own 240 kS/s chain. "Busy" is a channel whose median power is 10 dB or more over the quiet
channels; "quiet" is one that almost never shows energy.

Empty channels read 0.001 to 0.010 of full scale. The earlier rule treated everything up to at least 0.009 as quiet, so
it skipped real signals. Share of visits skipped as quiet:

| Capture | Quiet channels: before | Quiet channels: now | Busy channels: before | Busy channels: now |
|---|---|---|---|---|
| 152.097 MHz | 100 % | 96.1 % | 0 % | 0 % |
| 159.000 MHz | 99.4 % | 90.6 % | none busy | none busy |
| 453.000 MHz | 99.7 % | 98.8 % | 46.1 % | 0 % |
| 454.800 MHz | 100 % | 100 % | 0 % | 0 % |
| 460.950 MHz | 100 % | 99.0 % | 6.7 % | 0 % |
| 463.190 MHz | 100 % | 99.0 % | 40.0 % | 40.0 % |
| 463.250 MHz | 100 % | 99.0 % | 100 % (1 channel) | 0 % |

"Before" includes the rounding fix below (without it the 159 MHz figure was 88.7 %). The one busy channel at 463.190 MHz
is skipped 40 % of the time by both; the prototype's rule also sees it in only 72.5 % of blocks, so it is probably not
transmitting throughout, which is not confirmed. The price: quiet channels that are no longer skipped get the longer
listen, from nothing at 454.8 MHz to about 9 % of quiet visits at 159 MHz (about 8 % on that pass time, calculated).
The 6 dB ratio and the learning rates were chosen on these same recordings from one dongle and one site.

**Two defects in the earlier rule, both fixed:** its noise floor was a whole-number average that rounded down, so it
never rose unless a level was 16 or more above it; and it could not fall below an absolute level that sat above real
signals. The floor-relative rule learns from the sweep itself: the first 4 visits of a new sweep or band are listened to
in full, then a channel is quiet within 6 dB of a floor that falls quickly and rises by at most 1/64 per visit.
MONITOR keeps its earlier rule (with the rounding fix): a stored-channel list is mostly busy channels, so it cannot
supply its own floor.

Host figures for 8 range channels of quiet synthetic noise over 30 s, including those first 4 visits: 676 ms per
channel on average (623 ms before this change).

## MONITOR skips channels that carry signals (found 2026-12-04, not fixed)

MONITOR's quiet rule skips anything up to its floor plus 0.006 of full scale (0.014 at the least), and a stored list is
mostly busy channels, so it cannot learn a relative floor from itself. Judging the tuned channel against the 12.5 kHz
neighbours inside the same 240 kS/s block (`own_margin_db`, 5 dB) needs no floor and no history. Share of visits to busy
channels skipped as quiet:

| Capture (MONITOR list of its busy channels) | Present rule | Neighbour judgement |
|---|---|---|
| 152.097 MHz | 100 % | 0 % |
| 453.000 MHz | 58.8 % | 0.9 % |
| 454.800 MHz | 49.4 % | 0 % |
| 460.950 MHz | 50.0 % | 0 % |
| 463.190 MHz | 27.5 % | 27.5 % (probably not transmitting throughout) |
| 463.250 MHz | 100 % | 0 % |

With as many quiet channels added to each list the present rule still skips 1 to 100 %. The recorded-IQ neighbour figure
uses the tool's own window cut, not a block centred 60 kHz below the channel; the host test does use that tune
(synthetic, all-busy list): at the lowest noise level the present rule skips a 20 dB signal in 99.3 % of visits, the
neighbour judgement finds every signal from 6 dB and reads all noise-only blocks as quiet, at all three noise levels.

Not wired into the firmware: it needs an 8 x 1024-point FFT on the first block of each visit, whose cost on the Tab5 is
not measured. The other choice is to drop the quiet skip in MONITOR: no channel is then skipped on level, and a quiet one
takes 810 ms instead of 623 ms (host, 8 channels), about 30 % longer per round.

## Ways to improve, largest first

1. **Neighbour channels without retuning.** One settled 240 kS/s window holds about 14 channels of 12.5 kHz. Judge their
   energy from the same blocks and retune only past the window. Up to about 10 times fewer retunes on contiguous ranges.
   Can be built and measured on the host.
2. **Shorter discard after a tune.** The radio drops 600 ms of IQ after every retune; the pre-screen allows 120 ms. Needs a
   Tab5 measurement of how long old-centre IQ really arrives.
3. **Range scans use the pre-screen first.** The largest gain in the table, and a change in how RANGE behaves: owner's decision.
4. **Decoder rotation inside the discard window**: fixed and shown on the device (cabled catch test above).
5. **Pre-screen time per window.** 0.27 s measured, of which 120 ms is settle. The rest needs a timing breakdown on a Tab5.

## Measurements still needed on a Tab5

- Cabled bursts of known length (catch rate against duration), and a PC scanner fed the same signal.
- Why MONITOR does not leave a silent channel on its first block, and where its ring drops come from.
- Time from an accepted retune to the first block that belongs to the new centre; DISCOVER window time on this build.
