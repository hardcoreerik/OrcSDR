"""Run the standalone CU8 converter on quantized passband and alias probes."""
import argparse
import subprocess
from pathlib import Path

import numpy as np


def check(exe, rate):
    n = np.arange(rate)
    for freq in (0, 130000, 198400, -198400, 546000, -546000, 744188, 942588):
        z = 100 * np.exp(2j * np.pi * freq / rate * n)
        raw = np.rint(np.column_stack([z.real, z.imag]) + 128).astype("u1")
        run = subprocess.run(
            [exe, str(rate)], input=raw.tobytes(), capture_output=True,
            timeout=10, check=True,
        )
        assert b"clips=0 " in run.stderr
        x = np.frombuffer(run.stdout, "<i2").reshape(320 * 2160, 2)
        y = (x[:, 0] + 1j * x[:, 1])[32:] / 25600
        gain = 20 * np.log10(max(1e-12, np.sqrt(np.mean(abs(y) ** 2))))
        ref = np.exp(2j * np.pi * freq / 744187.5 * np.arange(32, len(x)))
        error = np.sqrt(np.mean(abs(y - ref) ** 2))
        print(rate, freq, round(gain, 3), round(error, 5))
        if abs(freq) <= 198400:
            assert abs(gain) < 0.25 and error < 0.03
        else:
            assert gain < -40


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    args = parser.parse_args()
    for rate in (2400000, 2560000):
        check(args.exe.resolve(), rate)
