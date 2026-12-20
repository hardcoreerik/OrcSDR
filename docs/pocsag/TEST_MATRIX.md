# Test matrix

| Dimension | Values | Tool |
| --- | --- | --- |
| Baud | 512, 1200, 2400 | sweep, inject |
| Polarity | standard, inverted; AUTO and forced | core tests, sweep |
| SNR (12.5 kHz) | 30 to 2 dB | sweep, inject |
| Carrier offset, deviation, clock error, drift | 0 to 7.5 kHz; 1.5 to 8 kHz; 500 ppm; 1 kHz/s | sweep |
| Preamble, late start, impulses, level | 576 to 0 bits; skip; 100/s; 0.005 to 1.4 | sweep |
| Adjacent channel | 12.5 and 25 kHz, 0 to +40 dB | sweep |
| Noise only | false pages | inject `--control` |
| Character sets | French, German, Swedish, Danish | `pager_charset_tests` |
| Another decoder | multimon-ng 1.3.0 | inject `--multimon` |
| Hardware | ESP32-P4 Tab5, live air | manual |

Not covered: multipath, real transmitter shaping, long soak.
