# NXDN known-speech / Pluto bench checkpoint — 2026-12-03

Experimental host-only continuation of NATIVE_VOICE_PROGRESS_2026-12-03.md. Earlier measurements in that file are historical, not current after the receive filter change. Branch agents/nxdn-native-voice-20261203; no commit/push/flash/TX. No source from the independent DSD-neo reference imported. All captures and private waveform, parameter and PCM artifacts stay on NewcorePC.

## Changes
- Receive filter now includes the TS 1-A §3.5 inverse-sinc term with RRC, evaluated at construction using existing FIR storage; symbol DC/absolute tracking gains 0.001/0.005. No new per-sample filter operation or heap allocation. P4 construction time and throughput not measured.
- Old metadata IQ regression failed with the new filter (rectangular pulses and 1800 Hz deviation at both rates). Test waveform corrected to independent time-domain rectangular pulse plus RRC and actual deviations, retaining 350 Hz offset. Release and sanitizer suites pass; the old nonconforming rectangular fixture is not claimed to pass.
- Narrow gate now rejects nonzero CC option and compares all 80 bits of the closing VCALL with the opening duplicated FACCH payload, not only selected fields. Conservative lab restriction, not assertion that all other CC options indicate encryption.
- Added 80 logical one-bit closing VCALL mutation cases with recomputed valid CRCs; 16 individual nonzero CC/cipher/key bit cases per rate; existing 144 single-bit FACCH channel cases retained.
- Added standalone NXDN waveform generator, CMake lab replay target, and host-only gate-to-existing-PCM-engine integration contract. No actual firmware audio queue or service wiring enabled.

## Clean known-speech IQ replay (rev3)
Three locally authored synthesized clips, first 304 words each (6.08 s). 48 kS/s IQ, compact production geometry for NXDN48 (decimate to 24k); 96 uses 10 samples/symbol; explicit CompactFrontend cross-check byte-identical to general Frontend. First clip: all 304 qualified at both rates and zero C0/Golay corrections reported, but one unprotected parameter bit differs (word 176, zero-based bit 46). Eight scratch cutoff/level variants did not remove it; none adopted.

| Clip | NXDN48 qualified / exact | NXDN96 qualified / exact |
|---|---:|---:|
| testing | 304 / 304 | 304 / 303 |
| noproblem | 304 / 304 | 304 / 303 |
| zugzug | 304 / 304 | 304 / 302 |
| Total | 912 / 912 | 912 / 908 |

DSD-neo v2.14.0 black-box native IQ replay of testing rev3: 288/288 recovered exact NXDN48 words (16 fewer than sent), 304/304 exact NXDN96. Not an independent full transmitter oracle; waveform made by first-party generator, external AMBE encoder is a separate process. Earlier revision 2 lost four NXDN96 frames; revision 3 adds acquisition headers. Nine rev3 runs (48 full, 48 compact, 96 full, each chunk 1/37/4096) produce identical parameter/PCM files within each geometry. 96 compact chunk 4096 matches full. Private local artifacts include 8k known-speech WAVs; no human listening result.

Prior session real-fixture replay with revised filter: NXDN48 raw 52 (full and compact), 16 experimental gate candidates; NXDN96 raw 36, gated 32, gated correction count 3; control recording zero. Real NXDN48 independent privacy and parameter conformance still not accepted; no new real-capture audio synthesis this session.

## Deterministic impairment matrix
One speech clip per rate, fixed RNG seed 20261203, additive complex white noise with SNR defined across the full 48 kS/s sample band before receiver filtering. Counts are qualified words / ordered exact matches to expected, not time-aligned BER and not measured RF sensitivity.

| Condition | NXDN48 | NXDN96 |
|---|---:|---:|
| Clean and +/-350, +/-750 Hz offsets (each) | 304/304 | 304/303 |
| 30 dB | 304/304 | 304/303 |
| 20 dB | 304/304 | 304/303 |
| 12 dB | 304/304 | 304/300 |
| 6 dB | 272/270 | 280/250 |
| 0 dB | 80/46 | 0/0 |

Six negative IQ categories per rate (DMR, P25, YSF, D-STAR known generated speech, unmodulated carrier, white noise): no qualified words and no PCM. Finite vectors only, not proof of zero false positives generally.

## Existing audio engine contract
Host-only nxdn_playout_tests.cpp. Synthetic SACCH/FACCH gate frames with private known-speech AMBE72 words; this test bypasses IQ and is separate from IQ replay. 19 batches of 16 (48) and 76 batches of 4 (96), simulated 5 ms pump, maximum 3 codec words/pump, existing Engine::handle_pcm8k and default 250 ms buffering with AGC. Each produced 291840 48 kHz mono samples (283111 nonzero), peak 29803, 0 underruns/overruns, no rejected words. PCM byte-identical between rates; SHA256 306ab94f2542c61a0c9abc348750632cb3223d11108b43235f14055d701b6090. Synthetic ETSI null lifecycle test verifies protected notice, pending backlog, mute, explicit discontinuity flush, and no IDs. Explicit normal-end call drains validated tail. This is not a live queue, no actual cross-thread mailbox, no hardware timing, and no claim of verified TX_REL/epoch transport. Existing PCM engine counts its input as speech; a production NXDN integration must expose protocol-aware silence/error stats, avoid DMR recorder labels, preserve actual end/gap semantics, fence stale queued messages by stream/retune epoch and handle AUTO single-mode ownership.

## Pluto dry run
Existing transmitter harness at ba8553bb, 600 kS/s chip-FIR; 915 MHz, 0.15 s gap. 48: 6.715 s signal, 6.865 s cycle, 16476000 bytes; 96: 6.6325 s signal, 6.7825 s cycle, 16278000 bytes. Both below 16777216-byte limit. Both dry runs succeeded without hardware. 60 dB programmed plus hypothetical 30 dB pad yields -77 dBm estimated, not measured; physical pad value and complete wiring not confirmed by this test. No TX.

## Reproduction
See tools/dv_pluto/README.md; use host CMake targets. Private evidence root F:/AI/OrcSDR-data/digital-voice/nxdn-native-20261203/synthetic/rev3. Scripts run_synthetic.sh, compare_synthetic.py, run_matrix.py, more_speech.py, make_playout_wav.py. Private matrix.log and more_speech.log. All voice/parameter files remain private.
Release and sanitizer verification: metadata/reassembly 2 each, gate 1 each, digital_voice_live 11 each (including new playout test); see final test run. Independent reference and native receiver mismatch remains, especially NXDN96. Full normative/privacy conformance, true 240 kS/s RF chain, actual queue integration, device performance and intelligibility are not yet accepted. No firmware flash or RF. Preserve separately approved conducted-TX requirement and COM17-only rule.
