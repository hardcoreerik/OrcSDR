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

Explicit conversion APIs are `decode_text_profile()` and `unpack_base64_std()`; caller supplies the selected profile and bounded non-overlapping output buffer. Output is length-delimited and input is unchanged. These are host-tested core facilities, not yet end-user selectable firmware features. No automatic classifier change is made for these encodings.

## Verification

Run the regression scripts in the repository root: `tools/test-flex-core.sh`, `tools/test-pager-app-layer.sh`, `tools/test-pocsag-crypto.sh`, `tools/test-pocsag-core.sh`, `tools/test-pocsag-dashboard-render.sh`, `tools/test-pocsag-verifier.sh`, `tools/test-pocsag-scan-list.sh`, `tools/test-pocsag-store.sh`. FLEX and application suites include ASan/UBSan. New CI triggers and reproducible JIS generation check cover the extension.

New binary synthetic tests cover flags, raw corrected header words, exact payload, separate K/S outcomes, valid pairing, address and number interleaving, duplicate ambiguity, bad partner and FIW expiry. Profile tests cover exact known UTF-8, JIS, malformed sequences, Base64 RFC vectors, invalid padding, output capacity and input preservation.

Aggregate held-out capture replay on this branch: 189.268 s at 250 kS/s; 25 batches, 4,400 codewords, 14 uncorrectable codewords, 80 complete messages, zero bad-word/incomplete messages; 56 plain and 24 opaque armored messages, 18 unique valid armored messages. No binary vector in that capture: this is a legacy reception regression, not live binary verification. Host sizeof(FlexDecoder) 22,752 bytes, sizeof(Message) 752 bytes; sizeof(AppResult) 14 bytes. Prior historical benchmark was 22,168/728 bytes respectively; exact same-parent size comparison requires measurement. Replay decoder time 203.917 ms on this host, not a Tab5 CPU benchmark.

No hardware test or firmware flash performed. Full normative ARIB cross-check, additional capture/mode evaluation, end-user profile selection and device runtime memory/CPU measurements remain open. PowerShell firmware script was blocked by execution policy; do not claim a new firmware artifact. Secret scanner was not found on PATH; do not push without the required scan.
