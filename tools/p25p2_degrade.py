"""Adds seeded white noise to 48 kS/s complex float32 channel files, so every decoder under test gets identical input.

SNR is signal power over noise power inside 12.5 kHz, with signal power taken from the file's loud 10 ms blocks.
usage: p25p2_degrade.py out_dir snr_db[,snr_db...] file.f32 ...   (writes out_dir/snr_XX/<same name>)
"""
import os
import sys
import zlib

import numpy as np


def main():
    out, levels, files = sys.argv[1], [float(v) for v in sys.argv[2].split(",")], sys.argv[3:]
    for path in files:
        x = np.fromfile(path, np.complex64)
        blocks = x[: len(x) // 480 * 480].reshape(-1, 480)
        power = np.mean(np.abs(blocks) ** 2, axis=1)
        signal = float(np.median(power[power > 0.25 * np.percentile(power, 95)]))
        name = os.path.basename(path)
        for snr in levels:
            noise_power = signal / 10 ** (snr / 10) * (48000 / 12500)
            rng = np.random.default_rng(zlib.crc32(("%s %g" % (name, snr)).encode()))
            noise = (rng.standard_normal(len(x)) + 1j * rng.standard_normal(len(x))) * np.sqrt(noise_power / 2)
            folder = os.path.join(out, "snr_%02d" % round(snr))
            os.makedirs(folder, exist_ok=True)
            (x + noise).astype(np.complex64).tofile(os.path.join(folder, name))


if __name__ == "__main__":
    main()
