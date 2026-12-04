
## Host listening observation, 2026-12-03

After receiving the two host playout WAV filenames, the owner reported: `yes i hear voice.` The response confirms audible voice in host listening. Individual file results, phrase intelligibility, and agreement with the original recording remain unconfirmed. Physical Tab5 speaker listening remains pending.
When asked whether the words were intelligible in both the NXDN48 and NXDN96 host WAVs, the owner answered affirmatively. No phrase transcript was supplied. Agreement with the original phrase and physical Tab5 playback remain unverified.

## Reproduced host results

Source tree 1b66876d824d64fa19f47fa9b93fb996fdedb03a. Original development commit e1845856 and remote 82e63967 share this tree. Local reconciliation commit 456bd352 preserves both parents. Ubuntu-Gemini Release and Debug ASan/UBSan each passed all 14 tests (2 metadata, 1 gate, 11 digital voice). Sanitizer ctest logs are stored privately under synthetic/rev3/accept-san-{0,1,2}.log.

Rebuilt the private replay tool and ran run_synthetic.sh, compare_synthetic.py, more_speech.py and run_matrix.py. Input chunks of 1, 37 and 4096 produced identical results within each of the three tested geometries. Across three clips NXDN48 recovered 912/912 exact parameter words and NXDN96 recovered 908/912. On the first clip DSD-neo recovered 288 ordered exact words for NXDN48 and 304 for NXDN96. Both modes suppressed all six negative waveform categories. The impairment counts matched PLUTO_KNOWN_SPEECH_CHECKPOINT_2026-12-03.md.

The Release nxdn_playout_tests executable consumed the private orc_testing.dmr.frames input. Each mode produced 291840 mono 48 kHz samples from 304 words with zero simulated underruns and overruns. Each output matched SHA-256 306ab94f2542c61a0c9abc348750632cb3223d11108b43235f14055d701b6090. This test feeds identical wire words to both modes independently of IQ replay.

## Status at the host-only checkpoint

COM17 appeared in the Windows serial port inventory. Device identity and ownership still require verification. No device was flashed or keyed. Production queue, conformance review, hardware performance, sustained operation and separate physical listening results remain open.

## Conducted Tab5 speaker tests, December 3, 2026

Erik confirmed intelligible words from the physical tablet speaker in each mode. The Pluto played the corresponding private rev3 waveform through the cabled receiver. Host WAV playback was off.

Firmware source `a3389990ae45df19c1ec79f4b1c121a1db6466da`, built with ESP-IDF 5.5.4 and `build-tab5-idf.ps1 -NxdnBenchVoice`. The option defaults off. The P4 image SHA-256 was `e0a67783703ed42904952b617c02a949af26d4677e7638d25af523bbcad873a7`. COM17 identified as Espressif USB 303a:1001 on NewcorePC. Its original OrcSDR support report showed v0.6.0, Dec 2 22:34:46, driver 0.9.6. The original 6 MiB factory partition was saved and its embedded hash verified. The application-only flash at 0x10000 verified. Boot identified `orcsdr_tab5`, ELF hash prefix `806b75c2d`; the new support build was Dec 3 18:11:21. The attached USB 0bda:2838 receiver enumerated at high speed with the V4L/R828S driver profile.

Both runs used 915.000 MHz, RTL tuner center 914.940 MHz, 240 kS/s, gain AUTO (driver readback 49.6 dB), bias off. Erik confirmed the conducted wiring, 30 dB physical pad, antennas disconnected and applicable unused TX termination. Pluto TX1 used 60 dB programmed attenuation, estimated receiver input −77 dBm, 600 kS/s chip FIR and 0.15 s between repeats. Each bounded run lasted 20 s. The receiver reported volume 255, sound enabled, listen AUTO and audio path ready. Before RF, Erik heard the separate 400 ms speaker test tone.

### NXDN48

Erik's response after transmission was **“Intelligible words.”** With mask 2 the tablet observed 111 frames, all 111 SACCH-valid. The gate released 400 words, the queue accepted 400 and dropped zero, and the native vocoder synthesized 400 speech words with zero errors. The sink received 384,000 mono 48 kHz samples. The run recorded three audio underruns, zero audio overruns, two IQ gaps, zero reported sample-loss events and zero decoder-ring drops. No buffered PCM was discarded on a call or stream change.

**Correction (added after review).** This was not a continuous run. `rf48-1-rx.jsonl` shows the RTL stream stopping three times, about 14, 18 and 35 s after the first snapshot, and restarting about 16, 26 and 40 s after it: the driver block count reset through `STARTING` and `IDLE`, and the DV receiver reported `link=stalled`. The 111 frames and 400 words are under half of what the transmission offered. The intelligibility response stands for the speech that did play; the run is not evidence of continuity or reception rate. The cause is not established; see [STREAM_STOP_REPRODUCTION.md](STREAM_STOP_REPRODUCTION.md).

### NXDN96

Erik's response after transmission was **“Intelligible words.”** With mask 4 the tablet observed 469 frames, all 469 SACCH-valid. The gate released 908 words and the queue accepted all 908 with zero queue drops. The vocoder synthesized 906 speech words with zero errors. Two queued words did not reach synthesis. The sink received 840,912 mono 48 kHz samples. The stream or call validity check discarded 28,848 buffered samples, accounting for the difference from the 869,760 samples synthesized. There was one audio underrun, zero audio overruns, zero IQ gaps, zero reported sample-loss events and zero decoder-ring drops. The counters do not identify the specific validity transition.

**Follow-up (host).** The loss is 14,400 + 14,448 samples. A host test with synthetic calls reproduces a discard whenever a normal call ends (matching clear TX_REL), because the gate treated the end like a refusal and fenced speech that had already qualified. This fits the two call repeats in the run; the device has no per-event counter, so that attribution is inferred.

Both runs had zero RTL driver drops or overruns and zero Pluto DMA underflows or overflows. The harness restored rate and filter settings. Both Pluto TX gain readbacks were −89.75 dB after **each** run. These short demonstrations establish intelligibility with the known-clear bench waveforms. Full-call recovery, sustained performance and standards conformance remain open.

### Call-end drain fix

A matching clear TX_REL (same call type, source and destination as the open clear call) now closes the call without fencing, so queued and buffered speech plays out. Speech is still discarded at once on a protected or unsupported call, a change of call identity inside an open call, a bad, damaged or discontinuous frame inside an open call, a TX_REL that does not match, retune, mute, mode change and stream change. The new `nxdn_call_end` test failed before the change, discarding 23,520 (NXDN48) and 13,920 (NXDN96) samples, the same totals the private IQ replay fenced, and passes after it.

Host results with the fix, Release and ASan/UBSan each: NXDN receiver 2/2, voice gate 1/1, digital voice live 12/12, DMR conformance 7/7, DMR integration 2/2, D-STAR/YSF receive 1/1, dashboard preview 5/5. The private IQ replay now sends 261,120 (NXDN48) and 284,160 (NXDN96) samples to the sink, all 272 and 296 qualified words, with nothing fenced. None of this is a Tab5 or listening result. A compile-only bench build (`-NxdnBenchVoice -WithoutC6`, ESP-IDF 5.5.4) succeeds with 22% of the app partition free; it was not flashed. The conducted Tab5 results are in the next section.

### Review build on the Tab5, conducted runs after the fix

Image: this change as an uncommitted tree on `53dd37de`, `build-tab5-idf.ps1 -NxdnBenchVoice` with the C6 image, ESP-IDF 5.5.4, same driver commit as the December 3 build. Image SHA-256 `7fcae1c4c4f7bdf2da49be5a6f5118e27a8d7e9c6c43414495b0dfbbe896f868`, ELF prefix `f85bad49ea`, 4% of the app partition free. Application-only flash to COM17, hash verified; the previous 6 MiB app partition was read back first. Wiring as confirmed by Erik before transmitting: Pluto TX1, 30 dB pad, cable, COM17 V4L, no antennas, unused TX terminated; 915.000 MHz, 60 dB programmed attenuation, gain AUTO, bias off, 20 s per run. One serial session kept every line.

| Run | Frames / SACCH-valid | Words qualified = queued = synthesized | Sink samples | Discarded samples | Underruns | Erik heard |
|---|---|---|---|---|---|---|
| NXDN48 a | 235 / 235 | 896 | 860,160 | 0 | 1 | not listening |
| NXDN48 b | 235 / 235 | 896 | 860,160 | 0 | 1 | volume was about 6% (set by this test's setup script); no verdict |
| NXDN48 c, volume 255 | 235 / 235 | 896 | 860,160 | 0 | 1 | **Intelligible, complete** |
| NXDN96 a, volume 255 | 468 / 468 | 908 | 871,680 | 0 | 2 | **Intelligible, complete** |

Every run: sink samples equal synthesized words times 960, no queue drops, no vocoder errors, no IQ gaps, losses or ring drops, no driver drops or overruns, no stream stop, no Pluto DMA underflow or overflow, and both Pluto TX gains read -89.75 dB afterwards. This is the device confirmation of the call-end drain fix. Run a used the Pluto over the LAN; b, c and NXDN96 used USB, after a PC restart.

Decoder timers on this build: NXDN48 16.1 to 16.6 us per sample during the runs (39 to 40% of a core) and 15.7 us idle over 126 s; NXDN96 15.0 us (72%), lower than the 16.4 us read on December 3 with the same frontend, which shows how much these wall-time figures move between runs.

These are short demonstrations with known-clear bench waveforms. Live air, long calls, the protected-voice and lost-release paths on the device, and endurance were not tested.

### Decoder CPU before and after the receive filter and symbol tracking change

The change in `components/orcsdr_nxdn/src/frontend.cpp` (root raised cosine with inverse sinc, slower symbol offset and level tracking) is **not** behind the bench voice option: it affects default builds.

| Measurement | Before | After |
|---|---|---|
| Host, ns per sample, NXDN48 / NXDN96 (median of 9, three alternated runs) | 132.8 to 135.2 / 132.1 to 133.0 | 133.8 to 137.3 / 132.7 to 135.1 |
| Host, frontend construction | 16 to 18 us | 664 to 696 us |
| Tab5, NXDN48, us per 24 kS/s sample (share of one core) | 14.85 to 15.20 (36%) | 16.92 (41%) |
| Tab5, NXDN96, us per 48 kS/s sample (share of one core) | 13.65 to 15.35 (66 to 74%) | 16.39 (79%) |

Host timings are from a Ryzen 5 7600X under WSL (g++ 13.3, -O2), `origin/main` against this branch, on synthetic random symbols; they are not Tab5 figures. The per-sample FIR length is unchanged and the host shows no per-sample difference. Construction builds the new taps by numerical integration in double precision, which the ESP32-P4 does in software; it runs when the DV decoders are allocated, and its time on the Tab5 has not been measured.

The two Tab5 rows are **not a controlled comparison**. "Before" is the [2026-11-27 acceptance](../digital-voice/EFFICIENCY_ACCEPTANCE_2026-11-27.md) (different firmware, a 463.250 MHz channel); "after" is computed from the decoder timers in the December 3 runs (conducted synthetic speech, bench voice enabled). The figures are wall time, which preemption inflates. A like-for-like device "before" needs a flash of the earlier frontend and Erik's approval.

### Focused regressions and evidence

The following Release checks ran from the host build directory. The three CTests passed. The private IQ run also passed, including stale-queue checks for mute/unmute, retune, mode switch and receiver stop.

```sh
ctest -R '^(digital_voice_live|digital_voice_native_voice|nxdn_host_playout_contract)$' --output-on-failure
./dv_voice_tests --nxdn-iq ../nxdn48.cu8 ../nxdn96.cu8
```

At 240 kS/s, the production channelizer and audio service qualified, queued and synthesized 272 words for NXDN48 and 296 for NXDN96, with zero queue drops. Host sink sample counts were 237,600 and 270,240 respectively. The regression accounts separately for buffered samples discarded on invalidation.

Private evidence is under `F:/AI/OrcSDR-data/digital-voice/nxdn-native-20261203/tab5/`. Each mode has before/during/after serial snapshots, the bounded transmit log and final mute readback (`rf48-1-*`, `rf96-1-*`). Boot, flash, recovery and host test records are in the same directory.
