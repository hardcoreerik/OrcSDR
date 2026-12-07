# Digital voice conducted test kit (D-STAR, YSF, P25, DMR with real speech)

Sends a chosen voice recording from a Pluto, **through a cable and attenuators**, in each digital voice format. Nothing here radiates on purpose;
never connect an antenna to the Pluto TX port. DMR and YSF cabled runs are recorded below, NXDN speaker runs in `docs/nxdn/`, and the Tab5 YSF and D-STAR runs in `CHANGELOG.md`.

## Pieces

| File | Job |
|---|---|
| `dv_modes.py` | Encoded voice (from the external encoder) to 48 kS/s complex baseband: DMR (through `../dmr_pluto/dmr_gen.py`), D-STAR (own header encoder + GMSK), YSF and P25 (C4FM). Writes the `.npz` that `../dmr_pluto/pluto_tx.py` transmits. |
| `verify.py` | No-RF check of D-STAR and YSF: ideal discriminator and slicer, then `orcsdr_dv_rx_cli`. `--front-end` (YSF) sends the baseband to `orcsdr_ysf_iq_cli` instead. |
| `scene.py`, `verify_scene.sh` | Ten stations in one buffer for `../dmr_pluto/inject.py`'s mix, and the no-RF check that each one decodes (below). |
| `cu8_to_cf32.py` | RTL-SDR capture to 48 kS/s baseband for `orcsdr_ysf_iq_cli`. |
| `disc_wav_to_cf32.py` | 24-bit FM discriminator WAV, FM-modulated back to the same baseband. |
| `p25_check.cpp` | No-RF check of P25: the unchanged OrcSDR P25 receiver and IMBE adapter, writes the decoded speech. |
| `test_dv_modes.py` | Host tests for the modulator module. |

## The voice encoder is not in this repository

OrcSDR has vocoder **decoders** only. The encoder used here is [boatbod/op25](https://github.com/boatbod/op25) (GPL-3, with GPL-2 parts), commit
`a43e6cd`, run as a separate PC program. Its source and the small wrapper that drives it stay outside the repository (no GPL code in OrcSDR):
`F:\Ai\OrcSDR-Temp\voicekit\` on the development PC (`wrapper/orc_voice_enc.cpp`, `wrapper/build.sh` for WSL, `encode_all.sh`). That folder is not
backed up by git. Codec patent review (AMBE, AMBE+2, IMBE) is the owner's; this is for cabled lab tests.

Input to the encoder is 8 kHz mono s16. Its outputs, which `dv_modes.py` reads: DMR 18-hex-digit frames (one per line); D-STAR 96-bit frames of
0/1 (one per line); YSF V/D mode 2 and P25 Phase 1 as on-air dibits 0..3.

## Recordings

Kept outside the repository (`voicekit\audio`): three NASA clips from <https://www.nasa.gov/historical-sounds/> (Houston problem, Eagle has landed,
small step; see NASA's media usage guidelines) and three original orc-voice lines made with a Windows speech voice. Any other WAV works. Do not
commit audio, and never use captured off-air traffic as a source.

## Use

```
python tools/dv_pluto/dv_modes.py ysf  voice.ysf.dibits  call.npz
python tools/dmr_pluto/pluto_tx.py call.npz --dry-run --atten-db 60 --physical-pad-db 30
```

A real transmission uses `pluto_tx.py` with the same rules and checklist as [the DMR harness](../dmr_pluto/README.md): state the wiring each time,
confirm it, 60 s bound. Anything longer than about 1.7 s needs `--chip-fir` ([details](../dmr_pluto/README.md#long-calls---chip-fir)): a longer
repeating buffer is accepted by the board (a 70.7 MB one was rejected, `OSError 14`) but only its first 16 MiB is played.

## What was verified (2026-12-03, host only, no RF)

Six recordings, each in four modes. "Speech match" is the correlation between the loudness envelope of the original and of the decoded speech
(1.0 identical); it shows the words are there, not how pleasant they sound.

| Mode | Signalling check | Voice decoder used | Speech match |
|---|---|---|---|
| DMR | production OrcSDR chain: every voice group qualified, 0 vocoder errors | OrcSDR | 0.89 to 0.99 |
| D-STAR | header accepted by `orcsdr_dv_rx_cli`, 0 voice bit errors | external (OP25 mbelib) | 0.87 to 0.94 |
| YSF | FICH of every frame accepted by `orcsdr_dv_rx_cli` (independent encoder), 0 bit errors | external (OP25 mbelib) | 0.94 to 0.99 |
| P25 | OrcSDR P25 receiver: NAC 293, voice frames recovered | OrcSDR IMBE | 0.87 to 0.99 |

## First cabled run (2026-12-03, DMR only)

TX1, 30 dB pad, cable, the COM17 Tab5's V4L-profile dongle with its antenna removed; 915.000 MHz, 60 dB programmed attenuation (about -77 dBm,
an estimate, not measured), receiver gain AUTO. The "Eagle has landed" clip was split into two calls (8 and 7 superframes), each sent for 15 s.

- Identity verified on the Tab5; **90 voice frames decoded in 5 groups, all speech, 0 vocoder errors**, two calls recorded to SD.
- That is only about **11 % of the roughly 800 frames sent**: each 15 s run produced one partial call and the other repeats were missed. The cause
  has not been established. The decoded speech was not pulled off the card or listened to.
- No DMA underflows or overflows on the Pluto; TX read back muted (-89.75 dB) afterwards.
- Afterwards, `RTL_DV FOLLOW STOP` immediately followed by `RTL_DV SCAN START` left the Tab5 in RECEIVER ERROR (`link=stopped`,
  `wrong_rate=3`). A second `SCAN START` recovered it without a reboot. Seen once; not investigated.

## Second cabled run (2026-12-03): whole clip, 20 dB stronger

Same wiring, whole clip with `--gap-s 0.3`, 40 dB programmed attenuation (about -57 dBm estimated), 20 s. Again **only 54 voice frames (one partial
call, 0 errors)** out of about 810 sent. So weak signal was not why repeats are missed. In all three runs decoding stopped about 1 to 2 s after the
transmission began, and the Tab5 channel level read 1 for most of the time Pluto reported itself on. Whether the Pluto stops putting out signal or
the Tab5 stops receiving it is **not yet established**. The PC replay of the same clip, repeated three times, decodes completely (also with a 3 kHz
frequency error; the chain fails between 4.0 and 4.5 kHz). `RTL_DV FOLLOW STOP`, 5 s, `RTL_DV SCAN START` restored scanning without the error.

## Cause of the short decodes (2026-12-03, third cabled run)

Pluto and Tab5 were recorded together. The Tab5 channel level went from 1 to 255 when transmission began and back to 1 about 1.8 s later, for the
rest of the 20 s, while the Pluto read 40 dB attenuation and transmit oscillator on throughout. 1.75 s is exactly 16 MiB of buffer: the board plays
only that much of a longer repeating buffer. The "missed repeats" above never went on the air. `pluto_tx.py --chip-fir` later played the whole
call: 270 voice frames decoded on the Tab5, 0 errors.

## Ten-station scene

```
python tools/dmr_pluto/inject.py capture --rx-lo-hz 445.0e6 --out <private dir>/bg.npz   # optional real background, RX1
python tools/dv_pluto/scene.py build --kit <voice kit> --out <private dir> [--background <private dir>/bg.npz] [--snr-db 25]
python tools/dv_pluto/scene.py extract <private dir>
sh tools/dv_pluto/verify_scene.sh <private dir>        # in WSL
python tools/dmr_pluto/pluto_tx.py <private dir>/mix.npz --chip-fir --channel-hz 445.1e6 --atten-db 40 --physical-pad-db 30 --dry-run
```

| Channel MHz | Mode | Identity (made up) | Host check, synthetic noise at 25 dB (2026-12-04) |
|---|---|---|---|
| 444.8875 | DMR | 1001001 > 2001, CC1 TS1 | 198 of 198 frames identical to those encoded |
| 444.9125 | NXDN48 | 3001 > 4001, RAN 3 | 192 voice frames qualified; identity not read back |
| 444.9375 | P25 | NAC 1A1, TG 501, 700101 | NAC read, 198 voice frames, 127 corrected IMBE errors; TG and source not read back |
| 444.9625 | YSF | ORC01 > ORCALL | source ORC01 read, 195 voice frames |
| 444.9875 | D-STAR | ORC03 > CQCQCQ | header accepted (ideal-discriminator test slicer, not the device front end) |
| 445.0125 | DMR | 1002002 > 2002, CC7 TS2 | 198 of 198 frames identical |
| 445.0375 | NXDN96 | 3002 > 4002, RAN 12 | 184 voice frames qualified; identity not read back |
| 445.0625 | P25 | NAC 2B2, TG 502, 700202 | NAC read, 198 voice frames, 94 corrected IMBE errors |
| 445.0875 | YSF | ORC02 > ORC01 | source ORC02 read, 195 voice frames |
| 445.1125 | D-STAR | ORC04 > CQCQCQ | header accepted (same test slicer) |

Each station speaks a different 3.96 s stretch of the owner's recordings, and all are on the air at once. **An AUTO range sweep rotates
only DMR, P25 and NXDN**: it will not decode the four YSF and D-STAR stations. A scan plan with a mode per channel does
(`scene.py build` prints both commands). The transmitter's mirror images fall on the opposite channel, far below the noise at these levels
(from the chip's usual image rejection; not measured here).

**The scene is not a sweep score.** It repeats without a break longer than the scanner's hold time, so the first station caught keeps the scanner.
For catch rates use single calls (`../dmr_pluto/catch_rate.py`). Tab5 and third-party (DSDcc) results: `../../docs/DV_SCAN_BENCHMARK.md`.
DSDcc reads the `extract` files only after FM demodulation to 48 kS/s 16-bit audio, copied to a folder inside WSL (from `/mnt` it reads too slowly).

## Limits

- **D-STAR and YSF on the Tab5 are proven over a cable only** ([receivers and limits](../../components/orcsdr_digital_voice_rx/README.md)). YSF voice is V/D mode 2 (DN)
  only, neither mode is part of automatic detection, and neither has been proven with a live radio.
- **P25 shows corrected bit errors on a clean signal** (about 0.5 per voice frame), and one LDU or so can be missed. The same waveform slices with no
  symbol errors in an ideal slicer, and the wrong bits seen were outer symbols read as inner ones, so the receiver's C4FM timing or level loop is the
  likely cause. Not fixed here.
- The D-STAR header encoder here follows the same reading of the standard as OrcSDR's parser, so their agreement is not proof of on-air
  compatibility. D-STAR polarity follows OP25 (`--invert` if a real radio disagrees). No commercial radio has received any of these.
- **NXDN is not covered by `dv_modes.py`** (OP25 has no NXDN transmitter); see the NXDN bench below.
- Earlier history (2026-12-03, before the Tab5 wiring): neither mode was on the tablet, and the one cabled YSF run went into a PC dongle and was
  decoded on the PC (120 of 120 FICH):
  [details](../../components/orcsdr_digital_voice_rx/README.md#first-cabled-run-2026-12-03).
- On the development PC the system-wide `rtlsdr.dll` does not tune the Blog V4L (the capture is silent, with no error beyond one PLL warning). The
  lab copy in `C:\Tools\esp-rtl-sdr-lab\v4l-driver-1.4.0\x64` does.

## NXDN known-clear speech bench (host-only)
Receive-side experimental qualification for NXDN48 / NXDN96 EHR. The generator has no hardware access. It is not a radio firmware transmitter, general call generator, or encrypted-call tool. Use only owner-created known-clear speech; keep all generated voice files, captures, identifiers and logs private and outside Git.

The existing separate external encoder produces one nine-byte AMBE+2 wire word per line (`*.dmr.frames`) and an independent 49-bit parameter reference (`*.ambe49`). The encoder's GPL source and wrappers stay outside OrcSDR. The generator implements a narrow lab pattern with fixed synthetic identities, duplicate FACCH1 VCALLs, SACCH fragments, and pulse shaping. It is not yet a full normative conformance vector.

### Host build and replay
From the repo root, with Python 3 and NumPy plus a C/C++ compiler and CMake:
```sh
cmake -S tests/digital_voice_live -B /var/tmp/orc-nxdn-lab -DCMAKE_BUILD_TYPE=Release
cmake --build /var/tmp/orc-nxdn-lab -j6
ctest --test-dir /var/tmp/orc-nxdn-lab --output-on-failure
# Use a private output directory, never the repository.
python tools/dv_pluto/nxdn_gen.py 48 /private/original.dmr.frames /private/nxdn48.npz
python tools/dv_pluto/nxdn_gen.py 96 /private/original.dmr.frames /private/nxdn96.npz
/var/tmp/orc-nxdn-lab/nxdn_lab_replay 48 /private/nxdn48.cs16 /private/48.bits /private/48.pcm 4096 compact
/var/tmp/orc-nxdn-lab/nxdn_lab_replay 96 /private/nxdn96.cs16 /private/96.bits /private/96.pcm 4096 compact
# Host-only existing audio engine integration contract (no IQ in this test):
/var/tmp/orc-nxdn-lab/nxdn_playout_tests /private/original.dmr.frames /private/48-playout.pcm /private/96-playout.pcm
```
Replay the same IQ with chunks 1, 37 and 4096; compare parameter and 8 kHz PCM output byte-for-byte. Compare 49-bit lines against the independently encoded source, not only correction counters. The playout test produces 48 kHz mono signed 16-bit LE; the IQ replay produces 8 kHz mono signed 16-bit LE. The playout test only models bounded synthesis and a simulated 5 ms pump clock. It does not attach to the live queue or measure device timing.

### Device serial log
`serial_watch.py` keeps every line a Tab5 prints during a run and sends only status queries; `python -m unittest test_serial_watch` (run in this folder) tests it without a device. Procedure: [STREAM_STOP_REPRODUCTION.md](../../docs/nxdn/STREAM_STOP_REPRODUCTION.md).

### Pluto
Use the existing DMR/DV conducted test kit at commit ba8553bb (separate development worktree). Its chip-FIR dry-run mode accepts these NPZs without contacting hardware. For the 304-word rev3 lab waveforms, a 0.15 s repeat gap gives 16,476,000 bytes for NXDN48 and 16,278,000 bytes for NXDN96, both under 16 MiB. These dry-run buffers were verified on 2026-12-03. Attenuation was a hypothetical 30 dB physical pad and 60 dB programmed, not a physical power measurement. No real TX has occurred in this NXDN worktree.

Actual transmission remains separately authorized and requires full confirmed conducted wiring, no antennas, terminated unused TX output, receiver bias tee disabled, and the existing bounded safe-mute harness. No transmit feature in Tab5 firmware. No device flash until the voice/conformance and device-integration gates have passed.
