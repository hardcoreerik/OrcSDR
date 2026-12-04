# NXDN native voice: host evidence, 2026-12-03

Status: experimental, receive-only, host-only. Not a firmware playback or intelligibility claim. Worktree branch agents/nxdn-native-voice-20261203 from main 43bc067caec1b2899c534eab92565fcb164a48cf. Historical own-code gate from 72cfaaac0a27416327418b9d057a37c5a8b20e2b was manually ported, not merged. No external decoder source imported.

## Evidence
All three private CS16 fixtures were recovered from the REA-Results remote-tracking branch and verified against previously recorded digests. Capture data, decoded parameters, identities, and speech remain outside the repository. References are aggregate measurements only.

| Replayed real recording | NXDN48 voice (1.2 s) | NXDN96 voice (0.8 s) | NXDN96 control (1 s) |
|---|---:|---:|---:|
| Production frontend strict exact-sync LICH | 12 | 18 | 21 |
| Diagnostic near-sync-inclusive LICH | 12 | 19 | 22 |
| Raw candidates strict | 48 | 36 | 0 |
| Raw FEC corrected bits (existing hard Golay metric) | 0 | 16 | 0 |
| Raw uncorrectable C0 | 0 | 0 | 0 |
| Independent AMBE records | 52 | 36 | 0 |
| Raw exact parameter matches in ordered alignment | 38 | 31 | 0 |
| Historical gate through production frontend | 0 | 32 | 0 |
| Gated exact parameter matches in ordered alignment | 0 | 28 | 0 |
| Gated corrected bits | 0 | 13 | 0 |
| Qualified PCM frames (20 ms) | 0 | 32 | 0 |
| PCM samples | 0 | 5120 | 0 |

Ordered alignment is not a complete time-aligned BER measurement: NXDN48 paired 40 frames with 3 bit differences across the pairs, NXDN96 raw paired 36 with 10 differences; gated NXDN96 paired 32 with 9 differences. NXDN48 compact 24 kS/s frontend acquired 11 exact frames / 44 raw candidates and zero gated candidates. Nine scratch timing-loop gain settings (0.05 through 1.0) did not recover a complete gate sequence; no timing change adopted. The old offline extractor's 16 NXDN48 frames are not reproduced by the production frontend; frame losses prevent a complete four-part SACCH assembly. NXDN96 count reproduces the old 32; the measured correction count is 13 versus the historical 3, potentially due to slicing and correction accounting differences, not fully isolated.

Independent oracle: published DSD-neo v2.14.0 Windows binary, archive SHA256 88cad6b6393880c32004f966aec868046719a177a2953294acb8fd8def0f88b4 verified against release digest. Black-box only, no GPL source inspected or copied. Native IQ replay of two-channel 48 kHz 16-bit WAV wrappers, with -fi or -fn, --iq-replay-rate fast, -o null, --frontend none, --frame-log and -Z; no keys or hardware. Reference sync counts 14/19/24; AMBE records 52/36/0; correction totals 6/4/0. PCM proof limited to the hash-pinned NXDN96 fixture with all 18 FACCH1 VCALL payloads independently matching, EHR and non-ciphered fields confirmed before synthesis. No arbitrary unknown/protected call synthesis. Publicly indexed NXDN TS 1-A v2.0 text, VCALL layout p87 and tables 6.5-9/10/25/26 p150/159 corroborate relevant fields. Official full copy and complete normative FACCH audit still outstanding; official NXDN Forum access is through its guest/member process. The source implementation remains experimental.

NXDN96 PCM: mono signed 16-bit LE 8 kHz, 32 nonzero frames, 0 uncorrectable C0, 0.64 s. SHA256 85b31fbf295c0e07a9be82df869fae58f00ec09fc5687eec7d425fd44c502a33. WAV SHA256 b6591c880ef1e5e202dfe505fab3d949ba4b70eae4a9f7ce74cdd7005b84a633. All three recordings' parameter records match the historical gate port byte-for-byte for chunk sizes 1,37,4096. NXDN96 PCM likewise identical for all chunks and pre/post shared vocoder refactor. No PCM artifact for the other recordings. No person has yet confirmed intelligibility.

## Code and tests
Frame observations now carry all information dibits and validated same-frame SACCH status, preserving existing metadata callback. New bounded host-only FACCH1 and voice gate modules, rejecting unknown, protected, unsupported, mixed, invalid and discontinuous input. Shared AMBE72 FEC-only API returns 49 unpacked bits only on qualified clear calls; uses same internal extraction helper as the existing vocoder. The production speaker/scanner path is unchanged. The legacy DECODER_STATUS statement that NXDN is absent from Tab5 is stale: dv_radio.cpp already runs both signalling modes.

Host tests: NXDN metadata/reassembly 2/2 Release and 2/2 ASan/UBSan; new gate 1/1 Release and 1/1 ASan/UBSan (144 single-bit FACCH channel errors corrected, synthetic negative cases); full digital_voice_live regression 10/10 Release and 10/10 ASan/UBSan, including native voice and shared parameter API tests. These are not device tests. Full single-bit logical control-field matrix, cross-protocol negative replay through the new gate and complete reference frame matching are still pending.

## Reproduction
From the worktree in Linux, use separate build dirs:
```sh
cmake -S components/orcsdr_nxdn -B /var/tmp/nxdn-meta -DCMAKE_BUILD_TYPE=Release
cmake --build /var/tmp/nxdn-meta -j6
ctest --test-dir /var/tmp/nxdn-meta
cmake -S components/orcsdr_nxdn_voice -B /var/tmp/nxdn-gate -DCMAKE_BUILD_TYPE=Release
cmake --build /var/tmp/nxdn-gate -j6
ctest --test-dir /var/tmp/nxdn-gate
cmake -S tests/digital_voice_live -B /var/tmp/nxdn-dv -DCMAKE_BUILD_TYPE=Release
cmake --build /var/tmp/nxdn-dv -j6
ctest --test-dir /var/tmp/nxdn-dv
```
For separate Debug sanitizer builds add respectively -DORC_NXDN_SANITIZERS=ON, -DORC_NXDN_VOICE_SANITIZERS=ON, -DORC_DV_LIVE_SANITIZERS=ON. Local private replay scripts and logs: F:/AI/OrcSDR-data/digital-voice/nxdn-native-20261203. Reproduce with run_reference_iq.py, run_fec_probe.sh, compare_parameters.py, prepare_pcm_reference.py, run_pcm_probe.sh, verify_port.sh in that evidence directory; shell scripts run under WSL. Do not publish their inputs or outputs containing radio content.

## Gate disposition
1. Historical reproduction investigated: count discrepancy documented; positive NXDN96 PCM and silent control; NXDN48 remains unresolved.
2. Partial: coherent frame observations and shared parameter API added; independent mismatches and cross-protocol negatives prevent acceptance.
3. Not passed: experimental host gate only, complete conformance matrix and both real WAVs absent.
4. Not started: independent long known-clear speech vector and impairment testing.
5. Not started: no Tab5 flash, device access, new CPU/memory/queue measurements or speaker proof.
6. Not started: no RF transmission or live-air tests. Specific conducted TX approval and confirmed physical chain still required per owner rules.

No firmware release, commit, push, or PR. AMBE+2 patent/licence determination remains owner review before any release. No claims that either rate plays intelligibly on Tab5 yet.
