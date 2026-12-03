# POCSAG: testing against signals we did not generate

Status 2026-12-01. Nothing here is a claim about on-air reception: it records what exists, what was run, and the procedure for the Pluto bench. Rule from the Pluto workspace: do not call a result "validated" unless it was scored against ground truth from an independent source.

## What exists and was used

| Source | What it is | Independent ground truth | Use |
|---|---|---|---|
| multimon-ng `test/samples/POCSAG_sample_-_{512,1200,2400}_bps.flac` (clone at `F:\Ai\OrcSDR-data\cw-tools\multimon-ng`, GPL-2.0; sample provenance not stated) | Third-party demodulated audio, 22.05 kHz | multimon-ng decodes: 512 capcode 273040 fn 3 `512 B SIDE ZZZZZZ`; 1200 capcode 273040 fn 3 `+++TIME=0008300324+++TIME=0008300324` (it also prints capcode 671968 fn 1, which is not a real page, see below); 2400 capcode 1022869 fn 1 same text | Replayed through the full CU8 path by FM-modulating the audio at 960 kS/s |
| multimon-ng `test/samples/bch_reference/pocsag_{clean,1bit,2bit,inv_clean,inv_1bit,inv_2bit}.raw` | Reference recordings with 0, 1 and 2 bit errors in every codeword, both polarities | multimon-ng: capcodes 111111..666666, text `POCSAG_REF_*` / `POCSAG_INV_*` | Same replay |
| multimon-ng `gen-ng` (`gen_pocsag.c`, public domain) | POCSAG audio generator | multimon-ng decode | Candidate for fresh vectors (not run yet) |
| `tools/pocsag_golden_vectors.py` | Our independent encoder written from ITU-R M.584-2 | the standard | Host regression tests |

Replay result with the current decoder: all three samples and all six reference recordings decode to the oracle's capcode, function and text. The one difference, capcode 671968 in the 1200 bit/s sample, is multimon-ng's mistake: a scan of the whole recording finds a single sync word (1.55 s) followed by one batch (capcode 273040, then two idle words) and 0.5 s of unmodulated carrier; 671968 is read out of that tail, and multimon-ng's own test script expects the string. An oracle is evidence, not truth: check its surprising outputs against the signal. The replay found three defects that the synthetic tests could not: phantom capcode-0 pages when the carrier dies, pages accepted on an unproven stream after a missed sync, and every-word-corrected links being rejected.

These are demodulated audio, not off-air IQ. They show the framing and FEC logic against someone else's recordings; they do not show the RF front end.

## Programs that could generate more (not run)

- F5OEO `pocsag-encoder` (C, MIT): `address:message` lines to 16-bit audio.
- vladkorotnev `pocsag2sdr` (HackRF IQ at 8 MS/s, alphanumeric only, no licence stated).
- `gr-pocsag`, `gr-mixalot` (GNU Radio, old, HackRF-oriented). None targets the Pluto; the IQ is easy to resample for it.
- PortaPack Mayhem and rpitx transmit POCSAG from other hardware (not run).
- SigIDWiki "AFSK Paging Link" lists an IQ recording on Google Drive with no stated format or decode (not fetched).

## Pluto bench procedure (needs your go-ahead; nothing transmitted so far)

1. **Receive only, off air.** Record the paging channels with the RX1 antenna (`F:\Ai\PlutoSDR\realdata\capture_iq.py`, over the LAN), decode the same capture with multimon-ng as the oracle, then replay it through our decoder. This is the only source of real RF. Blocked today: the board answers on the network and accepts RX settings, but opening the RX buffer fails (`iio_readdev`: ENOENT), so no IQ was recorded.
2. **Conducted transmit.** Pluto TX1 to the receiver under test through at least 20 dB of attenuation, no antenna on any TX port, `tx-guard` affirmed, cable only. Content: the golden vectors and the multimon-ng reference audio, at 512/1200/2400 bit/s, both polarities, carrier offsets, and a second signal summed in baseband 25 kHz away to test selectivity (one TX LO, so the neighbour is made digitally). Ask what is physically between TX1 and the receiver before every transmission.
3. **Score** each run against the independent decode: capcode, function, text, and counts of missed and phantom pages.
