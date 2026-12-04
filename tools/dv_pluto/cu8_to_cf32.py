#!/usr/bin/env python3
"""RTL-SDR CU8 capture to the 48 kS/s complex baseband that orcsdr_ysf_iq_cli reads. No hardware is touched here.

  cu8_to_cf32.py capture.cu8 out.cf32 --rate 960000 --offset-hz 250000

--offset-hz is the wanted carrier relative to the capture's tuned frequency. Do not commit captures.
"""
import argparse, math
import numpy as np
from scipy.signal import resample_poly

OUT_RATE = 48000

def convert(raw, rate, offset_hz):
    x = (raw[0::2].astype(np.float32) - 127.4) + 1j * (raw[1::2].astype(np.float32) - 127.4)
    x = (x - x.mean()) / 127.5                    # the mean is the dongle's DC spike
    turns = np.mod(np.arange(len(x)) * (offset_hz / rate), 1.0)
    x *= np.exp(-2j * np.pi * turns).astype(np.complex64)
    g = math.gcd(OUT_RATE, rate)
    return resample_poly(x, OUT_RATE // g, rate // g).astype(np.complex64)

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('capture'); ap.add_argument('out')
    ap.add_argument('--rate', type=int, default=960000); ap.add_argument('--offset-hz', type=float, default=0.0)
    a = ap.parse_args()
    raw = np.fromfile(a.capture, np.uint8)
    y = convert(raw[:len(raw) & ~1], a.rate, a.offset_hz)
    y.tofile(a.out)
    print(f'{len(y) / OUT_RATE:.2f} s, clipped bytes {np.mean((raw == 0) | (raw == 255)):.1e}')

if __name__ == '__main__':
    main()
