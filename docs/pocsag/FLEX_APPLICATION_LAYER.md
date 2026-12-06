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
| 8. Fragment reconstruction | `ui/flex_decoder_core.cpp` (`FragSlot`) | Spliced `" ... "` on gap; no dedup | Exact-byte `memcmp` dedup (`vtype=5` & `vtype=6`), wraparound-safe reorder, `frag_gap` & `truncated` flags without text corruption |
| 9. FLEX message classification | `ui/flex_decoder_core.cpp` | Mixed vector type & heuristic `encrypted` | Separated `VectorType` from application-layer classification |
| 10. Application-layer interpretation | `core/pager_app_layer.hpp/.cpp` | **Missing** (only `looks_encrypted_armored()` heuristic) | Registered decoder pipeline (`armor64_0x30_lsb`, `hex`, `text_ascii7`, `encoded_text`, `unknown_opaque`) |
| 11. Security identification | `core/pager_app_layer.hpp/.cpp`, `ui/pocsag_keys.hpp` | Unpacked opaque strings labeled `ENCRYPTED`; printable-only plausibility accepted as decrypt success | Distinct `SecurityClass` states; 7-stage `DecryptResult`/`DecryptStatus` with explicit `PaddingMode`, binary plaintext support, and `authenticated = false` for legacy modes |
| 12. User-facing presentation | `ui/pocsag_dashboard.cpp`, `ui/main.cpp`, `ui/serial_pocsag.cpp` | Showed `ENCRYPTED` / `Sender-encrypted (RF clean)` | Shows `OPAQUE A64` / `CAND A64` / `APP DATA` / `CAND DEC` / `APP VALID` / `AUTH DEC` / `DEC FAIL` / `SECURE VEC` / `TEXT`, `RTL_POCSAG_APPSTATS`, `RTL_POCSAG_PAGE_FILTER`, `RTL_POCSAG_PAGE_SELECT` |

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
- `bash tools/test-pocsag-crypto.sh`
- `bash tools/test-flex-core.sh`
- `bash tools/test-pocsag-core.sh`
- `bash tools/test-pocsag-dashboard-render.sh`
- `bash tools/test-pocsag-verifier.sh`
- `bash tools/flex_capture_replay/run_replay.sh`
- `python3 tools/flex_capture_replay/audit_multimon_jsonl.py`

---

## 4. Hardening Architecture (`pocsag_keys.hpp`, `pager_app_layer`, `flex_decoder_core`)

### 7-Stage Decryption Pipeline (`ui/pocsag_keys.hpp`)
`KeyRing::decrypt_transport()` separates:
1. **Transport decoding:** strictly matches `TransportEncoding` (`armor64_0x30_lsb` or `hex`) without heuristic fallback.
2. **Cipher transform:** AES-128 / AES-192 / AES-256 (`ecb`, `cbc`, `cbc_prefix`) using exact capcode match first, then wildcard `*` fallback (`matched_wildcard` recorded).
3. **Explicit padding validation (`PaddingMode`):** `pkcs7` (default; rejects any invalid PKCS#7 pad length or byte mismatch as `DecryptStatus::invalid_padding`), `none` (requires exact 16-byte block alignment), or `null_pad` (strips trailing `0x00` bytes). Never falls back from `pkcs7` to null-stripping.
4. **Raw buffer & overflow checks:** preserves arbitrary binary plaintext (`out_raw`, `raw_len`) and returns `DecryptStatus::output_buffer_overflow` instead of silent truncation.
5. **Plaintext plausibility inspection:** records `printable_ascii` and `is_binary` without rejecting binary application plaintext; formats bounded `BIN:...` preview for UI display.
6. **Authentication flag:** `authenticated` is explicitly `false` for all legacy unauthenticated ECB/CBC modes (never reports `authenticated_plaintext` without a MAC/AEAD).
7. **Structured classification (`DecryptStatus`):** 14 distinct states (`not_attempted`, `no_applicable_key`, `unsupported_algorithm`, `unsupported_mode`, `invalid_transport`, `invalid_ciphertext_length`, `invalid_padding`, `candidate_plaintext`, `application_validated_plaintext`, `authenticated_plaintext`, `authentication_failure`, `malformed_app_payload`, `output_buffer_overflow`, `internal_error`).

Independent reference verification (`tools/generate_crypto_vectors.py` via Python `cryptography`/OpenSSL + `tests/pocsag_crypto_tests.cpp`) verifies NIST FIPS-197 AES-128/192/256 KATs, OpenSSL ECB/CBC/CBC-prefix vectors, binary plaintext preservation, `null` vs `pkcs7` padding separation, wrong-key `invalid_padding` vs 1-in-256 wrong-key PKCS#7 coincidence (`candidate_plaintext`, `authenticated == false`), and overflow protection.

### False-Positive & Fragment Hardening
- **`is_armor0x30_candidate`:** requires all four symbol classes (`0-9`, `A-Z`, `[a-o]`, and `[;<=>?@[\]^_\`]`), rejects URLs, JSON/KV/CSV punctuation, 4+4 space-delimited word runs, and short `< 21`-char tokens without falling back to arbitrary entropy thresholds (`0/11` false positives in `tests/pager_app_layer_tests.cpp`, `0` false positives on capture replay).
- **`FlexDecoder` fragment reconstruction (`ui/flex_decoder_core.cpp`):** replaced FNV-1a dedup with exact-byte `memcmp` across `vtype=5` (`ALPHA`) and `vtype=6` (`HEX`), handles `3->0->1->2->0` sequence wraparound, interleaved capcodes/`msg_n`, `reset()` mid-message, 24-frame timeout eviction, 17-slot buffer exhaustion eviction, and propagates `msg.truncated` into `classify_and_decode()`.

### Measured Memory & Replay Timing (`replay_flex_cu8`)
- `sizeof(FlexDecoder) = 21,976` bytes, `sizeof(pocsag::Message) = 724` bytes, `sizeof(pager_app::AppResult) = 12` bytes, `sizeof(pocsag_keys::KeyRing) = 1,928` bytes.
- Host replay timing over `189.268 s` (`7,267,890` samples @ `38.4 kHz`): `decode_total_ms = 236.383 ms` (`32.5 ns/sample`).

### Stacked-Branch Integration Plan
- Base branch: `origin/antigravity/pocsag-db-verifier` (`7cfd58ea`).
- Feature branch: `antigravity/flex-app-layer`.
- Merge order: merge `antigravity/pocsag-db-verifier` first (if not already on `main`), then rebase/merge `antigravity/flex-app-layer`, and verify [TAB5_FLEX_HARDWARE_VERIFICATION.md](TAB5_FLEX_HARDWARE_VERIFICATION.md) before any production release.
