#!/usr/bin/env python3
"""Capture ATSC IQ at an arbitrary rate and report the channel's shape.

Two things matter and only one of them has been measured so far:

  level   - overall power versus an empty channel
  shape   - whether the 6 MHz channel is flat or notched

A flat, loud channel that will not decode points at SNR or the modulation path; a
notched one points at multipath or filter droop. Printing the sub-band profile makes
that visible instead of inferred.

The rate matters for a specific reason: at 10.762 MS/s the pilot sits at exactly half
Nyquist, where the AD9361's half-band and FIR decimation filters droop. Capturing at
a higher rate moves the channel to a flat part of those filters, at the cost of
software decimation instead of hardware decimation.

Run: capture_iq.py [centre_hz] [rate_sps] [bw_hz] [gain_db] [seconds] [out]
"""
import subprocess
import sys

import numpy as np

CENTRE = float(sys.argv[1]) if len(sys.argv) > 1 else 557e6
RATE = int(sys.argv[2]) if len(sys.argv) > 2 else 21524474
BW = sys.argv[3] if len(sys.argv) > 3 else "8000000"
GAIN = sys.argv[4] if len(sys.argv) > 4 else "50"
SECONDS = sys.argv[5] if len(sys.argv) > 5 else "2"
OUT = sys.argv[6] if len(sys.argv) > 6 else "/tmp/cap.iq"


def set_attr(channel, attr, value):
    subprocess.run(["iio_attr", "-u", "local:", "-c", "ad9361-phy", channel, attr, value],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)


def main():
    set_attr("voltage0", "sampling_frequency", str(RATE))
    set_attr("voltage0", "rf_bandwidth", BW)
    set_attr("voltage0", "gain_control_mode", "manual")
    set_attr("voltage0", "hardwaregain", GAIN)
    set_attr("altvoltage0", "frequency", str(int(CENTRE)))

    applied_rate = subprocess.run(
        ["iio_attr", "-u", "local:", "-c", "ad9361-phy", "voltage0", "sampling_frequency"],
        capture_output=True, text=True, check=False).stdout.strip().split()[-1]

    with open(OUT, "wb") as handle:
        subprocess.run(["timeout", SECONDS, "iio_readdev", "-u", "local:", "-b", "65536",
                        "cf-ad9361-lpc", "voltage0", "voltage1"],
                       stdout=handle, stderr=subprocess.DEVNULL, check=False)

    raw = np.fromfile(OUT, dtype=np.int16)
    count = (raw.size // 2) * 2
    print("centre %.3f MHz  rate %s S/s  bw %s  gain %s dB" % (CENTRE / 1e6, applied_rate, BW, GAIN))
    if count < 1 << 16:
        print("  no data")
        return
    iq = raw[:count].reshape(-1, 2)
    peak = int(np.max(np.abs(iq)))
    clipped = float(np.mean(np.abs(iq) >= 2040)) * 100.0
    print("  samples %d  peak %d  clipped %.3f%%  bytes %d"
          % (len(iq), peak, clipped, count * 2))

    # Sub-band profile across the 6 MHz channel, in 500 kHz steps.
    x = (iq[:, 0] + 1j * iq[:, 1]).astype(np.complex64)
    nfft = 4096
    frames = min(len(x) // nfft, 400)
    if frames < 4:
        print("  too few frames for a spectrum")
        return
    psd = np.zeros(nfft)
    window = np.hanning(nfft)
    step = max(1, len(x) // frames // nfft)
    for f in range(frames):
        seg = x[f * step * nfft % max(1, len(x) - nfft):][:nfft]
        if seg.size < nfft:
            break
        psd += np.abs(np.fft.fftshift(np.fft.fft(seg * window))) ** 2
    psd /= frames
    freqs = np.fft.fftshift(np.fft.fftfreq(nfft, 1.0 / RATE))

    edges = np.arange(-3000000, 3000001, 500000)
    profile = []
    for lo, hi in zip(edges[:-1], edges[1:]):
        mask = (freqs >= lo) & (freqs < hi)
        profile.append(10.0 * np.log10(float(np.mean(psd[mask])) + 1e-9) if mask.any() else float("nan"))
    base = np.nanmedian(profile)
    print("  sub-band profile (dB relative to channel median), -3 MHz to +3 MHz:")
    for lo, hi, value in zip(edges[:-1], edges[1:], profile):
        bar = "#" * max(0, int(round((value - base) + 10)))
        print("    %+5.1f..%+5.1f MHz %6.1f dB %s" % (lo / 1e6, hi / 1e6, value - base, bar))


if __name__ == "__main__":
    main()
