# Tab5 FLEX Hardware Bench Verification Procedure

**Target hardware:** M5Stack Tab5 (`ESP32-P4`, USB-CDC serial on `COM39` / JTAG on `COM17`)  
**RF source:** Adalm-Pluto SDR connected via coaxial cable + inline RF attenuation (`>= 30 dB` total attenuation)  
**Safety / Compliance:** **DO NOT transmit over the air.** Keep bias tee **OFF**. Use conducted cabled RF with fixed attenuation only.

---

## 1. Pre-Flight Checks (No Flashing Required Here)

1. Confirm Tab5 serial port (`COM39`) is present and responsive:
   - `RTL_POCSAG STATUS` returns firmware status JSON/line including `app_stats`.
   - `RTL_POCSAG_APPSTATS` returns application-layer counters (`total`, `text`, `encoded_text`, `opaque_a64`, `cand_a64`, `app_data`, `secure_vec`, `decrypt_cand`, `decrypt_app_valid`, `decrypt_auth`, `decrypt_fail`, `incomplete`, `frag_gap`, `dup_frags`, `bad_words`).
2. Confirm bias tee is disabled (`BIAS_TEE 0` or default off) and receiver is tuned to the cabled test frequency (e.g., `931.8625 MHz` or an unused ISM bench frequency inside the cabled loop).

## 2. Conducted Replay Verification Steps

1. **Unencrypted FLEX ALN (`ASCII-7`) + `0x30..0x6F` Armored Burst:**
   - Feed a cabled IQ replay of `flex-931862500-20261206-080147-189s.cu8` (or synthetic FLEX 3200/4 test frames) into the Tab5 via attenuated coax.
   - Verify `RTL_POCSAG_APPSTATS` increments `text` and `opaque_a64` matching the expected split without false `decrypt_*` or `ENCRYPTED` labels.
   - Verify `RTL_POCSAG_PAGE_FILTER <mode>` (`ALL`, `TEXT`, `OPAQUE`, `DEC`, `FAIL`) and `RTL_POCSAG_PAGE_SELECT <index>` update the Pages view and tune/highlight the matching channel frequency cleanly.
2. **Controlled Synthetic Key-Ring Decryption Check (Bench-Only Test Key):**
   - Load a synthetic bench-only key entry (e.g., `<capcode>,aes128,ecb,<test_key>,pkcs7`) into `KeyRing`.
   - Send a matching synthetic `armor64_0x30_lsb` test frame over the cabled link and verify UI badge shows `CAND DEC` (`decrypt_cand` incremented, `authenticated == false`), never `AUTH DEC`.
   - Send a corrupted final-block test frame and verify `DEC FAIL` (`decrypt_fail` incremented, `BAD_PAD`).
   - Clear bench test keys after verification.

## 3. Pass / Fail Criteria

- **PASS:** Serial CLI responses match `docs/API_SERIAL_CLI.md`, zero crashes/panics/watchdogs over the 189 s cabled replay, PSRAM scratch stays bounded (`512 B`), and `RTL_POCSAG_APPSTATS` counts match host `replay_flex_cu8` ratios with `0` false `AUTH DEC` labels.
- **FAIL:** Any WDT reset, missed sync on cabled signal above `-80 dBm`, silent plaintext truncation, or `AUTH DEC` badge on unauthenticated ECB/CBC traffic.

---

## 4. Executed Bench Verification Record (2026-12-06)

- **Firmware:** Commit `1be48d7f` (`apps/orcsdr-tab5/build-native-hosted3/orcsdr_tab5.bin`, `6,445,952` bytes) flashed to **`COM39`** via `idf.py -B build-native-hosted3 -p COM39 app-flash` (`COM17` left untouched).
- **RF Path:** Pluto SDR (`ip:fishball.local`, FISH Ball Rev.A v2.3, `600 kS/s` `chip_fir`, `LO = 914.900 MHz`, `+100 kHz` offset = `915.000 MHz` ISM) -> **30 dB physical inline pad** + `55.0 dB` Pluto TX attenuation (`~ -61.2 dBm` at RTL-SDR dongle, bias tee **OFF**, no antenna).
- **Decoded Cases on `COM39` (`RTL_POCSAG MESSAGES`):**
  - **Case A (`vtype=5` ALN plain text, capcode `710001`):** `3/3` hits, `corr=0 bad=0`, `text=ORC BENCH FLEX ALPHA OK` -> **PASS**
  - **Case B (`vtype=5` ALN 32B `0x30..0x6F` armor64, capcode `710002`):** `2/2` hits, `corr=0 bad=0`, `opaque_a64=2`, `dec_auth=0` -> **PASS**
  - **Case C (`vtype=6` Binary `B=8`, 12B, capcode `710003`):** `3/3` hits, `corr=0 bad=0`, `text=DEADBEEF0123456789ABCDEF` (zero nibble swap) -> **PASS**
  - **Case D (`vtype=6` Binary `B=4` odd-nibble, 84b exact word end with Rule 3 `0x000000` word, capcode `710004`):** `2/2` hits, `corr=0 bad=0`, `text=21436587A9CBED1F3254F`, `malformed=0` -> **PASS**
- **Serial Telemetry & Filter Parity:**
  - `RTL_POCSAG_APPSTATS`: `plain=3 cand_a64=0 opaque_a64=2 app_data=0 secure_vec=0 hex=5 malformed=0 pad_err=0 buf_ovf=0 frag_gaps=0 dup_frags=0 dec_cand=0 dec_app_ok=0 dec_auth=0 dec_fail=0`
  - `RTL_POCSAG_PAGE_FILTER` (`FLEX`, `OPAQ`, `ALL`) and `RTL_POCSAG_PAGE_SELECT 0` / `2` returned `_OK`.
- **Visual Verification:** Live 1280×720 PNG captures (`tab5_png_screenshot.py --port COM39`) confirmed `BINARY` cyan type chips (no `RAW WORDS`), `HEX / BINARY`, `FLEX BINARY / HEX / 12B (96b)`, and `OPAQUE A64` rendering cleanly on both LIVE and PAGES tabs.

---

## 5. Pending Hardware Acceptance (`chatgpt/flex-application-protocols`)

Not yet flashed or RF-tested on `COM39` (awaiting owner flashing/TX authorization):
- Flash `apps/orcsdr-tab5/build-native-hosted3/orcsdr_tab5.bin` (`0x62e640` bytes) to **`COM39`** (`COM17` untouched, bias tee OFF).
- Verify PAGES Inspector (`TEXT | HEX | BITS | HDR | APP`), profile switching (`SHIFT-JIS`, `UTF-16LE`, `BASE64`, `RST`), raw-payload preservation across decryption, `H=1`/`H=0` header/data pairing, and `RTL_POCSAG_PAGE_INSPECT` serial parity (full UTF-8 on serial; `U+XXXX` fallback on `DejaVu18` LCD).

