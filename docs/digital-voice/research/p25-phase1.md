# P25 Phase 1 research — 2026-11-29

## Scope and source confidence
This note scopes metadata-first receive integration, not a new P25 decoder. The existing receiver is in apps/orcsdr-tab5/ui/p25_decoder.* and p25_decoder_core.*. Normative authority is the TIA-102.BAAA Common Air Interface family; obtain the exact licensed/current edition and clause set before freezing implementation constants.

## Confirmed public technical summary
The Zetron P25 Radio Systems Training Guide (2023) describes 4800 symbols/s, two bits per symbol (9600 bit/s), C4FM four-level deviation states at ±600 and ±1800 Hz, and 12.5 kHz Phase 1 channelization. Public source: https://www.zetron.com/wp-content/uploads/2023/12/TG-001-5-0-0-P25-Training-Guide_rebrand.pdf. A public technical overview of TIA CAI describes 48-bit frame sync 0x5575F5FF77FF and 64-bit NID with NAC/DUID and BCH protection: https://radiofoundry.org/docs/spec/p25. Treat the TIA standard as normative, not these secondary summaries.

## Metadata-first
First event: BCH/parity-validated NID (NAC, DUID), followed by validated link control (source, destination, group/private) and encryption indication. Sync alone must not create a system or identity. Encryption is reported, never bypassed.

## Existing implementation and next step
The current P25 decoder core is app-scoped. Extract it into components/orcsdr_p25 only after mapping all dependencies and proving bit-identical output against the existing receiver on pinned vectors/captures. Keep existing P25 application ownership unchanged during extraction. Integrate as a fourth Digital Voice decoder only after host conformance and resource measurements.

## Open items
Exact TIA edition/clause references, CQPSK simulcast front-end compatibility, FEC/CRC coverage and test-vector licensing, current P25 real-RF acceptance evidence, and IMBE patent/licensing status remain to be audited. Voice codec work is not approved.
