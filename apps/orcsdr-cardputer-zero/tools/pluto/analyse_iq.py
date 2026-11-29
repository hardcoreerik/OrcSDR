#!/usr/bin/env python3
"""Analyse a captured IQ file: level, clipping, pilot and channel shape.

Repeatability matters more than resolution here. An earlier version used a
modulo-based segment index that silently analysed very few (often identical) frames,
and four captures of the same configuration gave pilot readings from 8.6 to 36.8 dB.
Nothing downstream can be concluded from a metric like that, so this version:

  - takes evenly spaced, non-overlapping frames across the whole capture
  - reports how many frames went into the average, so instability is visible

Run: analyse_iq.py [file] [rate_sps]
"""
import sys

import numpy as np

PATH = sys.argv[1] if len(sys.argv) > 1 else "/tmp/r.iq"
RATE = float(sys.argv[2]) if len(sys.argv) > 2 else 21524473.0
PILOT = -2690559.0
NFFT = 4096


def main():
    raw = np.fromfile(PATH, dtype=np.int16)
    count = (raw.size // 2) * 2
    if count < NFFT * 8:
        print("file %s: too little data (%d samples)" % (PATH, count // 2))
        return 1
    iq = raw[:count].reshape(-1, 2)
    peak = int(np.max(np.abs(iq)))
    print("file %s  samples %d  peak %d  clipped %.3f%%"
          % (PATH, len(iq), peak, float(np.mean(np.abs(iq) >= 2040)) * 100.0))

    x = iq[:, 0].astype(np.float32) + 1j * iq[:, 1].astype(np.float32)
    frames = len(x) // NFFT
    window = np.hanning(NFFT)
    # Evenly spaced frames across the capture, so one bad stretch cannot dominate.
    picks = np.linspace(0, frames - 1, min(frames, 200)).astype(int)
    psd_sum = np.zeros(NFFT)
    for f in picks:
        seg = x[f * NFFT:(f + 1) * NFFT] * window
        psd_sum += np.abs(np.fft.fftshift(np.fft.fft(seg))) ** 2
    psd = psd_sum / len(picks)
    freqs = np.fft.fftshift(np.fft.fftfreq(NFFT, 1.0 / RATE))

    edges = np.arange(-3000000, 3000001, 500000)
    vals = []
    for lo, hi in zip(edges[:-1], edges[1:]):
        mask = (freqs >= lo) & (freqs < hi)
        vals.append(10.0 * np.log10(float(np.mean(psd[mask])) + 1e-9) if mask.any() else float("nan"))
    base = float(np.nanmedian(vals))

    print("  frames averaged: %d" % len(picks))
    print("  channel profile, -3 to +3 MHz (dB relative to channel median):")
    for lo, hi, v in zip(edges[:-1], edges[1:], vals):
        print("    %+5.1f..%+5.1f MHz %7.1f dB %s"
              % (lo / 1e6, hi / 1e6, v - base, "#" * max(0, int(round(v - base + 12)))))

    pilot_mask = np.abs(freqs - PILOT) < 15000
    noise_mask = np.abs(freqs) > 4.5e6
    if pilot_mask.any() and noise_mask.any():
        noise = float(np.mean(psd[noise_mask]))
        pilot = float(np.max(psd[pilot_mask]))
        print("  pilot %.1f dB above band-edge noise" % (10.0 * np.log10(pilot / max(noise, 1e-9))))
    print("  channel flatness: %.1f dB spread across 6 MHz" % (max(vals) - min(vals)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
