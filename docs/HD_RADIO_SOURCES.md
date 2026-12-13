# FM HD Radio receiver sources for Tab5

Phase 1 literature scout, 2026-12-11. Independent design inputs only. No third-party code, tables, captures or binaries were imported. Repository links track upstream.

## Input and processing budget

The [theori-io/nrsc5 public API](https://github.com/theori-io/nrsc5/blob/master/include/nrsc5.h) accepts complex unsigned 8-bit I/Q at 1,488,375 samples/s or native FM complex signed 16-bit I/Q at 744,187.5 samples/s. Both amount to 2,976,750 bytes/s before buffering and copies. These are receiver interface rates. A different tuner rate needs a verified bandwidth and rate conversion plan. Start from wideband I/Q before analog FM demodulation.

[Espressif ESP-DSP](https://github.com/espressif/esp-dsp) provides FFT and filter primitives under Apache-2.0. Benchmark acquisition and sustained tracking on ESP32-P4 with USB and display active. Record processing time per block, dropped samples and peak internal RAM and PSRAM use. Real-time performance remains unmeasured.

## Separate evidence for each receiver stage

[NRSC-5-E, Figure 14](https://www.nrscstandards.org/standards-and-guidelines/documents/standards/nrsc-5-e/nrsc-5-e.pdf#page=29) maps the FM layers to the [NRSC reference documents](https://www.nrscstandards.org/standards-and-guidelines/documents/standards/nrsc-5-e/nrsc-5-e.asp).

1. **Synchronization** under 1011s requires stable OFDM timing and frequency tracking with reference carriers. Sideband energy alone is only a candidate. Check acquisition, loss and reacquisition against known FM hybrid and analog-only captures.
2. **Station information** requires recovering and error-checking the PIDS channel for SIS (1020s). Compare station identity with an independent receiver on the same recording. Song and artist data require separate program data processing (1014s, 1085s, 1028s).
3. **Audio** requires transport recovery (1017s), HDC decoding and continuous PCM playback. The [nrsc5 receiver](https://github.com/theori-io/nrsc5) distinguishes HDC packet output from decoded audio and documents FAAD2 support. Budget the codec separately and verify decoder rights before distribution.

## Provenance and redistribution

Use nrsc5 as an external comparison receiver ([GPL-3.0-or-later](https://github.com/theori-io/nrsc5/blob/master/LICENSE)). [Argilo's gr-nrsc5](https://github.com/argilo/gr-nrsc5) is a GPL-3.0 transmitter reference for framing and possible offline test generation. It gives no receiver performance evidence. Treat the standards as copyrighted references. This scout establishes no redistribution or patent clearance for standard text, codec implementations or dependencies. Pin versions and review applicable licenses and notices before incorporating any component.
## Size and timing reference for the first benchmark

Pinned upstream nrsc5 revision 33f891201616a7c2d85a51c1beef651d475b5381. These are independent calculations from upstream declarations. No implementation was incorporated. Assume 8 bytes per complex float, 4 per float and 1 per soft byte.

| Reference working storage | Calculation | Bytes |
| --- | --- | ---: |
| [Two acquisition arrays](https://github.com/theori-io/nrsc5/blob/33f891201616a7c2d85a51c1beef651d475b5381/src/acquire.h) | 2 x 2160 x 33 x 8 | 1,140,480 |
| [Symbol and phase arrays](https://github.com/theori-io/nrsc5/blob/33f891201616a7c2d85a51c1beef651d475b5381/src/sync.h) | 2048 x 32 x (8 + 4) | 786,432 |
| [Primary main buffer](https://github.com/theori-io/nrsc5/blob/33f891201616a7c2d85a51c1beef651d475b5381/src/decode.h) | 4 x 10 x 18 x 32 x 16 | 368,640 |
| Selected arrays only | | 2,295,552 |

The [FM constants](https://github.com/theori-io/nrsc5/blob/33f891201616a7c2d85a51c1beef651d475b5381/src/defines.h) give 2048 + 112 samples per symbol. At the [native FM rate](https://github.com/theori-io/nrsc5/blob/33f891201616a7c2d85a51c1beef651d475b5381/include/nrsc5.h) that is 344.53125 symbols/s or 2.9025 ms per symbol. A 32-symbol batch spans about 92.88 ms. This is signal time, not available CPU time. Measure burst processing and buffer traffic as well as sustained throughput. These sizes exclude FFT workspace, additional decoder state, HDC, stacks, input conversion and the existing application. They are neither an embedded minimum nor a memory reservation.

## Integrated receiver follow-up

The [nrsc5 frame parser](https://github.com/theori-io/nrsc5/blob/master/src/frame.c)
was consulted for packet fragment flags and service header field meanings.
The [output parser](https://github.com/theori-io/nrsc5/blob/master/src/output.c)
was reviewed for metadata and future artwork research. Credit the nrsc5
contributors under the [project license](https://github.com/theori-io/nrsc5/blob/master/LICENSE).
The Tab5 stream and parsing changes were independently written. No third-party
codec sources or binaries are bundled. The [Artist Experience overview](https://hdradio.com/broadcasters/engineering-support/artist-experience/)
describes optional station images. Image transfer remains unimplemented.
