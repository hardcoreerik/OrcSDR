# TETRA research — 2026-11-29

## Primary source
ETSI EN 300 392-2, Terrestrial Trunked Radio (TETRA); Voice plus Data (V+D); Part 2: Air Interface. Use the applicable normative edition and its exact physical-layer, burst, scrambling, channel coding and broadcast/system-information clauses. The precise edition/clause references and FEC/CRC constants have not been pinned in this session; those values are UNCONFIRMED and must not be implemented from secondary summaries.

## Front-end constraint
TETRA uses pi/4-DQPSK, 18000 symbols/s and a 25 kHz carrier channel. A 48 kS/s complex stream has ±24 kHz Nyquist, but the existing 8.2 kHz low-pass removes a substantial portion of the required signal. Do not attempt TETRA through the current DMR/NXDN profile. Prototype a separate >=64 kS/s complex channel profile or a dedicated wideband channelizer, then measure CPU and PSRAM before integration.

## Metadata-first and codec
First useful output is CRC/FEC-validated broadcast/system information (MCC, MNC, colour code and location area where transmitted in clear). Detect encryption status, do not bypass it. TETRA ACELP codec rights and exact codec profile remain unresolved; no voice implementation is approved.
