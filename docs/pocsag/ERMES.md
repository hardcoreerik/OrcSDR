# ERMES reception

ERMES (European Radio MEssage System) is a different protocol from POCSAG, not a regional variant of it. A
POCSAG-only receiver can never decode it. OrcSDR reads it with `ui/ermes_decoder_core.cpp`, written from the public
ETSI specifications ETS 300 133-4 (air interface) and ETS 300 133-2 (character sets). No third-party decoder code was
used.

## What the air signal is

| Item | Value |
|---|---|
| Band | 169.4125-169.8125 MHz, channel n = 169.400 MHz + n x 25 kHz, n = 1..16 |
| Modulation | 4-level FM (4-PAM/FM), 3125 symbols/s = 6250 bit/s |
| Frequencies | +4687.5 Hz = 10, +1562.5 Hz = 11, -1562.5 Hz = 01, -4687.5 Hz = 00 (Gray) |
| Coding | BCH(30,18), generator x^12+x^11+x^9+x^7+x^6+x^3+x^2+1, corrects 2 errors |
| Batch | preamble, synchronisation word, system information (2 words), supplementary info (1), address partition, message partition of 9-word interleaved codeblocks |

The address-partition terminator and the message delimiter are fixed words that are **not** codewords: each is at
least 6 bit errors from every codeword, so they can never be mistaken for data.

## How OrcSDR reads it

1. Every 38.4 kS/s discriminator sample goes through a one-symbol integrator. A 30-symbol correlator (preamble +
   synchronisation word) finds batch timing, polarity, carrier offset and level gain at once. Detection needs a
   correlation of 0.85, a plausible gain, and at least two of the three system-information words to pass BCH, so noise
   does not lock.
2. After sync, symbols are sliced against the measured levels. The offset follows slow drift and the gain follows the
   outer levels (the sync pattern alternates outer levels, which filters attenuate, so its gain reads low).
3. The address partition is skipped to its terminator; the message partition starts at the next codeword index that
   is 8 modulo 9. Each 270-bit codeblock is de-interleaved and each word BCH-decoded.
4. A message is: delimiter, 36-bit header (22-bit local address, number, external bit, additional-info bit, 7-bit
   variable field), optional operator id and additional information, then data. The paging category gives tone,
   numeric (4-bit), alphanumeric (7-bit, ended by the EOM character) or transparent data (hex, up to the closing 1).

Words the code cannot correct are never hidden: the message carries the count and the text shows `?` where they fell.
A message whose header cannot be read is dropped and counted (`addresses_dropped`).

## Limits

- Long messages (additional-information types 000, 001, 101, 110) are shown piece by piece and marked incomplete; they
  are not reassembled across subsequences.
- Remote-programming, miscellaneous and temporary-address-pointer messages are not shown.
- Additional character sets (indicator other than 00000) are not applied.
- Greek capitals in the base set have no Latin-1 form and show as `?`.
- Carrier offset through the full receive chain is limited by the 10.5 kHz channel filter to about +-2.5 kHz.
- Intersymbol interference of the real transmit filter is only approximated in the tests.

## Test status

`tools/test-ermes-core.sh` (host, also run under AddressSanitizer/UBSan). The test transmitter is written separately
from the decoder, but both come from the same reading of the specification, so those tests show internal consistency,
not correctness against the real system.

## Real recording

The public Signal Identification Wiki recording `ERMES_IQ.zip` (uploaded 2016, 48 kS/s IQ WAV, 43.8 s, no licence
stated, so it is not committed here) was replayed through the decoder (`tools/ermes-replay/`):

- It locks on 52 batches and reads the system information as country code 28 (Switzerland, E.212 228), the signal being
  polarity-inverted. This confirms the batch layout, de-interleaving, the codeword start rule, the terminator and
  delimiter words, and the 36-bit header on a real transmission: every empty block is nine clean delimiter words.
- It decodes one complete alphanumeric page (a network announcement), with no uncorrectable words and 4 corrected bits.
- Most of the rest of the recording is empty batches; there is little other traffic to test against. About 120 words
  in the message partitions are still uncorrectable, and 28 headers were dropped. That points at remaining demodulator
  weakness on this signal (its transmit filter is stronger than the test model), not at the framing.
- The symbol-timing loop was added because of this recording: without it the sampling point drifted across each batch.
