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
