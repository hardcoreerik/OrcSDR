# POCSAG host sweep results

Tool: `tools/pocsag_sweep.cpp`. Synthetic 2-FSK IQ at 960 kS/s from the independently encoded golden vectors, fed
through `Decoder::process_cu8`. SNR is carrier power over noise power in 12.5 kHz. 10 seeds per cell. A software
simulation: unshaped transitions, no multipath, no real tuner.

Build and run (Linux or WSL):

```sh
g++ -std=c++17 -O2 -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/core -Itests tools/pocsag_sweep.cpp \
  apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp apps/orcsdr-tab5/ui/flex_decoder_core.cpp \
  apps/orcsdr-tab5/ui/ermes_decoder_core.cpp \
  apps/orcsdr-tab5/core/pager_app_layer.cpp -lm -o pocsag_sweep
./pocsag_sweep baud=512,1200,2400 cfo=0,3000,5000,7500 snr=20
```

| Condition | Result |
| --- | --- |
| Carrier offset 0 to +/-5 kHz, all rates | all pages recovered |
| Carrier offset +/-7.5 kHz | 6 to 10 of 10, some wrong or partial pages |
| SNR 30 down to 6 dB, all rates (single page) | all but one recovered |
| SNR 4 dB | 512 and 1200 recovered; 2400: 4 of 10 |
| Deviation 1.5 to 8 kHz | all recovered |
| Clock error up to 500 ppm, drift up to 1 kHz/s | all recovered |
| No preamble | 2400 and 1200 all; 512: 8 of 10 |
| Carrier amplitude 0.005 to 1.4 of full scale | all recovered |
| Neighbour 25 kHz away, up to +40 dB | all recovered |
| Neighbour 12.5 kHz away, +20 dB or more | none recovered |
| AUTO, before and after this change | same |
| Forced NORMAL or INVERTED on a standard transmitter, before | none recovered |
| Forced, after | all recovered at 12 dB |

CPU, memory, noise-only and multimon-ng results: `docs/testing/POCSAG_REGRESSION_RESULTS.md`.

## ESP32-P4 device checks (Tab5 on COM39, RTL-SDR V3c class dongle)

- Build flashed application-only; boots and serves the serial API.
- Gain: with a manual 29.7 dB left on the airband screen, opening the pager switched to tuner AGC.
- Live listen, AUTO/AUTO, 7 minutes each on 157.450 and 152.0075 MHz: **no codewords**. Live decoding with this
  build is therefore not demonstrated. In-channel power ratio was 0.10 (noise) and 0.06 at the two reads.
- Not tested on hardware: a decode of any transmission, forced polarity, CPU load, long soak.
