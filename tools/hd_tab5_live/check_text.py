"""Compare metadata without printing program text or retaining media."""

import subprocess
import sys
from pathlib import Path

from verify import require
from verify_payload import inspect_frame, metadata, unwrap


def fingerprint(value):
    acc = 2166136261
    for byte in value.encode("ascii"):
        acc = ((acc ^ byte) * 16777619) & 0xFFFFFFFF
    return acc


def messages(case, pair):
    expected = []
    parsed = [inspect_frame(raw) for raw in pair]
    for hd in range(2):
        wire = b"".join(p[1][hd] for p in parsed)
        for m in wire.split(b"\x7e")[1:-1]:
            if not m:
                continue
            data = unwrap(b"\x7e" + m + b"\x7e")
            if case.startswith("pie") and not hd:
                require(data.endswith(b"\x00S"), "HD1 suffix")
                data = data[:-2]
            p = metadata(data, hd, 0, live=True)
            expected.append(
                f"{hd + 1} {p.sequence} {fingerprint(p.title)} {fingerprint(p.artist)}"
            )
    return expected


def check(binary, folder):
    banks = []
    expected = []
    for case in ("payload2", "stored1", "stored2", "piediag", "pie2"):
        pair = [(folder / f"{case}.{i}.p1").read_bytes() for i in range(2)]
        banks.extend(pair)
        expected.extend(messages(case, pair))
    output = subprocess.check_output([binary], input=b"".join(banks), timeout=10)
    require(expected and output.decode().splitlines() == expected, "text mismatch")
    print("PASS", len(expected), "messages, 10 split messages checked")


if __name__ == "__main__":
    check(*map(Path, sys.argv[1:]))
