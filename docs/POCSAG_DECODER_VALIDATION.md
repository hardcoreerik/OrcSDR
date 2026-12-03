# POCSAG decoder validation — 2026-09-07

Validated on Tab5 COM17 with OrcPager CC1101 at 433.920 MHz, 1200 baud,
capcode 1234560, text TEST, configured power -30 dBm and three repeats per test.
The user confirmed the same transmissions decoded on Flipper Zero POCSAG_Pager.

## Findings and changes

- The original full-rate double-precision CIC arithmetic could not keep up:
  live telemetry reported 66,145 application IQ drops (USB drops/overruns zero).
  Replace unbounded integrator differences with bounded single-precision sums.
- Captured tones were approximately -9 and -18 kHz relative to the receiver LO.
  Discriminate at 192 kS/s before averaging to 38.4 kS/s, avoiding phase wrapping
  near the old discriminator limit. Track discriminator DC to center the slicer.
- Align integrate-and-dump symbol boundaries toward transitions with bounded
  one-sample adjustments.
- Extend the existing three-second IQ recorder to POCSAG for diagnosis, using
  the existing checksum-verified download path. Capture via RTL_IQ_START in
  POCSAG mode; retrieve using RTL_IQ_RETRIEVE_BEGIN / RTL_IQ_GET_BEGIN / chunks.

## Evidence

`./tools/test-pocsag-core.ps1` passed optimized and ASan/LSan/UBSan builds.
Synthetic CU8 tests decode TEST/1234560 with both polarities, arbitrary initial
phase, +/-6 kHz and +/-13.5 kHz offsets, and +/-1% symbol-clock differences.
Existing discriminator self-checks and silence checks also passed.

`./apps/orcsdr-tab5/tools/build-tab5-idf.ps1` passed. App-only flash to 0x10000
on COM17 reported `Hash of data verified`. Bootloader, partitions and NVS were
not flashed. Tested application SHA-256:

`5f901031b49186b217d5d4dde746c279a6d03e117c72d2e0f4adbf7532d2ce59`

After user transmissions, live status showed:

```text
baud=1200 inverted=1 batches=14 codewords=224 valid=224 corrected=0
uncorrectable=0 parity_failures=0 messages=14 truncated=0
usb_overruns=0 usb_drops=0 iq_drops=0
```

The user confirmed capcode 1234560 and TEST in the Tab5 message list.
Multiple tests were sent; this is not a controlled three-of-three delivery-rate
measurement. No live 512/2400-baud or weak-signal acceptance claim is made.

## Dashboard integration after the verified decode

The POCSAG dashboard was then checked as a complete receiver surface. The live
view exposes the newest page, a bounded recent-message inbox, lock state, and
decode counters. Signal view exposes soft decisions and FEC history, with
touch controls for the existing baud and polarity settings plus scan stop.
The CAPCODE directory and Session views are selectable detail views built from
the bounded in-memory identity/message tables; Session is explicitly labelled
as RAM-only and clears on restart.

The boot self-check no longer enters or draws POCSAG before the splash. Home
navigation deactivates the pager dashboard, Settings restores it correctly,
and the UI regression workflow recognizes POCSAG. An authenticated-host toast
is suppressed while a radio dashboard owns the display so it cannot obscure a
received message.

Local evidence is preserved under `artifacts/pocsag-validation/`, including
build/flash logs and the original 5,760,036-byte ORCIQ recording
`pager-20260907-183241.orciq` (SHA-256
`1b292d3bdeb46cb933ac91d833108e9f82665b3f27b29c8128846fd1df9dd796`).
That recording was made before the throughput fix and does not decode reliably;
it must not be represented as a clean regression fixture.

## Reference

Reviewed the user-provided [Flipper POCSAG_Pager implementation](https://github.com/xMasterX/all-the-plugins/tree/dev/base_pack/pocsag_pager)
and the local OrcPager RadioLib transmitter to compare polarity, symbol timing,
and framing. These changes independently implement the receiver DSP; no code
from that Flipper implementation was copied or redistributed.

## Independent review and golden vectors (2026-12-01)

An independent review against ITU-R M.584-2 Annex 1 found that the original round-trip tests shared their numeric table and bit helpers with the decoder, so a wrong table passed. `tools/pocsag_golden_vectors.py` is now a separate encoder written only from the recommendation (codeword layout, BCH(31,21) plus parity, Table 3, section 2.2). It writes `tests/pocsag_golden_vectors.inc`, which `tests/pocsag_core_tests.cpp` replays at 512, 1200 and 2400 bit/s in both polarities for the numeric cases and at 1200 bit/s for the rest.

Covered by those vectors: every numeric symbol, space-filled numeric pages, function 0/1/2/3 payload reading (including a network profile that puts text on function 0), a message crossing batches, one damaged sync word, two in a row, a lost address with and without an idle word before it, a correctable address, and a lost alpha or numeric message word.

Still not covered: live 512 and 2400 bit/s reception, a recording from an independent transmitter, a neighbouring channel at 12.5 kHz, national character sets, and text longer than 95 characters (flagged TRUNCATED, not stored).

Neighbouring channels: the host suite decodes the wanted page through `process_cu8` beside a stronger random-FSK neighbour at +25 and -25 kHz (12 dB above the page) and at +50 kHz (about 16 dB above). An earlier lab simulation, before the channel filter, lost decode with a neighbour 12.5-50 kHz away.


## Known limits of the codeword rules

- A codeword of all zeros or all ones is treated as unreadable, because a dead carrier or silence slices to a constant stream. This also rejects the two real words with those bits: a function 0 address of capcode 0, and a numeric message word of five identical symbols whose bits are all ones.
- When a codeword inside a message cannot be read, its flag bit decides whether it was a message word (the page continues with a visible gap) or an address word (the page ends). That bit can itself be wrong. If a lost address reads as a message word, the text that follows is shown on the previous page, which is marked UNCORRECTABLE because of the gap. ITU-R M.584-2 section 2.5.1 ends a message at two successive indecipherable words, which this decoder follows.
