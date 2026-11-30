# Yaesu System Fusion research — 2026-11-29

## Primary source
Yaesu, Amateur Radio Digital Specifications, Version 1.02, official document referenced by the existing OrcSDR metadata component: https://www.yaesu.com/Files/DFDF4D53-1B78-7375-E6C7A6E4B192BE13/Yaesu_Amateur%20Radio%20Digital%20Specs_1V02_EN-GB.pdf. Pin the edition and exact figure/clause references from the PDF before treating constants as normative in a release note.

## Existing implementation
components/orcsdr_digital_voice_rx accepts already-demodulated hard bits and decodes a 40-bit YSF frame sync and FICH metadata through convolutional decoding, extended Golay checks and CRC. It does not provide an IQ frontend, callsign decoder, DG-ID claim, Tab5 integration or voice.

## Front-end implications
DN-mode C4FM uses 4800 symbols/s. The current 48 kS/s path provides 10 samples/symbol. The 8.2 kHz low-pass may pass nominal narrowband C4FM baseband, but actual deviation, pulse shaping, CFO tolerance and group delay must be tested through the exact production channelizer. Add an IQ-to-soft-dibit frontend only after frequency-offset/timing sweeps and comparison with independent vectors.

## Metadata-first and codec
Emit only validated FICH fields. Do not label a callsign or DG-ID from FICH unless the corresponding protected field is decoded and validated. AMBE+2 voice is out of scope pending owner/legal approval; no vocoder is imported or implemented.
