# POCSAG regression results

## Host (WSL, g++)

Passed: `test-pocsag-core.sh` (including sanitizers and character sets), crypto, scan-list, store, verifier, dashboard
render, `test-flex-core.sh`, `test-pager-app-layer.sh`, `serial_pocsag_tests`, map tests (16) and catalog security (5).

## Against multimon-ng 1.3.0

Synthetic pages in white noise, 3 pages per burst, 10 bursts per cell, baud detected by OrcSDR and given to
multimon-ng. multimon-ng sat behind the injector's plain FM discriminator, so this is not its best possible setup.
Pages recovered out of 30, OrcSDR / multimon-ng:

| SNR (12.5 kHz) | 512 | 1200 | 2400 |
| --- | --- | --- | --- |
| 12, 9 dB | 30 / 30 | 30 / 30 | 30 / 30 |
| 6 dB | 30 / 26 | 30 / 23 | 30 / 23 |
| 4 dB | 30 / 0 | 30 / 0 | 8 / 0 |
| 2 dB | 29 / 0 | 9 / 0 | 0 / 0 |

Near the limit OrcSDR also reports some pages with wrong text (14 at 1200 baud 2 dB, 9 at 2400 baud 4 dB). Neither
decoder produced a page from noise alone.

## On the Tab5

| Measure | Value |
| --- | --- |
| Radio/decoder task load on the pager screen | 48 to 53 % of one core |
| Free internal RAM / lowest seen | 54 KB / 37 KB after boot (15 KB after a long session) |
| Application image | 5,681,632 bytes, 13 % of the partition free |

No live page was decoded on the bench. Accented characters were checked on the host, not on air.
