#!/usr/bin/env python3
"""Analyse a captured IQ file: level, clipping, pilot and channel shape.

Kept separate from capture because the combined script proved unreliable on the
device, and a capture that silently writes nothing is worse than two steps that each
report their own result.

Run: analyse_iq.py [file] [rate_sps]
"""
import sys

import numpy as np

PATH = sys.argv[1] if len(sys.argv) > 1 else "/tmp/d557.iq"
RATE = float(sys.argv[2]) if len(sys.argv) > 2 else 10762237.0
PILOT = -2690559.0

raw = np.fromfile(PATH, dtype=np.int16)
count = (raw.size // 2) * 2
print("file %s  bytes %d  samples %d" % (PATH, raw.size * 2, count // 2))
if count < 1 << 15:
    print("  no data")
    raise SystemExit(1)

iq = raw[:count].reshape(-1, 2)
print("  peak %d  clipped %.3f%%" % (int(np.max(np.abs(iq))),
                                     float(np.mean(np.abs(iq) >= 2040)) * 100.0))

x = (iq[:, 0] + 1j * iq[:, 1]).astype(np.complex64)
nfft = 4096
window = np.hanning(nfft)
frames = min(len(x) // nfft, 500)
psd = np.zeros(nfft)
for f in range(frames):
    seg = x[f * nfft:(f + 1) * nfft] * window
    psd += np.abs(np.fft.fftshift(np.fft.fft(seg))) ** 2
psd /= max(frames, 1)
freqs = np.fft.fftshift(np.fft.fftfreq(nfft, 1.0 / RATE))

edges = np.arange(-3000000, 3000001, 500000)
vals = []
for lo, hi in zip(edges[:-1], edges[1:]):
    mask = (freqs >= lo) & (freqs < hi)
    vals.append(10.0 * np.log10(float(np.mean(psd[mask])) + 1e-9) if mask.any() else float("nan"))
base = float(np.nanmedian(vals))
print("  channel profile, -3 to +3 MHz (dB relative to channel median):")
for lo, hi, v in zip(edges[:-1], edges[1:], vals):
    print("    %+5.1f..%+5.1f MHz %7.1f dB %s" % (lo / 1e6, hi / 1e6, v - base,
                                                  "#" * max(0, int(round(v - base + 12)))))
pilot_mask = np.abs(freqs - PILOT) < 20000
noise_mask = np.abs(freqs) > 4.2e6
if pilot_mask.any() and noise_mask.any():
    noise = float(np.mean(psd[noise_mask]))
    pilot = float(np.max(psd[pilot_mask]))
    print("  pilot %.1f dB above band-edge noise" % (10.0 * np.log10(pilot / max(noise, 1e-9))))
spread = max(vals) - min(vals)
print("  channel flatness: %.1f dB spread across 6 MHz" % spread)
