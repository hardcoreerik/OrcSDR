"""Compare selected-service unit order, lengths and fingerprints on private pairs."""
import subprocess
import sys
from pathlib import Path

from verify import require
from verify_payload import inspect_frame, units


def check(binary, folder):
    banks = []
    expected = []
    for case in ("payload2", "stored1", "stored2", "piediag", "pie2"):
        frames = []
        for n in range(2):
            raw = (folder / f"{case}.{n}.p1").read_bytes()
            programs = []
            inspect_frame(raw, boundaries=programs)
            frames.append((n*512*2160, programs))
            banks.append(raw)
        for service in (1, 2):
            for hd, seq, data in units(frames):
                if hd != service:
                    continue
                digest = 2166136261
                for b in data:
                    digest = ((digest ^ b) * 16777619) & 0xFFFFFFFF
                expected.append(f"{hd} {seq} {len(data)} {digest}")
    output = subprocess.check_output([binary], input=b"".join(banks), timeout=15)
    require(output.decode().splitlines() == expected and len(expected) == 630, "unit mismatch")
    print("PASS 630 selected units and stream reset checks")


if __name__ == "__main__":
    check(*map(Path, sys.argv[1:]))
