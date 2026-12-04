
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

### NXDN96

Erik's response after transmission was **“Intelligible words.”** With mask 4 the tablet observed 469 frames, all 469 SACCH-valid. The gate released 908 words and the queue accepted all 908 with zero queue drops. The vocoder synthesized 906 speech words with zero errors. Two queued words did not reach synthesis. The sink received 840,912 mono 48 kHz samples. The stream or call validity check discarded 28,848 buffered samples, accounting for the difference from the 869,760 samples synthesized. There was one audio underrun, zero audio overruns, zero IQ gaps, zero reported sample-loss events and zero decoder-ring drops. The counters do not identify the specific validity transition.

Both runs had zero RTL driver drops or overruns and zero Pluto DMA underflows or overflows. The harness restored rate and filter settings. Both Pluto TX gain readbacks were −89.75 dB after **each** run. These short demonstrations establish intelligibility with the known-clear bench waveforms. Full-call recovery, sustained performance and standards conformance remain open.

### Focused regressions and evidence

The following Release checks ran from the host build directory. The three CTests passed. The private IQ run also passed, including stale-queue checks for mute/unmute, retune, mode switch and receiver stop.

```sh
ctest -R '^(digital_voice_live|digital_voice_native_voice|nxdn_host_playout_contract)$' --output-on-failure
./dv_voice_tests --nxdn-iq ../nxdn48.cu8 ../nxdn96.cu8
```

At 240 kS/s, the production channelizer and audio service qualified, queued and synthesized 272 words for NXDN48 and 296 for NXDN96, with zero queue drops. Host sink sample counts were 237,600 and 270,240 respectively. The regression accounts separately for buffered samples discarded on invalidation.

Private evidence is under `F:/AI/OrcSDR-data/digital-voice/nxdn-native-20261203/tab5/`. Each mode has before/during/after serial snapshots, the bounded transmit log and final mute readback (`rf48-1-*`, `rf96-1-*`). Boot, flash, recovery and host test records are in the same directory.
