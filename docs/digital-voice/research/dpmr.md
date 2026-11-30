# dPMR research — 2026-11-29

## Primary sources
ETSI TS 102 658 and ETSI TS 102 490 define dPMR requirements and air-interface details. The exact applicable editions, clauses and numeric constants for modulation, symbol rate, deviation, framing, scrambling, interleaving, FEC and CRC have not been pinned here. Mark these details UNCONFIRMED and do not implement until the ETSI documents are checked directly.

## Front-end implications
dPMR is a narrowband 6.25 kHz-class 4FSK system and is a better candidate for the current 48 kS/s/8.2 kHz profile than TETRA, subject to measured passband and CFO margin. Test both polarities, timing, frequency offset and adjacent-channel rejection using standard-conformant vectors.

## Metadata-first and codec
First useful event: integrity-validated colour code, call type and identities. AMBE+2 licensing/patent status must be reviewed before any speech work. No vocoder implementation is approved.
