# Digital Voice protocol expansion plan — 2026-11-29

## Recommended sequence
1. P25 Phase 1 extraction/adapter — highest Pacific Northwest public-safety value. The hardware-independent decoder core has now been extracted to components/orcsdr_p25; the Tab5 device adapter, IMBE voice path, dashboard and profile store remain app-owned. Host and ESP-IDF 5.5.4 firmware builds now pass (the latter with -WithoutC6). Remaining gates are unchanged output parity, Tab5 CPU/PSRAM/flash profiling and live-RF acceptance.
2. YSF metadata IQ frontend — strong amateur value; hard-bit FICH decoder already exists in components/orcsdr_digital_voice_rx.
3. D-STAR metadata IQ frontend — strong amateur value; hard-bit radio-header decoder already exists.
4. TETRA metadata-only — major Europe/international transport, public-safety and utility use, lower local value and incompatible with current narrow profile.
5. dPMR metadata-only — business/industrial use in parts of Europe and Asia; lower local scanning priority.
6. EDACS / ProVoice — legacy US trunked systems; justify against a locally relevant system before spending flash.

## Physical layer and front-end fit
Current chain: 240 kS/s CU8 to 48 kS/s complex baseband, then 8.2 kHz low-pass. Nyquist is ±24 kHz, but useful passband is constrained by the 8.2 kHz filter. Allocated channel width is not the same as occupied spectrum.

| Protocol | Modulation / rate | Nominal channel | Fit to current profile |
|---|---|---:|---|
| P25 Phase 1 | C4FM/CQPSK; 4800 symbols/s, 9600 bit/s | 12.5 kHz | Plausible for C4FM with matched filtering; validate offset and simulcast CQPSK separately. |
| YSF DN | C4FM; 4800 symbols/s | 12.5 kHz | Plausible; deviation and filter margin need measured validation. |
| D-STAR DV | GMSK; 4800 bit/s | occupied bandwidth max 6 kHz (JARL) | Fits nominally; needs GMSK timing/polarity acquisition. |
| TETRA | pi/4-DQPSK; 18000 symbols/s | 25 kHz | Does not fit 8.2 kHz LPF. |
| dPMR | 4FSK narrowband | 6.25 kHz class | Likely fits; pin ETSI edition and exact symbol/deviation figures before implementation. |
| EDACS / ProVoice | Variant-specific | channel-plan dependent | Unconfirmed; require authoritative air-interface sources. |

TETRA minimum design: a separately configured wide profile, retaining the 240 kS/s source and producing at least 64 kS/s complex samples with a suitable low-pass. 64 kS/s gives 32 kHz Nyquist and room for a 25 kHz channel only if transition/passband are correctly designed. Keep DMR/NXDN on 48 kS/s. Do not run both profiles simultaneously on one channel unless CPU/PSRAM profiling allows it. Cost is unmeasured; prototype and benchmark before acceptance.

## Metadata-first deliverables
| Protocol | First useful event, only after integrity checks | Codec — not approved |
|---|---|---|
| P25 Phase 1 | BCH/parity-validated NID, NAC and DUID; then FEC/CRC-validated link control source/destination/group and encryption indicator | IMBE; patent/licensing approval required |
| YSF | FICH fields after convolutional decode, Golay checks and CRC; do not claim callsign/DG-ID unless separately decoded from protected fields | AMBE+2 common in DN; rights unresolved |
| D-STAR | DV radio header after descramble, deinterleave, Viterbi and X.25 CRC; MY/UR/RPT fields | AMBE; rights unresolved |
| TETRA | Broadcast/system information including MCC/MNC, colour code and location area after specified integrity checks | ACELP-family; exact profile/rights unresolved |
| dPMR | Validated colour code, call type and source/destination identities | AMBE+2; rights unresolved |
| EDACS / ProVoice | Validated system/group/unit fields; exact first deliverable depends on variant | ProVoice IMBE-family; rights unresolved |

No vocoder work in this phase. Encrypted traffic is identified as encrypted and never decrypted.

## Integration contract
- Decoder libraries live in components/orcsdr_<protocol>; no UI/app dependencies.
- Extend dv_radio only after host tests pass. Preserve DMR/NXDN mask values. Auto mode rotates only enabled decoders within a bounded dwell.
- Events carry protocol, evidence/integrity level, explicit validity flags, frequency, time/epoch and protocol metadata. Sync-only candidates never enter discovery.
- Discovery persists protocol byte, frequency, area kind and area in DVDB1. Preserve DVDB1 parsing; version only when schema changes, and test old-file import and new-version roundtrip.
- Audit Protocol handling in digital_voice_dashboard_model.hpp/.cpp, scanner plan masks/persistence, dv_radio, discovery bridge/table, event log serializer, LIVE chips/modulation label, SYSTEMS, SIGNAL, serial status and exports.
- UI drawing remains UI-owner-only and partial. No worker drawing or main.cpp growth. Serial commands belong in serial_<family> modules.

## Test gates per protocol
1. Primary-spec record with edition and clause/table/figure for every numeric constant; unknown values are UNCONFIRMED and block implementation.
2. Independent clean-room synthetic test oracle with valid FEC/CRC vectors and independently cross-checked CRC/FEC.
3. Frequency/timing/noise/fading/polarity/adjacent-channel sweeps; thousands of noise-only windows with zero false identities.
4. Random/truncated-input fuzzing, ASan/UBSan and bounded-time test.
5. CU8 corpus replay at 240 kS/s. Without genuine capture, real-RF remains UNVERIFIED and exact capture requirements are supplied.
6. Host live (7 suites), dashboard (5 suites), component tests; then ESP-IDF build, Tab5 CPU/PSRAM/flash measurement, then live RF acceptance on COM17 and COM39.

## Resource envelope and staged work
Reported free app partition: about 0x4FD30 bytes (~326 KiB), a hard scarce resource. Decoder state remains in PSRAM; hot state in internal RAM is prohibited by measured regression. Accepted Tab5 references: DMR ~4.7–4.9 us per delivered sample, NXDN48 ~15 us, NXDN96 ~15 us (single 13.65 us reading is not a stable result). New stages must remain below 40% of one core.

Flash/PSRAM/CPU estimates for new IQ frontends are not credible from hard-bit cores alone. Measure compiled object/firmware deltas and Tab5 runtime costs. Ship independently: P25 extraction/parity; YSF IQ frontend + FICH; D-STAR GMSK frontend + header; dPMR narrowband metadata; TETRA wide-profile + broadcast metadata; EDACS/ProVoice only if relevance and source evidence justify.

## Primary-source ledger
- D-STAR: JARL, D-STAR System / Technical Requirements for the Wireless System. GMSK is among supported modulation methods; max data rate 4.8 kbit/s; occupied bandwidth max 6 kHz. https://www.jarl.com/d-star/shogen.pdf. Also JARL D-STAR Amateur Radio Standard: https://www.jarl.org/English/7_dstar/STD7_0_E.pdf. Pin exact edition/clause before treating every FEC/header constant as final.
- YSF: Yaesu, Amateur Radio Digital Specifications, Version 1.02. Official PDF cited by existing component README: https://www.yaesu.com/Files/DFDF4D53-1B78-7375-E6C7A6E4B192BE13/Yaesu_Amateur%20Radio%20Digital%20Specs_1V02_EN-GB.pdf. Verify exact clause/figure references before release.
- P25: TIA-102.BAAA Common Air Interface family. Public summary: Zetron, P25 Radio Systems Training Guide (2023), https://www.zetron.com/wp-content/uploads/2023/12/TG-001-5-0-0-P25-Training-Guide_rebrand.pdf. Normative TIA edition remains authoritative.
- TETRA: ETSI EN 300 392-2, Voice plus Data; Part 2: Air Interface. Obtain applicable edition and clause tables before implementing frame/FEC constants.
- dPMR: ETSI TS 102 658 and TS 102 490. Pin editions and clause tables for modulation, symbol rate, frame/FEC/CRC before implementation.
- EDACS/ProVoice: authoritative specification provenance and exact constants remain UNCONFIRMED; no implementation authorized.

## Licensing and patents
The repository is AGPL-3.0-or-later according to existing component documentation. Clean-room code still needs source provenance and repository-license compatibility review. AMBE/AMBE+2, IMBE and TETRA ACELP may involve proprietary technology, patents or separately licensed binaries. No codec is approved. Obtain written owner approval and legal review before importing, reusing or implementing one.
