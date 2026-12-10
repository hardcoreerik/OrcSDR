# DMR conducted test harness (Pluto -> cable -> Tab5)

Receive-chain test with a **known** DMR call, so a test does not depend on live traffic. The Pluto transmits through a cable and attenuators
into the receiver. **Nothing here radiates.** Never connect an antenna to the Pluto TX port. Receive-only on the Tab5 side.

## What exists (all built and checked 2026-11-24)

| File | Job |
|---|---|
| `dmr_gen.py` | Builds a BS-mode DMR call (voice LC header x3, N voice superframes with embedded LC, terminator, other slot idle) as 4FSK at 4800 baud from 72-bit AMBE+2 frames in a text file. No voice encoder: content is whatever frames you give it (`test_frames_18.txt` = 18 frames, 3 speech + 15 silence, from our own recorded capture). Writes a label (ids, colour code, slot, every frame sent, SHA-256). |
| `cu8_loopback.py`, `loopback_test.sh` | **No-RF proof.** Converts the call to a 240 kS/s CU8 (corpus layout) with optional noise and decodes it with the production chain. Result: 144 of 144 frames identical at clean, +30 ... +3 dB; 126 at 0 dB; 36 at -3 dB (wideband SNR over 240 kHz). A software reference curve for weak-signal work. |
| `pluto_tx.py` | Transmit through OrcAnomaly's safety layer (any frequency the board tunes, cabled only; attenuation floor 20 dB with readback, silence on every exit, 60 s bound). Refuses unless the wiring is stated and the expected level at the receiver is below -20 dBm. `--dry-run` needs no Pluto. |
| `catch_rate.py` | Short-call catch rate of the Tab5 range sweep: single calls of 1.3, 2.0, 3.5 and 6.4 s at random times, one trial per call, counted from the scanner's hold counter. Same cabled-only refusals as `pluto_tx.py`; needs the Tab5's serial port and UI key. Restores the scan plan and splash gate, silences the transmitter. |
| `inject.py` | Record-then-mix: capture RX1, add calls (any 48 kS/s `.npz` from `dmr_gen.py`, `../dv_pluto/dv_modes.py` or `nxdn_gen.py`) at a stated offset, start time and SNR, play the result with `pluto_tx.py --chip-fir`. |
| `tab5_loop_test.py` | Tab5 side: tune 915.0 MHz, hold, development captures on, sample the voice counters, score against what was sent. |
| `sweep.py` | Attenuation ladder: for each step the Pluto sends calls while the Tab5 scores them. |

Default test channel is **915.000 MHz** so any stray leakage stays inside an unlicensed band at very low level. LO sits 150 kHz below the carrier
(feedthrough), image 300 kHz below.

## Expected result per call (default call)

8 qualified groups, 144 frames (24 speech + 120 silence), 0 errors, identity 4106008 > 6011885, colour code 8, TS1. The Tab5 speech file
(`/orcsdr/recordings/dmr_*_ts1_4106008.wav`) and, at weak levels, an IQ capture (`/orcsdr/captures/dviq_*_915000.cu8`) are saved when the dev toggles are on.

## Before ANY transmission (checklist, every time)

1. Pluto TX1 -> attenuator(s) -> SMA cable -> RTL-SDR (V4L) antenna input. **No antennas on either end.** Unused Pluto TX2 terminated.
2. Say what is in the chain (pad value, cable, which dongle). The scripts take it on the command line and refuse without it.
3. Expected level at the receiver (printed by `pluto_tx.py`): PA about +19 dBm at 0 dB, waveform 6 dB under full scale, minus programmed
   attenuation, minus the pad. Start at 60 dB programmed + 30 dB pad = about -77 dBm. The RTL-SDR must see far below +2.5 dBm.
4. The Pluto is not reachable at 192.168.2.1 or 192.168.1.228 right now: connect it and pass its real address with `--uri ip:<address>`.
5. Disk or SD-card writes on the Pluto are done by you, not by Claude.

## Tonight (suggested order)

```
# 1. regenerate and prove it in software (no RF)
python tools/dmr_pluto/dmr_gen.py --frames tools/dmr_pluto/test_frames_18.txt --src 4106008 --dst 6011885 --cc 8 --slot 1 --superframes 8 --out call.npz
sh tools/dmr_pluto/loopback_test.sh build/dv-voice/dv_voice_replay          # expect EXACT
# 2. dry run the transmit plan (prints level, SHA, refusals; sends nothing)
python tools/dmr_pluto/pluto_tx.py call.npz --chip-fir --dry-run --atten-db 60 --physical-pad-db 30
# 3. one real conducted call, strong, to prove the chain end to end
python tools/dmr_pluto/pluto_tx.py call.npz --chip-fir --atten-db 60 --physical-pad-db 30 --wiring "TX1 -> 30 dB pad -> SMA cable -> V4L" --seconds 20 --uri ip:<pluto> --yes-conducted-no-antenna
#    (second terminal, started first)   python tools/dmr_pluto/tab5_loop_test.py --channel-mhz 915.0 --seconds 40 --expect-calls 4
# 4. only then the ladder. sweep.py does not pass --chip-fir, so pluto_tx.py refuses it with this 8-superframe call (over 16 MiB):
#    until it does, repeat step 3 per attenuation, or give the ladder a call short enough to fit
#    python tools/dmr_pluto/sweep.py short_call.npz --wiring "TX1 -> 30 dB pad -> SMA cable -> V4L" --physical-pad-db 30 --ladder 60,66,72,78,84,89 --seconds 30 --uri ip:<pluto> --yes-conducted-no-antenna
```

## Long calls: `--chip-fir`

The lab board (firmware v2.3) plays only the **first 16 MiB (1.75 s at 2.4 MS/s)** of a longer repeating buffer, then goes quiet while attenuation
and the transmit oscillator still read as on. Found 2026-12-03: a Tab5 decoded exactly the first 54 voice frames of every long call, and a PC replay
of the call cut at 16 MiB gives the same 54. `pluto_tx.py` refuses a repeating buffer over that size, so the default 8-superframe call used by
`sweep.py` and `tab5_loop_test.py` is refused too.

Tried on the board, neither plays a long call:

- `--once` streams the call a single time in 109 ms blocks. Signal reached the Tab5 for under a second, then the attenuation read muted and the push
  timed out. The cause is not established; the 250 ms starve watchdog muting a late stream is the likely one.
- Feeding 300 kS/s through the FPGA's 8x transmit interpolator: nothing reached the Tab5. The devkit already documents that this interpolator does
  not work on this board and must not be engaged (`fishball-devit/docs/block-design.md`). The mode was removed, and `pluto_tx.py` now refuses to
  transmit if the DAC core is left at that rate.

`--chip-fir` **plays the whole call** (2026-12-03). It runs the board at 600 kS/s through the AD9361's own FIR (loaded by
pyadi-iio), where the 6.4 s test clip with a 0.5 s gap is a 16.48 MB repeating buffer, under the limit; the longest cycle that fits is about
6.9 s. The carrier sits 100 kHz above the LO. `pluto_tx.py` then tries to put the rate and
filter back. That is best effort: if it fails, it prints `WARNING: rate/filter not restored` and still exits normally, leaving the board at 600 kS/s
with the FIR on. Look for that warning, and restore the settings by hand or reboot the Pluto.

Cabled run at 40 dB with a 30 dB pad into the COM17 Tab5, one pass (6.6 s): the Tab5 channel level held for the whole call and it counted
**15 more voice groups and 270 more voice frames, the whole clip, with 0 errors**; no DMA underflows. The level read half that of the
2.4 MS/s runs, so expect about 6 dB below the printed estimate. That run's filter restore failed (`EINVAL`) and was finished by hand; the code
now uses the combined switch, **which has not been run on the board from the script**. While the rate was being changed, before and after the
transmission, the Tab5 level rose from 1 to as much as 9 (the signal read 127): the chip's recalibration puts a little out of TX1 even with
the transmitter muted. Keep the cable and pad in place for the whole run. Tests: `test_chip_fir.py`, `test_stream_tx.py`.

## Real background with injected calls: `inject.py`

```
python tools/dmr_pluto/inject.py capture --rx-lo-hz 444.9e6 --rx-gain 40 --seconds 6.8 --uri ip:<pluto> --out <private dir>/bg.npz
python tools/dmr_pluto/inject.py mix <private dir>/bg.npz --call short_call.npz:100000:0.5:20 --out <private dir>/mix.npz
python tools/dmr_pluto/pluto_tx.py <private dir>/mix.npz --chip-fir --channel-hz 445.0e6 --atten-db 40 --physical-pad-db 30 --dry-run
```

`--call` is `FILE:OFFSET_HZ:START_S:SNR_DB`, repeatable; offset 100000 is the `--channel-hz` channel, and offsets stay within 120 kHz. SNR is
the call's power over the capture's median noise in 12.5 kHz; `background_in_channel_db` in the output says whether something real already
sat in that channel. The background plays at `--bg-dbfs` (default -30), so at 40 dB attenuation and a 30 dB pad its total is about -81 dBm
(estimate); check that it sits above the receiver's own noise before relying on it. At most 6.99 s, repeating.

A capture holds other people's transmissions: keep it private and out of git (the tool refuses paths inside the repository), and play it only
into a cable. Not yet run on the board.

## Not done / unverified

- Cabled transmissions have been made with `pluto_tx.py` (above). Not run on the board from the script: the combined-switch rate and filter
  restore. `--once` has not played a long call.
- The expected levels are estimates; no power measurement has been taken. The DMR slot timing of a real BS (guard times, CACH short LC) is simplified.
- Voice content is recorded frames, not new speech (no AMBE+2 encoder).
