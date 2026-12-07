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

## 5. Executed Hardware & Conducted RF Acceptance (`chatgpt/flex-application-protocols`, 2026-12-06)

- **Stack-Overflow Fix Verified:** Initial `COM39` boot hit `Stack protection fault` in `publish_pocsag_snapshot()` (`main.cpp`) because adding `raw_text[512]` grew `orcsdr::pocsag::Snapshot` to ~16 KB and `*pocsag_snapshot_scratch = Snapshot{}` constructed a temporary on `main`'s 16.8 KB stack. Replaced with in-place placement-new (`new (pocsag_snapshot_scratch) Snapshot()`, and similarly in `load_demo_snapshot()` and `FragSlot`); verified `publish_pocsag_snapshot` stack frame reduced to `112` bytes in `orcsdr_tab5.elf`.
- **Firmware:** `apps/orcsdr-tab5/build-native-hosted3/orcsdr_tab5.bin` (`0x62e840` / `6,481,984` bytes, `0x117c0` / `71,616` bytes free in `0x640000`) flashed to **`COM39`** (`COM17` untouched).
- **RF Path:** Pluto SDR (`ip:fishball.local`, FISH Ball Rev.A, `LO = 914.900 MHz`, `+100 kHz` offset = `915.000 MHz` ISM, `55.0 dB` Pluto TX atten + `30 dB` physical inline pad, bias tee **OFF**, no antenna).
- **Executed Synthetic Cases on `COM39` (`RTL_POCSAG MESSAGES`, `RTL_POCSAG_PAGE_INSPECT`, `bad_words=0`):**
  - **Case 1 (`720001`, `vtype=5` ALN plain):** `text=ORC FLEX PROTO OK` -> **PASS**
  - **Case 2 (`720002`, `vtype=5` ALN Base64):** `text=Zm9vYmFy`; `RTL_POCSAG_PAGE_INSPECT <idx> BASE64` -> `err=OK bytes=6 binary=1 text="66 6F 6F 62 61 72"` -> **PASS**
  - **Case 3 (`720003`, `vtype=6` BIN `B=8` Shift-JIS, 56b):** `raw="82A093FA967B5C"`, `K=pass S_chk=pass`; `RTL_POCSAG_PAGE_INSPECT <idx> SHIFT-JIS` -> `err=OK bytes=7 text="あ日本<5c>"` (UTF-8 on serial, `U+3042U+65E5U+672C\` on `DejaVu18` LCD) -> **PASS**
  - **Case 4 (`720004`, `vtype=6` BIN `B=4` odd-nibble, 84b):** `raw="21436587A9CBED1F3254F"`, `K=pass S_chk=pass`; `RTL_POCSAG_PAGE_INSPECT <idx> LATIN-1` -> `err=BAD_PAD` -> **PASS**
  - **Case 5a/5b (`720005`, `vtype=6` `H=1` + `H=0 B=1` `N=12`):** `RTL_POCSAG_FLEX_HEADER` `link=1` on both frames; `RTL_POCSAG_PAGE_INSPECT <idx>` -> `paired=1 K=pass S_chk=pass raw="5041495245445F44415441"` -> **PASS**
- **Serial & Visual Verification:** `RTL_POCSAG_APPSTATS` (`plain=3 hex=4 malformed=0 dec_auth=0`), zero crashes/reboots across `RTL_UI OPEN POCSAG` and view/profile switches, and live 1280×720 PNGs (`tab5_png_screenshot.py` / `snap_png` on `COM39`) confirmed `flex_inspector_sjis.png`, `flex_inspector_popup.png`, and `flex_inspector_hdr.png`.

