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
- `sizeof(FlexDecoder) = 22,168` bytes, `sizeof(pocsag::Message) = 728` bytes, `sizeof(pager_app::AppResult) = 14` bytes, `sizeof(pocsag_keys::KeyRing) = 1,928` bytes.
- Host replay timing over `189.268 s` (`7,267,890` samples @ `38.4 kHz`): `decode_total_ms = 208.553 ms` (`28.7 ns/sample`).

### Stacked-Branch Integration Plan
- Base branch: `origin/antigravity/pocsag-db-verifier` (`7cfd58ea`).
- Feature branch: `antigravity/flex-app-layer`.
- Merge order: merge `antigravity/pocsag-db-verifier` first (if not already on `main`), then rebase/merge `antigravity/flex-app-layer`, and verify [TAB5_FLEX_HARDWARE_VERIFICATION.md](TAB5_FLEX_HARDWARE_VERIFICATION.md) before any production release.

---

## 5. FLEX `vtype=6` (HEX / Binary) Payload Integrity Fixes

Independent audit against **ARIB STD-43A Section 3.10.1.2**, **SDRangel `modemradiopaging`** (`radiopagingflex.cpp`, `radiopagingflexdecodermsg.cpp`), and **`multimon-ng FLEX_NEXT`** (`demod_flex_next.c`) resolved 6 defects in `0d4324ce`:

| Defect Area | Before (`0d4324ce`) | After (Hardened) |
|---|---|---|
| **Hex nibble order** | `flex_decoder_core.cpp` emitted nibble-LSB-first hex (`"BA"` for `0xAB`), while `unpack_hex()` parsed MSB-nibble-first (`0xBA`), reversing nibbles on every byte | `serialize_canonical_hex()` emits canonical MSB-nibble-first hex from LSB-first bytes (`"AB"` -> `unpack_hex_bits()` -> `0xAB`) |
| **Termination fill removal** | Ignored `hdr2.B` (`bits 4..7`); unconditionally stripped trailing `0x000000`/`0x1FFFFF` words and trailing bit runs, corrupting valid bytes ending in `0x00`/`0xFF`/`0x0F`/`0xF0`/`0x01`/`0xFE` | Parses `hdr2.B` (`0 -> 16`, `1..15 -> 1..15`), implements exact ARIB STD-43A Section 3.10.1.2 Rule (2) & Rule (3), and strips `n % B` unused bits on non-final fragments |
| **Multi-fragment reassembly** | Concatenated hex strings per fragment, dropping `bit_count % 4` bits and injecting `0` nibbles on non-byte-aligned fragments; no `vtype=6` OOO or whole-message `S` check | Bit-level `FragSlot` union (`kMaxBinBits = 2040`, zero extra buffer RAM) stitches fragments bit-for-bit across word/nibble/byte boundaries with `3->1->0` OOO support and whole-message `S` verification |
| **Odd-nibble & exact bit length** | `decode_flex_binary()` rejected odd-nibble payloads; `Message` and `AppResult` lacked bit length | `pocsag::Message::payload_bit_len`, `AppResult::payload_bits`, and `unpack_hex_bits()` preserve exact bit length and decode odd-nibble `B=4` payloads cleanly |
| **UI type label** | `pocsag_dashboard.cpp` displayed `"RAW WORDS"` (yellow) for reconstructed FLEX `vtype=6` payloads | Displays `"BINARY"` (`kCyan`) for FLEX `vtype=6` (`HEX <N>B (<M>b)` detail), reserving `"RAW WORDS"` (`kYellow`) for undecoded POCSAG codewords |

Verified in `tests/flex_decoder_tests.cpp` (Test 9a–9e) and `tests/pager_app_layer_tests.cpp`:
- Byte-for-byte equality across all `256` byte values (`0x00..0xFF`).
- Exact recovery across `1..32` byte lengths and `21`-byte word-boundary tails (`0x00`, `0xFF`, `0x0F`, `0xF0`, `0x01`, `0xFE`).
- Odd-nibble `B=4` (`84` bits), `B=1` (`17` bits), `B=7` (`28` bits), multi-fragment `B=8` / `B=1` / OOO (`3->1->0`), corrupted `K` and `S` detection, and end-to-end `vtype=6` -> `KeyRing::decrypt_transport(TransportEncoding::hex)`.

---

## 6. Integrated Inspector, Raw Preservation & Explicit Profiles (`chatgpt/flex-application-protocols`)

- **Raw payload preservation:** `PocsagStoredMessage` and `DisplayMessage` retain `raw_text` / `raw_text_length` in PSRAM independently of decrypted previews or active decoding profiles.
- **M5GFX Message Inspector:** integrated `TEXT | HEX | BITS | HDR | APP` views and 14 user-selectable decoding profiles (`AUTO`, `RAW`, `ASCII-7`, `LATIN-1`, `WIN-1252`, `UTF-16LE`, `UTF-16BE`, `UCS-2LE`, `UCS-2BE`, `JIS0201`, `JIS0208`, `SHIFT-JIS`, `BASE64`, `ARMOR64`) plus `RST` inside the PAGES detail pane and expanded popup, with honest `U+XXXX` fallback for non-`DejaVu18` glyphs.
- **Authenticated serial parity:** `RTL_POCSAG_PAGE_VIEW`, `RTL_POCSAG_PAGE_PROFILE`, `RTL_POCSAG_PAGE_RESET`, and `RTL_POCSAG_PAGE_INSPECT` (with full UTF-8 serial output). See [FLEX_APPLICATION_PROTOCOLS.md](FLEX_APPLICATION_PROTOCOLS.md) for audit fixes, dual-capture aggregate regressions, and ESP-IDF 5.5.4 build measurements.

### Dual-Capture 7-Test Structural Forensics & Published Vector Verification
- **Dual-capture aggregate forensics (`189s` + `87s` = `276s`, `104` FLEX messages, `40` `0x30..0x6F` armored, `35` clean, `25` unique clean payloads, `3,184` unpacked bytes, `199` 16-byte blocks, `159` distinct):**
  1. `40/40` standard `vtype=5` (`ALN`), `0` maildrop/retrieval flags, `0` non-armor messages with `>= 40`-char `0x30..0x6F` runs.
  2. `64/64` exact symbols `0x30..0x6F`, `35/35` exact 16-byte multiples (`64..224 B`), `18/18` zero trailing pad bits under LSB-first vs `4/18` MSB-first.
  3. 32 alternative bit-pack variants (`MSB/LSB x rev6 x shift 0..7`) max printable ASCII `0.3963`, 256-key single-byte XOR max `0.404` (random expectation `0.3789`), `0` compression magics.
  4. Distinct Block 0 byte diversity `12.81/13` per offset `0..15` (random `12.70/13`); distinct last-block diversity `24.31/25` (random `23.87/25`) — zero unencrypted header or trailer bytes.
  5. Equal runs `>= 4` bytes: `37` strictly 16-byte-aligned (`start % 16 == 0 && len % 16 == 0`), `0` non-16-byte-aligned.
  6. `0` independent 8-byte and `0` independent 4-byte sub-block matches across `159` distinct blocks.
  7. 128-bit Hamming distance `63.99 +- 5.71` bits (random `64.00 +- 5.66`), entropy `7.9242 bits/byte`, `4` message pairs resyncing at Block 3 after differing Blocks `0..2`.
- **Published standard vector verification (`tests/pocsag_crypto_tests.cpp`):** verified `KeyRing::decrypt_transport()` against German Federal **TR-BOS Anhang E (Januar 2026, pp. 50–51)** AES-256 keystream/counter blocks and **NIST SP 800-38A (2001)** F.1.1 / F.1.5 / F.2.1 vectors.
- **RFC 4648 Base64 auto-classification (`OPAQUE B64`):** `pager_app_layer.cpp` also registers `base64_std` after `armor64_0x30_lsb` so unspaced, mixed-case+digit RFC 4648 Base64 payloads decoding to non-printable binary (observed on `929.6125 MHz`) classify as `OPAQUE B64` (`SecurityClass::opaque_app_data`) rather than `TEXT` / `CLEAN DECODE`.
