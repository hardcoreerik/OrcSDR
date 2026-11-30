# D-STAR DV research — 2026-11-29

## Primary source
JARL, D-STAR System / Technical Requirements for the Wireless System: https://www.jarl.com/d-star/shogen.pdf. The published technical requirements list GMSK as a modulation method, maximum data rate 4.8 kbit/s and maximum occupied bandwidth 6 kHz. The existing OrcSDR component also cites the JARL D-STAR Amateur Radio Standard: https://www.jarl.org/English/7_dstar/STD7_0_E.pdf. Exact edition and clause references for radio-header FEC, scrambler and interleaver must be pinned before final implementation sign-off.

## Existing implementation
components/orcsdr_digital_voice_rx contains a hard-bit DV radio-header decoder and streaming sync scanner. It performs header descrambling/deinterleaving, terminated K=3 Viterbi decoding and X.25 CRC validation before exposing MY/UR/repeater fields. It is not a GMSK IQ receiver and is not real-RF validated.

## Front-end implications
The 6 kHz occupied-bandwidth limit fits nominally within the 8.2 kHz channelizer low-pass. The implementation still needs CFO, timing, polarity and filter group-delay tests. A GMSK frontend must not treat sync as a valid callsign.

## Metadata-first and codec
First deliverable is a CRC-validated DV header and routing callsigns. AMBE voice is out of scope pending explicit owner/legal approval.
