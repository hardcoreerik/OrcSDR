"""Exercise every integer-symbol phase against two known, distinct P1 frames."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np


def check(binary, source):
    iq = source.with_suffix(".cs16").read_bytes()
    bits = np.fromfile(source.with_suffix(".bits"), "u1").reshape(2, 146176)
    if np.array_equal(bits[0], bits[1]) or np.any(bits > 1):
        raise ValueError("need two distinct binary frames")
    expected = np.packbits(bits[::-1]).tobytes()
    with tempfile.TemporaryDirectory() as folder:
        for phase in range(32):
            path = Path(folder) / f"{phase}.p1"
            result = subprocess.run(
                [binary, path], input=bytes(phase * 2160 * 4) + iq * 2,
                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=True, timeout=30,
            )
            match = re.search(rb"banks=2 broken=0 guards=(\d+),(\d+)\s*\Z", result.stderr)
            if not match or int(match[2]) - int(match[1]) != 512 * 2160:
                raise ValueError(f"phase {phase} lost continuity: {result.stderr.splitlines()[-1:]}")
            if path.read_bytes() != expected:
                raise ValueError(f"phase {phase} payload mismatch")
    print("32 phases, 64 consecutive-frame payloads checked, zero bit errors")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
