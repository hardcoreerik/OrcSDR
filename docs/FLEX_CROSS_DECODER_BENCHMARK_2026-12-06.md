# FLEX Cross-Decoder Verification & Benchmark Report (2026-12-06)

**Branch:** `antigravity/pocsag-db-verifier` (Draft PR #283)  
**Evaluated commits:** `137dc710` (baseline) and `59b0e6e7` (current DSP + LSB-first `pocsag_keys.hpp`)  
**Privacy policy:** All third-party pager capcodes and message text are omitted; only aggregate frame, codeword, format, and statistical metrics are reported.

---

## 1. Capture Provenance

1. **Primary live RF recording (held-out benchmark):**
   - File (outside git): `flex-931862500-20261206-080147-189s.cu8`
   - Receiver: RTL-SDR Blog V4, `bias_tee = false`
   - Center frequency / rate: `931,862,500 Hz`, `250,000 S/s` CU8 (`94,633,984` bytes, `189.268 s`)
   - SHA-256: `ecf96fe96120be7ed578ba8754c8411416c4ac94c929b534371a4162a6764f4a`
   - Exported PCM WAVs (outside git):
     - `flex-931862500-20261206-080147-189s-22050hz.wav` (`8,346,764` B)
     - `flex-931862500-20261206-080147-189s-44100hz.wav` (`16,693,484` B)
2. **Negative capture result (weak-antenna PlutoSDR):**
   - File (outside git): `flex-931862500-20261206-012358-300s.s16le`
   - Receiver: PlutoSDR Rev.A (`ip:192.168.1.228`), `2,400,000 S/s` s16le (`2,880,000,000` bytes, `300.000 s`)
   - SHA-256: `247b5bbb6dfc382df96e3e045894f1269d6b3b8f69f29f37ad41e49fb2244734`
   - Result: `iq_rms = 6.85` across `2.4 MHz` with LO/DC leakage; `0` FLEX batches decoded by both OrcSDR and `multimon-ng`.

---

## 2. Tab5 On-Device 960 kSPS Front-End DSP Improvement (`137dc710` vs `59b0e6e7`)

On the `189.3 s` `931.8625 MHz` capture resampled to Tab5's native `960,000 S/s` CU8 input and fed through `orcsdr::pocsag::Decoder::process_cu8()`:

| Revision | Batches | Valid CW | Corrected CW | Bad CW (`%`) | Total Pages | Clean Pages | Encrypted (`'0'..'o'`) |
|---|---:|---:|---:|---:|---:|---:|---:|
| `137dc710` (14.1 kHz LPF + coupled `narrow_center_`) | 25 | 4,135 | 197 | 68 (`1.55%`) | 80 | 72 / 80 | 20 |
| `59b0e6e7` (10.5 kHz Kaiser $\beta=6.5$ + decoupled `dc_center_` + DD tracking) | **25** | **4,337** | **45** | **18 (`0.41%`)** | **80** | **80 / 80** | **24** |

---

## 3. Five-Engine Independent Cross-Decoder Comparison (`189.3 s` Live Capture)

All five independent engines were evaluated on the exact same `189.3 s` `931.8625 MHz` recording (`seed=2026` for CFO / wideband AWGN stress tests):

### 3.1 Clean & Channel-Impairment Matrix

| Scenario | OrcSDR Tab5 (`process_cu8` @ 960k) | OrcSDR PC (`FlexDecoder` @ 38.4k) | `multimon-ng 1.3.0 FLEX_NEXT` | `multimon-ng 1.3.0 FLEX` |
|---|---|---|---|---|
| **Clean IQ** | **80/80 clean** (`0.41%` bad CW, `25` batches) | **80/80 clean** (`0.30%` bad CW, `25` batches) | `71/80` prefix (`57` full, `102` lines) | `71/80` prefix (`57` full, `102` lines) |
| **`+4 kHz` CFO** | **80/80 clean** (`0.23%` bad CW, `26` batches) | `66/79` clean (`0.68%` bad CW) | `73/80` prefix (`61` full, `113` lines) | `73/80` prefix (`61` full, `113` lines) |
| **`0 dB` WB AWGN** | **78/81 clean** (`0.52%` bad CW) | **80/80 clean** (`0.48%` bad CW) | `69/80` prefix (`45` full, `112` lines) | `69/80` prefix (`45` full, `111` lines) |
| **`-3 dB` WB AWGN** | **80/80 clean** (`0.52%` bad CW) | **80/80 clean** (`0.30%` bad CW) | `44/80` prefix (`13` full, `122` lines) | `44/80` prefix (`13` full, `143` lines) |
| **`-6 dB` WB AWGN** | **40/78 clean** (`2.59%` bad CW) | **64/78 clean** (`0.66%` bad CW) | `5/80` prefix (`0` full, `120` lines) | `5/80` prefix (`0` full, `181` lines) |

### 3.2 Clean IQ Cross-Check Against `SDRangel 2026` & Upstream `multimon-ng 1.6.2`

| Decoder | Frames | Total / Clean Pages | Plaintext | `'0'..'o'` Payloads | Vector / Format Classification | Match vs OrcSDR `'0'..'o'` |
|---|---:|---:|---:|---:|---|---:|
| **OrcSDR (`59b0e6e7`)** | **25** | **80 / 80** | **56** | **24** (`18` unique) | FLEX `vtype=5` alphanumeric | baseline (`18/18`) |
| **SDRangel 2026** (`RadioPagingFlexReceiver`) | **25** | **80 / 80** | **56** | **24** (`18` unique) | `alphanumeric` (`80/80`), `ers=0`, `payloadUnknown=0`, `hexNibbleBits=0` | **`18/18` byte-for-byte exact** |
| **multimon-ng 1.6.2 (`FLEX_NEXT`)** | 25 | `112` lines | — | all `18` unique | `ALN` (`vtype=5`) | **`18/18` exact prefix** |
| **multimon-ng 1.6.2 (`FLEX` legacy)** | 24 | `114` lines | — | `17` unique | `ALN` (`vtype=5`) | `17/18` exact prefix |
| **multimon-ng 1.6.2 (`POCSAG512/1200/2400/GSC`)** | 0 | `0` lines | 0 | 0 | — | `0/18` |

*Notes on other decoders inspected in source:*
- **SDRTrunk (`DecoderType.java`):** Supports `AM`, `DMR`, `LTR`, `LTR-Net`, `MPT1327`, `NBFM`, `NXDN`, `Passport`, `P25_PHASE1/2`, `DCS`, `CTCSS`, `FLEETSYNC2`, `LJ_1200`, `MDC1200`, and `TAIT_1200`; it has no FLEX or POCSAG decoder.
- **PDW (`Flex.cpp`):** Interactive Windows GUI app (not yet run interactively on the exported WAVs). Source inspection confirms `vtype=5` maps to `MODE_ALPHA` and `vtype=0` to `MODE_SECURE`, while ReFLEX uses separate sync codes (`bReflex`).

---

## 4. Synthetic Multi-Mode Alpha + Numeric Matrix (`seed=2027`)

| Mode (Expected Pages) | Noise | OrcSDR (`59b0e6e7`) | `multimon-ng 1.3.0 FLEX_NEXT` | `multimon-ng 1.3.0 FLEX` |
|---|---|---:|---:|---:|
| **`1600/2-FSK` (20)** | clean / `+12` / `+8` / `+5 dB` | **20 / 20 / 20 / 20** | 20 / 20 / 20 / 20 | 20 / 20 / 20 / 20 |
| **`3200/2-FSK` (40)** | clean / `+12` / `+8` / `+5 dB` | **40 / 40 / 40 / 40** | 40 / 40 / 40 / 40 | 40 / 40 / 40 / 40 |
| **`6400/4-FSK` (80)** | clean | **80 / 80** | 80 / 80 | 80 / 80 |
| **`6400/4-FSK` (80)** | `+12` / `+8` / `+5 dB` | **80 / 80 / 80** | 44 / 44 / 44 | 44 / 44 / 44 |

---

## 5. Verification of the `18` Unique `'0'..'o'` Payloads

To verify that the `24` (`18` unique) `'0'..'o'` payloads are genuine sender-encrypted ciphertexts rather than misdecoded FLEX frames or alternative character sets:

1. **Five-engine agreement:** `OrcSDR`, `SDRangel 2026`, and `multimon-ng 1.6.2 FLEX_NEXT` decode all `18/18` unique payloads identically as standard FLEX `vtype=5` alphanumeric messages (`0` uncorrectable words, `K` and `S` checksums valid).
2. **Exact 6-bit armor alphabet:** All `2,845 / 2,845` characters lie in `0x30..0x6F` (`'0'..'o'`), spanning `64 / 64` codepoints.
3. **LSB-first bit order:** Unpacking 6-bit symbols **LSB-first** leaves `0 / 18` non-zero trailing pad bits (versus `11 / 18` non-zero trailing bits under MSB-first). This directly caught and fixed the bit-order assumption in `apps/orcsdr-tab5/ui/pocsag_keys.hpp`.
4. **Exact 16-byte block alignment:** `18 / 18` payloads unpack to exact multiples of 16 bytes (`64, 96, 112, 128, 144, 160, 176, 192` bytes; chance probability $16^{-18} \approx 2 \times 10^{-22}$).
5. **16-byte block-boundary prefix divergence:** Several payloads share identical prefixes of `21, 42, 128, 170, 192` characters (`1, 2, 6, 8, 9` AES blocks) and diverge at the very next 16-byte boundary.
6. **Uniform cryptographic entropy across deduplicated blocks:** Across the `95` unique 16-byte blocks (`1,520` bytes):
   - Shannon entropy: `7.8572 / 8.0000` bits/byte
   - Chi-square uniformity ($\text{df}=255$): `277.7` (ideal random `255 ± 23`)
   - Bit balance (`1`-bits): `50.56%`
   - Printable ASCII fraction: `35.62%` (ideal uniform random `37.11%`)
   - `zlib -9` compressed ratio: `97.6%` (`1,483 / 1,520` bytes)

---

## 6. Host Test Verification (`59b0e6e7`)

All four host suites pass under both `-O2` and `-g -fsanitize=address,undefined`:

- `bash tools/test-flex-core.sh` (includes NIST FIPS-197 AES-128/256 KATs and LSB/MSB 6-bit armored FLEX frame round-trips)
- `bash tools/test-pocsag-core.sh`
- `bash tools/test-pocsag-dashboard-render.sh`
- `bash tools/test-pocsag-verifier.sh`

## 7. Honest Caveats

- Live over-the-air testing covers one transmitter (`931.8625 MHz`, `3200/4-FSK`). Live `1600/2-FSK`, `6400/4-FSK`, heavy live numeric streams, and interactive `PDW` GUI playback on the exported WAVs remain untested on air.
