
## Host listening observation, 2026-12-03

After receiving the two host playout WAV filenames, the owner reported: `yes i hear voice.` The response confirms audible voice in host listening. Individual file results, phrase intelligibility, and agreement with the original recording remain unconfirmed. Physical Tab5 speaker listening remains pending.
When asked whether the words were intelligible in both the NXDN48 and NXDN96 host WAVs, the owner answered affirmatively. No phrase transcript was supplied. Agreement with the original phrase and physical Tab5 playback remain unverified.

## Reproduced host results

Source tree 1b66876d824d64fa19f47fa9b93fb996fdedb03a. Original development commit e1845856 and remote 82e63967 share this tree. Local reconciliation commit 456bd352 preserves both parents. Ubuntu-Gemini Release and Debug ASan/UBSan each passed all 14 tests (2 metadata, 1 gate, 11 digital voice). Sanitizer ctest logs are stored privately under synthetic/rev3/accept-san-{0,1,2}.log.

Rebuilt the private replay tool and ran run_synthetic.sh, compare_synthetic.py, more_speech.py and run_matrix.py. Input chunks of 1, 37 and 4096 produced identical results within each of the three tested geometries. Across three clips NXDN48 recovered 912/912 exact parameter words and NXDN96 recovered 908/912. On the first clip DSD-neo recovered 288 ordered exact words for NXDN48 and 304 for NXDN96. Both modes suppressed all six negative waveform categories. The impairment counts matched PLUTO_KNOWN_SPEECH_CHECKPOINT_2026-12-03.md.

The Release nxdn_playout_tests executable consumed the private orc_testing.dmr.frames input. Each mode produced 291840 mono 48 kHz samples from 304 words with zero simulated underruns and overruns. Each output matched SHA-256 306ab94f2542c61a0c9abc348750632cb3223d11108b43235f14055d701b6090. This test feeds identical wire words to both modes independently of IQ replay.

## Physical and production status

COM17 appeared in the Windows serial port inventory. Device identity and ownership still require verification. No device was flashed or keyed. Production queue, conformance review, hardware performance, sustained operation and separate physical listening results remain open.
