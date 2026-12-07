# FLEX application protocols: evidence and implementation

Date: 2026-12-06. Branch: `chatgpt/flex-application-protocols`. Parent: `c57d0314950897b1830686ff18b00bf259b9470d`.

## Scope and evidence

This is a clean-room extension of the existing FLEX transport and application classifier. It does not replace the RF/DSP path, guess proprietary message protocols, or establish a cipher. No private pager message bodies, subscriber identifiers or keys are included. The held-out capture is processed for aggregate regression only; synthetic messages are used for the new binary features.

Primary reference: [Philips PCD5013 FLEX G1.9](https://dtsheet.com/doc/203350/philips-pcd5013h), section 8.7.8.4, tables 55–56, and sections 8.8.7–8.8.8. The [ARIB STD-43 overview](https://www.arib.or.jp/english/std_tr/telecommunications/desc/std-43.html) establishes the Japanese standard's scope; the full normative ARIB revision was not available for independent verification.

Existing local RSA evidence: `F:/AI/RSA-Sandbox/comparisons/2026-12-06_flex-pager-rawiq-decoder-landscape/manifest.json`, `2026-12-06_flex-reflex-decoder-landscape`, and the FLEX application notes under the capture research. This work reuses the pinned comparisons, not a new all-decoder RF benchmark.

| Implementation reference | Revision | Relevant behavior |
|---|---|---|
| [multimon-ng](https://github.com/EliasOenal/multimon-ng) | 10c0aeb68bc78a58b7019a45ab4e1bfee4fc9592 | demod_flex_next.c: binary word layout, status bit interpretation, separate transport from payload |
| [SDRangel](https://github.com/f4exb/sdrangel) | b95ea96fe64f481b31f6199218ee19d4f9cd8b25 | radiopagingdemodsink.cpp: binary interpretation and user-selectable character set, including Shift-JIS |
| [SDRTrunk](https://github.com/DSheirer/sdrtrunk) | cdeff95e9a0737e7868090be095b1133f66f4b9d | FlexMessageParser: vector separation |
| [gr-pager](https://github.com/bkerler/gr-pager) | 7df10f41709af2841058a7f42b3d641ee508d10e | flex_frame: framing, vector separation |
| [PDW](https://github.com/Discriminator/PDW) | 6e18d3c92933398bc602de7252b590efce3ae88f | Flex.cpp: FLEX/ReFLEX transport distinctions |

No decoder source imported. The GPL references are behavioral references only. The JIS mapping is generated using CPython's standard-library EUC-JP codec (PSF license), not copied implementation code; generator and table are versioned.

## Binary vector 6

Word positions below refer to BCH-corrected 21-bit words, numbered from bit zero. Missing header words use 0xFFFFFFFF, never a fabricated zero. Accessors require a presence check.

| Word | Bits | Field | Behavior |
|---|---|---|---|
| First | 0–11 | K | Received checksum; aggregate pass/fail/unchecked across accepted fragments |
| First | 12 | C | Continuation |
| First | 13–14 | F | Fragment sequence |
| First | 15–20 | N | Message number |
| Second | 0,1 | R,M | Retrieval, maildrop |
| Second | 2 | D | Display direction |
| Second | 3 | H | Header message flag |
| Second | 4–7 | B | Blocking; zero encodes 16 bits |
| Second | 8 | I / spare | Raw bit preserved, no payload deletion or encoding assumption |
| Second | 9–12 | s | Reserved bits preserved |
| Second | 13–20 | S | Whole-message signature, independently pass/fail/unchecked |

The older FLEX G1.9 datasheet describes bit 8 as spare; ARIB-derived source treats it as I. A transport integrity pass is not cryptographic authentication. Preserve exact payload bit count, including non-octet-aligned data. The first and most recently assembled raw headers and the second word are retained; this is not an unlimited fragment history. Bad K/S cannot enter the normal application-success path. AES candidate processing requires actual byte/block alignment.

Header/data association uses same transmitted address and N, complete independently validated messages, and an H=1 header followed by H=0/B=1 data. Both messages remain independent. A bounded 16-entry association pool, FIW-based expiry, reset invalidation and ambiguity rejection avoid speculative linking. The association token is decoder-local; a header token alone means candidate, not proof of a partner. Group-address pairing is deliberately excluded. FIW timing is conservative; prolonged loss over a complete cycle-number wrap cannot be distinguished by FIW alone.

The dashboard shows binary metadata and integrity on non-decrypted binary details. Authenticated serial `RTL_POCSAG MESSAGES` retains the existing message line and adds `RTL_POCSAG_FLEX_HEADER index=... first=... second=... last=... bits=... K=... S=... link=...` for binary headers. No new unauthenticated content route. Existing decrypted preview storage is unchanged.

## Application-layer profile matrix

| Format or protocol | Evidence | Implementation / decision |
|---|---|---|
| FLEX binary/alpha transport | Standard fields and prior replay | Existing classifier plus binary metadata and integrity |
| Custom 0x30–0x6F LSB-first armor | Prior aggregate cross-decoder evidence; 18 unique valid payloads | Existing strict unpacker; opaque application, not encryption claim |
| Standard Base64 | [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648), [IANA FLEXsuite](https://www.iana.org/assignments/media-types/application/vnd.motorola.flexsuite) | Explicit strict decoder; canonical padding, reject nonalphabet, bounded output |
| ASCII7, Latin-1, Windows-1252 | Standard character sets | Explicit UTF-8 conversion |
| UTF-16LE/BE and UCS-2LE/BE | [Unicode UTF FAQ](https://www.unicode.org/faq/utf_bom.html) | Explicit endian profiles; surrogate handling and bounds checks |
| JIS X 0201, JIS X 0208, Shift-JIS | Japanese FLEX research and standard mappings | Explicit profiles; reject unmapped characters, no CP932/vendor extensions |
| ReFLEX Pack7 | [IANA ReFLEX media type](https://www.iana.org/assignments/media-types/text/vnd.motorola.reflex) | Documented lead only; no verified matching envelope or negotiation |
| FLEXsuite DSI/ADSI/KMR | Proprietary specifications not available | Not implemented; no invented identifiers or key handling |
| FLEX-TD, InFLEXion, ReFLEX 25/50 | Related air interfaces, not evidence of same application payload | Out of scope for this transport extension |
| Compression, file transfer, custom telemetry, cipher | No verified application framing or test vectors | Unknown, no automatic decompression or cipher claim |

Explicit conversion APIs are `decode_text_profile()`, `unpack_base64_std()`, `apply_inspect_profile()`, and `format_lcd_utf8()`; caller supplies the selected profile and bounded non-overlapping output buffers (zero dynamic allocation). Output is length-delimited and input is unchanged. Original payloads (`raw_text` / `raw_text_length`) are preserved independently in PSRAM across decryption previews and user-selected profile switches, and are exposed in both the M5GFX PAGES Inspector (`TEXT | HEX | BITS | HDR | APP` + 14 decoding profiles + `RST`) and authenticated serial (`RTL_POCSAG_PAGE_VIEW`, `RTL_POCSAG_PAGE_PROFILE`, `RTL_POCSAG_PAGE_RESET`, `RTL_POCSAG_PAGE_INSPECT`). No automatic classifier change is made for these encodings.

### Independent audit fixes (over `b03c576a`)

- **G1.9 vs ARIB STD-43A bit 8/12 transparency (`flex_decoder_core.hpp`):** retained `status_bit()` (bit 8) and `reserved()` (bits 9..12) alongside explicit `arib_status_bit()` (bit 12) and `arib_reserved()` (bits 8..11); zero payload bits stripped on either bit.
- **Stale `FragSlot` eviction (`flex_decoder_core.cpp`):** complete `frag=3, cont=0` arrivals for `(capcode, msg_n)` evict any stale open `FragSlot` (`vtype=5` and `vtype=6`).
- **Per-fragment & OOO checksum isolation (`flex_decoder_core.hpp/.cpp`):** tracked `first_frag_checksum` and `ooo_checksum` separately on `FragSlot` so buffered OOO fragments do not prematurely poison `fragment_checksum`, and clean OOO retransmissions recover cleanly.
- **Empty (`0`-data-word) binary payloads (`flex_decoder_core.cpp`):** `frag=3, cont=0` binary messages with `hdr1 + hdr2` and 0 data words are verified (`K`, `S=0xFF`) and emitted instead of silently dropped.
- **FIW cycle-bounds & `FragSlot` aging (`flex_decoder_core.cpp`):** guarded `cycle_ >= 15u` and aged `frag_slots_` by FIW `elapsed` frame delta so missed frames expire stale fragments consistently.

## Verification

Run the regression scripts in the repository root: `tools/test-flex-core.sh`, `tools/test-pager-app-layer.sh`, `tools/test-pocsag-crypto.sh`, `tools/test-pocsag-core.sh`, `tools/test-pocsag-dashboard-render.sh`, `tools/test-pocsag-verifier.sh`, `tools/test-pocsag-scan-list.sh`, `tools/test-pocsag-store.sh`, plus `tests/serial_pocsag_tests.cpp`, `tests/serial_command_routes_test.py`, and `tools/check_documentation_truth.py`. FLEX, application, and render suites include ASan/UBSan.

New synthetic tests cover G1.9/ARIB bit 8 & 12 flags, 0-bit binary messages, stale slot eviction, OOO corruption recovery, `H=1`/`H=0` non-pairing (`B != 1`) and group exclusion, `apply_inspect_profile` across all 14 profiles, `format_lcd_utf8` with embedded NUL and `U+XXXX` non-LCD glyphs, zero-flicker PAGES Inspector & popup controls, raw-payload preservation across decryption, and authenticated `RTL_POCSAG_PAGE_*` serial parity.

Aggregate held-out capture regressions (host `process_cu8` with 250 kS/s -> 960 kS/s linear resample):
- `flex-931862500-20261206-080147-189s.cu8` (189.268 s): 25 batches, 4,400 codewords, 17 uncorrectable codewords, 83 messages (56 plain, 22 opaque armored / 17 unique valid, 5 incomplete, 0 bad-word, 0 binary), host `decode_ms = 2600.342 ms`.
- `flex-931862500-20261206-102553-87s.cu8` (87.032 s): 12 batches, 2,112 codewords, 84 uncorrectable codewords, 21 clean messages (8 plain, 13 opaque armored / 8 unique valid, 0 bad-word, 0 incomplete, 0 binary), host `decode_ms = 1144.110 ms`.

Host structure sizes:
- Parent `c57d0314`: `sizeof(FlexDecoder) = 22,168` B, `sizeof(Message) = 728` B, `sizeof(AppResult) = 14` B.
- ChatGPT `b03c576a`: `sizeof(FlexDecoder) = 22,752` B, `sizeof(Message) = 752` B, `sizeof(AppResult) = 14` B.
- Hardened HEAD: `sizeof(FlexDecoder) = 22,816` B, `sizeof(Message) = 752` B, `sizeof(AppResult) = 14` B.

ESP-IDF 5.5.4 Tab5 firmware build (`apps/orcsdr-tab5/tools/build-tab5-idf.ps1`):
- `orcsdr_tab5.bin`: `0x62e840` bytes (`6,481,984` B) in `0x640000` (`6,553,600` B) partition, `0x117c0` bytes (`71,616` B, 1%) free (with in-place placement-new eliminating stack `Snapshot{}`/`FragSlot{}` temporaries; `publish_pocsag_snapshot` stack frame `112` B).
- `idf_size.py`: `DIRAM` `375,354` / `445,392` B (`84.27%`, `70,038` B free); `External RAM` `7,287,404` / `134,217,696` B (`5.43%`).
- Linker map (`orcsdr_tab5.map`): `kJis0208` confirmed in flash `.rodata` (`pager_app_layer.cpp.obj`: `rodata=19,007 B`, `.data=0 B`, `.bss=0 B`, `text=8,076 B`); `pocsag_dashboard.cpp.obj` `bss=252 B, sbss=125 B, sdata=4 B` (inspector & message buffers in PSRAM).
- `check_tab5_ft8_scratch.py` PASS (`0x486664d8`, 8192 B PSRAM); `check_miniz_symbols.py` PASS.

Physical Tab5 hardware acceptance (`COM39`) and conducted PlutoSDR synthetic RF verification (`ip:fishball.local`, 30 dB pad, `915.000 MHz`, bias tee OFF) passed for plain ALN, Base64 ALN, Shift-JIS binary (`B=8`), odd-nibble binary (`B=4`), and `H=1`/`H=0` paired binary (`B=1`), with live 1280×720 PNG screenshots and `RTL_POCSAG_PAGE_INSPECT` serial parity recorded in [TAB5_FLEX_HARDWARE_VERIFICATION.md](TAB5_FLEX_HARDWARE_VERIFICATION.md). Full normative ARIB STD-43 text cross-check remains open.
