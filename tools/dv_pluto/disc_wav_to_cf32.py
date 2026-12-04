#!/usr/bin/env python3
"""FM discriminator recording (mono 24-bit PCM WAV) back to the 48 kS/s complex baseband that orcsdr_ysf_iq_cli reads.

  disc_wav_to_cf32.py disc.wav out.cf32

The audio is FM-modulated again, so this tests symbol recovery and decoding, not RF reception. A recording has no
calibrated deviation: the 95th percentile of the audio is mapped to --p95-hz. Do not commit recordings or output.
"""
import argparse, math, wave
import numpy as np
from scipy.signal import resample_poly

OUT_RATE = 48000

def pcm24(data):
    b = np.frombuffer(data, np.uint8).reshape(-1, 3).astype(np.int32)
    v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
    return np.where(v >= 1 << 23, v - (1 << 24), v) / float(1 << 23)

def convert(audio, rate, p95_hz=2700.0):
    g = math.gcd(OUT_RATE, rate)
    y = resample_poly(audio, OUT_RATE // g, rate // g)
    y -= np.median(y)
    scale = np.percentile(np.abs(y), 95)
    if not np.isfinite(scale) or scale <= 0:
        raise SystemExit('the recording holds no signal (95th percentile is zero or not finite)')
    hz = y * (p95_hz / scale)
    return np.exp(2j * np.pi * np.cumsum(hz) / OUT_RATE).astype(np.complex64)

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('wav'); ap.add_argument('out'); ap.add_argument('--p95-hz', type=float, default=2700.0)
    a = ap.parse_args()
    with wave.open(a.wav, 'rb') as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 3:
            ap.error('expected a mono 24-bit PCM WAV')
        rate, data = w.getframerate(), w.readframes(w.getnframes())
    y = convert(pcm24(data), rate, a.p95_hz)
    y.tofile(a.out)
    print(f'{rate} Hz input, {len(y) / OUT_RATE:.2f} s')

if __name__ == '__main__':
    main()
