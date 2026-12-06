# FLEX Application-Layer Investigation and Decoder Architecture

**Date:** 2026-12-06  
**Branch:** `antigravity/flex-app-layer` (stacked on `origin/antigravity/pocsag-db-verifier` @ `7cfd58ea`)  
**Scope:** Application-layer transport decoding, protocol/security separation, and privacy-safe capture replay verification. Contains no decoded message bodies, subscriber identifiers, or capcodes.

---

## 1. 12-Stage FLEX Decoding Pipeline Map

| Stage | Module / Location | Status Before | Status After |
|---|---|---|---|
| 1. RF acquisition | `esp_rtl_sdr` / `main.cpp` | Complete (960 kS/s & 2.304 MS/s DDC) | Unchanged |
| 2. FLEX synchronization | `ui/flex_decoder_core.cpp` (`on_sync1_symbol`) | Complete (1600/3200/6400 bps) | Unchanged |
| 3. Symbol demodulation | `ui/flex_decoder_core.cpp` (`step_timing`, `on_payload_symbol`) | Complete (2-FSK & 4-FSK Gray) | Unchanged |
| 4. FLEX word decoding | `ui/flex_decoder_core.cpp` (`finish_block`) | Complete | Unchanged |
| 5. BCH/error correction | `ui/flex_decoder_core.cpp` (`correct_codeword_soft`) | Complete (Chase-2 up to 3 bits) | Unchanged |
| 6. Address/vector ID | `ui/flex_decoder_core.cpp` (`decode_phase`) | `vtype=0` (`SECURE`) skipped | `vtype=0` parsed & tagged `VectorType::flex_secure` |
| 7. Page extraction | `ui/flex_decoder_core.cpp` | Complete | Unchanged |
| 8. Fragment reconstruction | `ui/flex_decoder_core.cpp` (`FragSlot`) | Spliced `" ... "` on gap; no dedup | FNV-1a dedup, adjacent OOO reorder, `frag_gap` flag without text corruption |
| 9. FLEX message classification | `ui/flex_decoder_core.cpp` | Mixed vector type & heuristic `encrypted` | Separated `VectorType` from application-layer classification |
| 10. Application-layer interpretation | `core/pager_app_layer.hpp/.cpp` | **Missing** (only `looks_encrypted_armored()` heuristic) | Registered decoder pipeline (`armor64_0x30_lsb`, `hex`, `text_ascii7`, `unknown_opaque`) |
| 11. Security identification | `core/pager_app_layer.hpp/.cpp`, `ui/pocsag_keys.hpp` | Unpacked opaque strings labeled `ENCRYPTED`; silent MSB fallback in `KeyRing` | Distinct `SecurityClass` states; explicit `try_decrypt_transport()` without silent MSB fallback |
| 12. User-facing presentation | `ui/pocsag_dashboard.cpp`, `ui/main.cpp`, `ui/serial_pocsag.cpp` | Showed `ENCRYPTED` / `Sender-encrypted (RF clean)` | Shows `OPAQUE A64` / `SECURE VEC` / `TEXT`, transport, decoded byte length, `16B` alignment, and `RTL_POCSAG_APPSTATS` |

---

## 2. Application-Layer Research Findings

### Reference Decoder Comparison (`F:\AI\RSA-Sandbox`)
Inspection of five open-source FLEX/POCSAG decoders established that **none** implement a second-stage application decoder on FLEX `ALPHANUMERIC` payloads:
- `multimon-ng` (`demod_flex_next.c` @ `10c0aeb68bc7`): distinguishes vector types `0` (`SECURE`), `5` (`ALN`), `6` (`BIN`), splits `SECURE` by subtype, no second-stage ALPHA decoder.
- `SDRTrunk` (`FlexMessageParser.java` @ `cdeff95e9a07`): maps vector `0` -> `SECURE`, `5` -> `ALPHANUMERIC`, `6` -> `BINARY`, no second-stage decoder.
- `SDRangel` (`pagerdemodflex.cpp` @ `b95ea96fe64f`), `GNU Radio gr-pager` (`flex_frame.cc` @ `7df10f41709a`), and `PDW` (`Flex.cpp` @ `6e18d3c92933`): none implement a second-stage ALPHA application decoder.
- Public literature: IANA `application/vnd.motorola.flexsuite` specifies standard Base64 over text transports; `text/vnd.motorola.reflex` specifies Pack7; Motorola FLEXsuite DSI/ADSI/KMR specs are NDA-gated; `sam-k/pager-sec` uses ChaCha-based AEAD. No published open spec matches the `0x30..0x6F` LSB-first 6-bit armor.

### Observed Structure on `flex-931862500-20261206-080147-189s.cu8`
- **Alphabet:** 64 contiguous ASCII symbols `0x30` (`'0'`) through `0x6F` (`'o'`). All 64/64 symbols appear; inner-symbol bit-1 frequencies are `[0.4995, 0.4956, 0.5136, 0.5090, 0.5161, 0.5034]`.
- **Bit-order proof:** Across the 18 valid unique payloads in `multimon-flex-next.jsonl`, LSB-first 6-bit-to-8-bit unpacking yields **18/18 zero trailing pad bits** (`10/10` with `len % 4 == 2` have top 4 bits `0000`; `3/3` with `len % 4 == 3` have top 2 bits `00`), whereas MSB-first matches only **7/18**.
- **Byte structure:** Unpacked lengths are `64..192` bytes (all divisible by 16), Shannon entropy `7.824 bits/byte`, printable ASCII ratio `0.38` (uniform random expectation `0.371`).
- **Block determinism:** Across 133 16-byte blocks (87 distinct), 4 message pairs share an identical 16-byte block at block index 3 despite differing preceding blocks 0, 1, and 2, and identical initial prefixes repeat across different capcodes. This contradicts random-IV CBC (`cbc_prefix` in `pocsag_keys.hpp`) and is consistent with stateless 16-byte block processing under a shared group key, without establishing the specific cipher algorithm.
- **Capcode segregation:** 24 capcodes received plain text only, 9 received `0x30..0x6F` armor only, 0 mixed.

---

## 3. Before / After Capture Replay Comparison

Capture: `F:\AI\OrcSDR-data\captures\flex-931862500-20261206-080147-189s.cu8` (`250 kS/s`, `189.268 s`, `931.8625 MHz`).

| Metric | multimon-ng `FLEX_NEXT` (22.05 kHz WAV) | OrcSDR Before (`looks_encrypted_armored`) | OrcSDR After (`FlexDecoder` + `pager_app_layer`) |
|---|---|---|---|
| Syncs / Mode | — (WAV input) | `25` (`FLEX 3200/4`) | `25` (`FLEX 3200/4`) |
| Logical ALN Messages | `79` (`53` complete + `26` reassembled) | `80` (`80` complete) | `80` (`80` complete, `0` bad-word) |
| Plain Text | `55` | `56` | `56` (`TEXT`, `ASCII-7`) |
| `0x30..0x6F` Armored | `24` (`18` valid unique) | `24` labeled `ENCRYPTED` | `24` labeled `OPAQUE A64` (`ARMOR64-LSB`, `BIN16`, `18` valid unique) |
| Falsely Labeled `ENCRYPTED` | — | `24` | `0` |
| Capcodes (Plain / Opaque / Mixed) | `24 / 9 / 0` | `24 / 9 / 0` | `24 / 9 / 0` |

Reproducible commands:
- `bash tools/test-pager-app-layer.sh`
- `bash tools/test-flex-core.sh`
- `bash tools/flex_capture_replay/run_replay.sh`
- `python3 tools/flex_capture_replay/audit_multimon_jsonl.py`
