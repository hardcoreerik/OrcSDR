# OrcSDR — D-STAR and Yaesu System Fusion receive-only protocol foundation

**Engineering status: HOST SYNTHETIC TESTS; YSF AND D-STAR RECEIVERS RUN ON THE TAB5, CABLED TESTS ONLY; NOT LIVE-RADIO VALIDATED.**

This module is an independently implemented C++17, fixed-memory receiver for two amateur-radio digital-voice formats: metadata from already-demodulated bitstreams, and 48 kS/s IQ receivers for System Fusion (FICH, callsigns, V/D mode 2 voice parameters) and D-STAR (header, voice). OrcSDR's Digital Voice receiver runs them on the Tab5. The module itself does **not** transmit RF, select a tuner, own USB/IQ, create another SDR stack, synthesize speech (the vocoder is a separate component), decode encrypted speech or modify P25 or DMR. Tab5 results are from cabled tests only: Tab5 per-stage timing and live-radio qualification are open.

## Implemented interfaces

- **Yaesu System Fusion / YSF**: recognizes exact 40-bit frame synchronization, buffers the 200-bit FICH, deinterleaves, performs terminated K=5 Viterbi convolutional decoding, checks four extended Golay (24,12) words with up to 3 bit corrections each, verifies protected FICH CRC-16 and exposes frame type, calling mode, frame numbering, data mode and squelch fields. FICH is not an amateur callsign decoder; DG-ID and voice metadata outside the FICH are **not** claimed.
- **D-STAR DV**: recognizes a 15-bit radio-header sync, descrambles/deinterleaves a 660-bit channel header, decodes a terminated K=3 convolutional code, checks CRC-16/X.25 and extracts flags, MY/UR/repeater callsigns and suffix. Not a DD-mode, AMBE or slow-data decoder.
- Both expose bounded streaming scanners accepting one hard bit (a byte 0/1) at a time and return events **only after** verified coding checks. No event on sync alone.
- The portable host CLI accepts `ysf` or `dstar` and a raw stream of single-byte hard bits on standard input; output is evidence-qualified JSONL with exact **bit offsets**.

## YSF C4FM front end

`ysf::Frontend` (`ysf_frontend.hpp`, `src/ysf_frontend.cpp`) takes caller-owned, channelized **48 kS/s complex IQ** and emits on-air hard dibits through a callback. Fixed memory (4,456 bytes on the x86-64 host), no allocation, single-precision per-sample path.

- Chain: 63-tap channel low pass (7.5 kHz cutoff) -> phase discriminator -> 81-tap root-raised-cosine (roll-off 0.2) -> fit of the 20-symbol frame sync (carrier offset, deviation, polarity, symbol timing) -> four-level slicer. The sync recurs every 100 ms and corrects offset, deviation and symbol clock; slow decision-directed loops follow between.
- Nothing is emitted until a sync correlates. The 20 sync symbols are then replayed from measured samples; no bit is filled in from the known sync word. A lock coasts over 3 missed syncs and drops at the fourth, so up to about 0.3 s of noise symbols follow the end of an over.
- Consumer contract: feed every symbol to `ysf::FrameDecoder`, which takes the FICH from the front end's frame position and calls the unchanged `decode_fich()`. For the hard-bit path, bits are `dibit >> 1` then `dibit & 1`; reset the `ysf::Scanner` on `acquired` (its offsets then restart). `reset()` the front end and decoder on every retune or gap in IQ. A lock is **not** evidence; only a CRC-valid FICH is.
- Replay: `orcsdr_ysf_iq_cli iq.cf32 [--bits-out bits.bin]` (interleaved little-endian float32) prints one JSON line per CRC-valid FICH.

### Host results on synthetic signals (2026-12-03)

`tests/test_ysf_frontend.cpp` goes from IQ to CRC-valid FICH through both `FrameDecoder` and the unchanged `Scanner`, with its own transmitter (`tests/ysf_modulator.hpp`). Every decoded FICH is compared with the one sent; none was wrong in any run.

| Condition | Result |
|---|---|
| Carrier offset to +/-3,500 Hz; amplitude 0.0001 to 1000; deviation x0.75 to x1.3; sampling phase in 0.1-sample steps | all FICH, 0 symbol errors |
| Spectrum inverted, with offset | detected and undone, all FICH |
| Symbol clock +/-30, 100, 200 ppm over 6 s | all FICH, 0 symbol errors, one lock |
| Receiver DC offset 0.2 with 8 % I/Q imbalance; full raised-cosine transmit shaping | all FICH |
| White noise, SNR in 12.5 kHz, 100 frames per level, +900 Hz and 20 ppm: `FrameDecoder` | 100 % at 7 dB and above; 94 % at 6, 78 % at 5 dB |
| Same bits through the exact-sync `Scanner` | 100 % at 9 dB and above; 98 % at 8, 88 % at 7, 61 % at 6, 31 % at 5 dB |
| Unshaped 4FSK neighbour 12.5 kHz up | all FICH up to +10 dB relative; none at +20 dB |
| Chunks of 1, 7, 333, 480, 4801 samples | identical symbols, bit for bit |
| 120 s noise, 20 s weak noise, zeros, 10 s carrier, 20 s C4FM without sync | no FICH; the 120 s noise run made 2 false locks |

All suites pass in GCC 13 Release and Debug ASan/UBSan (WSL Ubuntu, no sanitizer reports with halt-on-error).

**Host timing, not ESP32-P4:** about 90 to 110 ns per IQ sample (about 200 times real time) in Release. The source also compiles with the ESP32-P4 RISC-V toolchain (about 6 KB of text; no double or 64-bit float conversion helpers in the per-sample path). These figures predate the Tab5 wiring; per-stage timing on the P4 has not been recorded here; `atan2f` and the two FIR filters (about 10 million multiply-accumulates per second) are the expected cost.

### Kit basebands

`python tools/dv_pluto/verify.py ysf call.npz path/to/orcsdr_ysf_iq_cli --front-end`

On the six local `dv_modes.py` YSF calls (voice from the external encoder, kept outside the repository) the front end and `FrameDecoder` decoded every frame: 53, 171, 130, 77, 102 and 134. Offset +2,500 Hz at amplitude 0.002, -3,000 Hz inverted, +100 ppm, and 12 and 9 dB SNR gave the same. Each call has one wrong dibit even when clean, the first: the file starts with a hard edge from unmodulated carrier that cuts off the first pulse. It falls in the first sync, so the exact-sync `Scanner` path loses that one frame.

### First cabled run (2026-12-03)

Pluto TX1 -> 30 dB pad -> cable -> RTL-SDR Blog V4L on the PC, 915.000 MHz, 60 dB programmed attenuation (about -77 dBm, an estimate, not measured), 960 kS/s capture at fixed gain 28 dB, decoded offline on the PC. The call was 10 frames of external-encoder (OP25) YSF dibits, so FICH coding came from an encoder independent of ours; the C4FM shaping and deviation are `dv_modes.py`'s.

- **120 of 120 FICH** in 12 consecutive repeats over 20 s, each call in the order sent, none wrong. The lock restarted for each call.
- 12 dibit errors in 57,600, all the first dibit of a call (the file's hard edge, as in the host check). The exact-sync `Scanner` on the same bits gave 108.
- Measured carrier offset -215 Hz, outer deviation 2,728 Hz. The only clipped samples (about 0.06 s) were just before the calls began.

```bash
python tools/dv_pluto/cu8_to_cf32.py capture.cu8 call.cf32 --rate 960000 --offset-hz 250000
build/dv-rx-release/orcsdr_ysf_iq_cli call.cf32
```

One run at one strong level on one dongle: no sensitivity figure, no real Fusion radio, no Tab5.

### Weaker-signal ladder, cabled (2026-12-03)

Same wiring and 10-frame call, 915.000 MHz, dongle gain fixed at 49.6 dB, one 20 s transmission (12 calls, 120 frames) per step. Below the transmitter's 89.75 dB attenuation floor the baseband itself was scaled down. SNR is measured from each capture (12.5 kHz, signal on against off); absolute levels are not measured.

| attenuation + digital back-off (dB) | measured SNR (dB) | FICH of 120 | dibit errors | dsdcc syncs |
|---|---|---|---|---|
| 70 + 0 | 44.1 | 120 | 12 / 57600 | 115 |
| 80 + 0 | 34.0 | 120 | 12 / 57600 | 122 |
| 89.75 + 0 | 24.7 | 120 | 12 / 57600 | 121 |
| 89.75 + 6 | 18.7 | 120 | 12 / 57600 | 120 |
| 89.75 + 12 | 12.7 | 120 | 12 / 57600 | 118 |
| 89.75 + 14 | 10.5 | 120 | 12 / 57600 | 102 |
| 89.75 + 16 | 8.6 | 120 | 80 / 57600 | 97 |
| 89.75 + 18 | 6.7 | 115 | 992 / 56160 | 72 |
| 89.75 + 20 | 4.7 | 81 | 4941 / 53280 | 55 |

No wrong FICH at any step; 9 of the 81 at 4.7 dB came from coasted frames. Dibit errors are counted over the frames the front end emitted. One run per step on one dongle over one cable: this is where decoding fell off in this setup, not a sensitivity specification.

The last column is dsdcc 1.9.3 (Ubuntu package, run as an outside program; none of its code is here) fed a plain FM discriminator of the same captures through a 7.5 kHz channel filter, with the 230 Hz carrier offset removed for it. **A sync count is not a CRC-valid FICH count** (counts above 120 show that), dsdcc was not tuned, and our discriminator feeds it, so the columns are not a like-for-like ranking.

### Real Yaesu radio recordings, third party (2026-12-03)

KB9MWR's [YSF directory](https://qsl.net/kb9mwr/projects/dv/yaesu/) has two recordings by PY2DZA of an FTM-400D, taken from a Motorola GM300's discriminator (44.1 kHz, 24-bit, no stated licence; kept outside the repository). `tools/dv_pluto/disc_wav_to_cf32.py` FM-modulates the audio back to IQ.

| file | front end, CRC-valid FICH | locks | coasted | dsdcc syncs |
|---|---|---|---|---|
| DN mode, 22.1 s | 203 of 203 consecutive frames: 1 header, 201 communication, 1 terminator; data type 2 | 1 | 0 | 203 |
| VW mode, 25.4 s | 240 of 240 consecutive frames: 1 header, 238 communication, 1 terminator; data type 3 | 1 | 0 | 239 |

dsdcc's display shows the same header / communication / terminator sequence and the matching V/D mode 2 and voice full-rate types. Scaling the assumed deviation by 0.8 or 1.25 gave the same frame counts (9 coasted frames in DN at 0.8). This is the first test against a genuine Fusion transmitter and shows the sync, symbol mapping and FICH coding match it. The recordings are strong and arrive as discriminator audio, so they say nothing about RF reception, and only the FICH is decoded (no callsigns or voice).

```bash
python tools/dv_pluto/disc_wav_to_cf32.py SystemFusion_DN_PY2DZA_DiscrOut.wav dn.cf32
build/dv-rx-release/orcsdr_ysf_iq_cli dn.cf32
```

### Callsigns and V/D mode 2 (DN) voice (host results, 2026-12-03)

`ysf::PayloadDecoder` (`ysf_payload.hpp`) takes the front end's symbols and returns, per 100 ms frame, the CRC-valid data channel (callsigns) and, for DN communication frames, five 49-bit AMBE+2 parameter sets. `ysf::update_callsigns` collects destination, source, downlink and uplink; only printable text from a CRC-valid block is kept. Speech comes from the in-house `orc_vocoder_params49()` in `components/orcsdr_vocoder` (the vendored ISC mbelib). Coding follows the Yaesu specification v1.02, sections 4.2 and 4.5.

```bash
build/dv-rx-release/orcsdr_ysf_iq_cli call.cf32 --voice-out call.v49
params49_cli call.v49 > speech.s16     # tools/orcsdr_vocoder/params49_cli.c, 8 kHz mono; never commit audio
```

- **Real radio (the KB9MWR recordings above):** both give a CRC-valid destination (`**********`) and source (`PY2DZA`), the same as dsdcc shows. The DN recording gives 1,005 voice frames in which all three copies of every repeated bit agree. On those frames our parameters equal a plain majority vote of the same bits.
- **Cabled captures:** the source callsign decodes at every ladder step re-run (70 dB, and 89.75 dB with 12 to 20 dB back-off), with no wrong callsign.
- **A block without a valid FICH** still yields voice for up to 4 frames, only if its sync matched. The tool marks such lines with a last column of 0 in `--voice-out` and counts them as `carried_voice_frames`. A first version also did this while coasting and played two frames of noise after a transmission ended; `test_end_of_signal` covers it.

**Voice against OP25** (`boatbod/op25`, GPL, run as an outside program on the same front-end symbols; so this compares voice FEC and synthesis, not demodulation). Six speech clips encoded by OP25's encoder, 3,335 voice frames, noise added to the baseband (SNR in 12.5 kHz, three seeds per noisy level). "Speech match" is the best-lag correlation of loudness envelopes with the original recording; it shows the words are there, not how pleasant they sound.

| SNR (dB) | voice frames recovered | wrong parameter bits | speech match, ours | speech match, OP25 |
|---|---|---|---|---|
| clean | 3335 / 3335 | 0 | 0.974 | 0.972 |
| 10 | 10005 / 10005 | 25 / 490,245 | 0.974 | 0.972 |
| 8 | 10005 / 10005 | 643 / 490,245 | 0.972 | 0.971 |
| 7 | 10005 / 10005 | 2078 / 490,245 | 0.967 | 0.967 |
| 6 | 9975 / 10005 | 5703 / 488,775 | 0.941 | 0.948 |
| 5 | 9815 / 10005 | 12613 / 480,935 | 0.874 | 0.884 |

**We match OP25; we do not beat it.** The small differences go both ways and are within what this measure can resolve. Reliability-weighted combining of the three voice copies measured no better than a majority vote (12,613 against 12,600 wrong bits at 5 dB): the slicer value is a poor reliability measure. Weighting by signal amplitude is untested. Repeating frames when the copies disagree did not help either.

Two settings were needed to get there: mbelib's unvoiced quality 1 (at 3, the DMR path's value, the mean match was 0.959 and one clip 0.878 against 0.941) and gain 4 (at the DMR path's 1.5 the speech was about 8 dB quieter than OP25's). On the real DN recording the loudness envelope against OP25 is 0.84, and 0.98 with the 269 AMBE silence frames muted: mbelib plays comfort noise there, OP25 plays digital silence.

**Not done:** VW (voice full rate, IMBE) and V/D mode 1 voice (the specification does not give the vocoder bit order, and there is no test signal for mode 1), text and GPS data in the data channel, soft-decision FICH, Data FR mode. These host results were recorded before the Tab5 wiring; DN voice has since played on the Tab5 over a cable, where it was listened to and heard clearly. Tab5 timing and live-radio qualification are open. AMBE+2 patent and distribution review is the owner's.

### Why not an existing front end

`cmake ... -DORC_YSF_COMPARE=ON` builds `orcsdr_ysf_compare`, which runs the unchanged NXDN96 and DMR D1 front ends on the same signals.

- **DMR D1** emits no symbols: it locks only on DMR sync words.
- **NXDN96** (same symbol rate and dibit mapping) mostly works: through `Scanner`, 39 of 40 clean frames against 40, 37 at +3,500 Hz, 34 against 37 at 8 dB (40 with `FrameDecoder`). It loses the first frame while its loops settle, needs a second `Scanner` for inverted signals, gives no frame position, and measured about 150 to 180 ns per sample against 90 on the host. It stays a usable cross-check. No code is shared or changed; only the approach of a sync fit follows the DMR front end.

### Frame position against exact sync

With the same front-end bits over 200 frames, `FrameDecoder` against `Scanner` gave 200/194 at 8 dB, 200/175 at 7, 191/143 at 6 and 158/79 at 5 dB, with no wrong FICH. It also tries frames the lock coasted into after a missed sync (reported as `sync_matched` false; 9 of the 158 at 5 dB). Trying more frames means more chances to accept noise: `decode_fich()` accepted 1 of 1,000,000 random 200-bit blocks. At most 10 blocks per second are tried, only while locked, and a false lock on noise offers about 4. D-STAR and `Scanner` are unchanged.

### Next steps (not done)

1. Validate against independently sourced receiver IQ and a live Fusion radio; repeat the ladder on more dongles and with a measured level.
2. VW and V/D mode 1 voice, text data, soft-decision FICH; D-STAR slow data; the codec licensing decision.

## Current limits, and how this becomes true on-air OrcSDR support

1. **IQ front ends.** Fusion has the front end above, tested on synthetic signals, a cabled Pluto and two third-party discriminator recordings. D-STAR has `dstar::Receiver` (48 kS/s IQ to header, voice, end and loss events), tested on synthetic signals, externally encoded speech and a cabled Pluto. Never inject these protocols into the current DMR radio owner.
2. **Real-air validation missing.** Obtain independently licensed, source-pinned receiver-side complex IQ with ground-truth on-air FICH / D-STAR headers; verify bytes/hashes, test all bit polarities, multiple RF devices, channel impairments, chunk-invariance and zero unsupported identities. A synthetic frame constructed by an independent transmitter-like test oracle is not proof of an RF decoder.
3. **Tab5 integration is cabled-proven only.** Both receivers run behind the Digital Voice receiver on the Tab5 (`ui/dv_ysf.cpp`, `ui/dv_dstar.cpp`); the cabled results are in `CHANGELOG.md`. Neither is part of automatic detection.
4. **Voice licensing is open.** YSF DN and D-STAR voice play on the Tab5 through the in-house vocoder. The AMBE and AMBE+2 patent and distribution review is separate from the source licences.
5. **Standard/source differences.** Radio-header FEC/interleave and scrambler conventions must be validated against independently captured genuine D-STAR bit streams; synthetic self-consistency alone cannot establish exact wire compatibility.

## Build and test on the host

Run from the repo root. `cmake` >= 3.16 and a C++17 compiler required. Save logs to **the same directory where the commands are run**:

```bash
set -o pipefail
cmake -S components/orcsdr_digital_voice_rx -B build/dv-rx-release -DCMAKE_BUILD_TYPE=Release 2>&1 | tee ./dv-rx-release-configure.log
cmake --build build/dv-rx-release --parallel 2 2>&1 | tee ./dv-rx-release-build.log
ctest --test-dir build/dv-rx-release --output-on-failure -V 2>&1 | tee ./dv-rx-release-test.log

cmake -S components/orcsdr_digital_voice_rx -B build/dv-rx-asan -DCMAKE_BUILD_TYPE=Debug -DORC_DV_SANITIZERS=ON 2>&1 | tee ./dv-rx-asan-configure.log
cmake --build build/dv-rx-asan --parallel 2 2>&1 | tee ./dv-rx-asan-build.log
ctest --test-dir build/dv-rx-asan --output-on-failure -V 2>&1 | tee ./dv-rx-asan-test.log
```

To replay known already-demodulated bits (one byte 0x00 or 0x01 per RF bit, **not** interleaved IQ or packed bytes):

```bash
build/dv-rx-release/orcsdr_dv_rx_cli ysf < input-hard-bits-01.bin > ./ysf-events.jsonl 2> ./ysf-replay.log
build/dv-rx-release/orcsdr_dv_rx_cli dstar < input-hard-bits-01.bin > ./dstar-events.jsonl 2> ./dstar-replay.log
```

The CLI fails on invalid input values. A successful zero-event run is **not** decoder acceptance; it only means no CRC/FEC-validated metadata was emitted.

## Validation already included

- Protocol-specific independent **transmit-side-only** reference encoders construct synthetic valid FICH and D-STAR DV frames; these are never linked into the production core.
- YSF: exact sync/framing; two consecutive frame detections; BCH/Golay minimum-distance 8; 3-bit correction and 4-bit rejection; CRC corruption and invalid hard-bit rejection.
- D-STAR: correct source/routing callsigns, expected frame offset, valid X.25 CRC, forced CRC rejection, invalid callsign rejection, single-channel-bit correction.
- Both: seeded 300,000-bit random negative stream must emit **zero validated metadata events**; this is not real-world false-alarm calibration.
- The GitHub workflow builds and executes the **actual first-party code** in Release and ASan/UBSan. Check the run's exact source SHA before treating a green check as support.

## Independent source authorities, not copied source

- Yaesu, *Amateur Radio Digital Specifications*, Version 1.02, YSF frame/FICH framing and coding: https://www.yaesu.com/Files/DFDF4D53-1B78-7375-E6C7A6E4B192BE13/Yaesu_Amateur%20Radio%20Digital%20Specs_1V02_EN-GB.pdf
- JARL, *D-STAR Amateur Radio Standard*, including DV RF header structure and coding: https://www.jarl.org/English/7_dstar/STD7_0_E.pdf
- Reference inspection only: https://github.com/g4klx/MMDVM-Host (GPL-2.0-or-later; no implementation code copied).

OrcSDR implementation is AGPL-3.0-or-later; license compatibility and vocoder rights must be separately evaluated for third-party components. Neither these sources nor the synthetic tests prove over-the-air interoperability.

## Delivery boundary

**YSF (FICH, callsigns, DN voice) and D-STAR (header, voice) IQ receivers, wired into the Tab5 and tested over a cable only.** The front-end tests build their signals from the same reading of the Yaesu specification as the receiver (sync word, dibit levels, 2,700 Hz outer deviation, roll-off 0.2, FICH coding), as does `dv_modes.py`. Their agreement does **not** show that any real Fusion radio can be received. Beyond the cabled runs and third-party recordings, no RF behaviour is claimed. Do not describe either mode as proven on air until recorded-IQ and live-radio qualification pass. See `docs/digital-voice/CONSOLIDATION_2026-11-15.md`.
