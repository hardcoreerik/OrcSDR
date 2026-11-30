# SIGNAL screen (2026-11-29)

Everything on one screen, all of it measured: a spectrum + scrolling waterfall of the raw 240 kS/s IQ, three small plots (RF level history, 4FSK symbols, I/Q scope), a signal summary and decoder / IQ diagnostics.

## Where the data comes from
- **Spectrum, waterfall, I/Q scope, noise floor, clipping:** `dv_spectrum.cpp` reuses the shared `rf_analysis` engine (FFT 512, about 10 frames a second, its own worker on core 1 at priority idle+1). `dv_radio` gets one new hook, `Hooks::raw_iq_tap`, called on the DSP task with the raw block; the tap copies it (non-blocking) and returns. The analyser runs only while LIVE or SIGNAL is on screen and is handed back (disabled, observer cleared) on hide/close, so RF Visualizer, RF Lab and AM Finder are unaffected.
- **Frequency axis:** the stream is centred 60 kHz below the selected channel (`tune_channel`). The header shows the real tuner centre and span; the selected channel is marked at its true offset (amber edges, white centre); the tuner centre is the dim dotted line.
- **Epoch/freshness:** a frame is shown only if its epoch and channel match the receiver's and it is under 500 ms old. A new epoch or channel starts the waterfall over. While scanning or discovering the spectrum says it cannot be a single-channel history.
- **Metrics:** RF level (receiver's relative level), peak / average / channel SNR (from the channel bins of the spectrum), noise floor (analyser), CFO and slicer SNR / BER (DMR decoder, only while fresh), counters from the receiver. A value nobody measured is "--". EVM, MER and a DQPSK constellation are NOT shown: DMR is 4FSK and nothing measures them.
- `RTL_DV SPEC` prints the producer state: active, newest frame age, seq, epoch, channel, centre, FFT size, drops.

## Flicker
Graphs are composed in PSRAM sprites (trace, three small plots, waterfall) and pushed once; the waterfall scrolls inside its sprite. Graphs repaint at most ten times a second. Host test: no full clear, no card refill, no repaint faster than 10 Hz.

## Measured on the tablets (FOLLOW 463.400 MHz, DMR)
| | spectrum off (SCAN tab) | spectrum on (SIGNAL tab) |
|---|---|---|
| COM17 worker busy | 23.0 % | 23.8 % |
| COM17 block time avg | 10.05 ms | 10.23 ms |
| COM39 worker busy | 22.4 % | 23.3 % |
| COM39 block time avg | 9.71 ms | 9.85 ms |
Ring drops, IQ loss and gaps: 0 in all four runs. Internal RAM: -0.8 KB on COM17 while the analyser task exists. PSRAM: about 0.9 MB for the sprites and history.
Redraw cost on SIGNAL (UI task): first version 136 ms (COM17) / 84 ms (COM39) average, 255 / 138 ms worst; with the waterfall in a sprite 26 / 9 ms average, 143 / 57 ms worst (worst = the first paint).
Frame rate 10 frames a second, 0 dropped blocks (`RTL_DV SPEC`).

## Not verified
Physical flicker is judged by eye by the owner; this note is host tests plus numbers. COM17 and COM39 have different dongles and antennas, so their spectra differ by design. Long-run soak and scanning-mode behaviour on the SIGNAL screen were not run.

## Direct tune
Tap the frequency on LIVE, SCAN or the SIGNAL context strip: the shared `freq_keypad` number pad opens (same pad as FM, AM and Home). A valid frequency (24 to 1766 MHz) returns `ActionKind::tune_frequency`; the receiver owner starts a FOLLOW on it with Protocol::unknown (every decoder rotates). An impossible value keeps the pad open and clears the field. Verified on COM17 by typing 462.5625: the tuner moved to 462.5025, the channel marker and the waterfall restarted.
