#!/usr/bin/env python3
"""Compare OrcSDR's offline dibit replay against a two-slot generator manifest."""
import argparse
import json
import subprocess
import tempfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay", type=Path)
    parser.add_argument("fixture", type=Path)
    arg = parser.parse_args()
    m = json.loads((arg.fixture / "expected.json").read_text(encoding="utf-8"))
    source = arg.fixture / "lab.dibits"

    def replay(path):
        return subprocess.run(
            [str(arg.replay.resolve()), str(path),
             *[str(m[key]) for key in ("WACN", "System", "NAC")]],
            capture_output=True, text=True, encoding="ascii", check=True,
        ).stdout.splitlines()

    raw = replay(source)
    mac = [f"M {v['Physical']} {v['Logical']} {v['MAC']}" for v in m["Events"]]
    voice = [f"V {v['Physical']} {v['Logical']} {v['Index']} {v['AMBE49']} 0 0" for v in m["Words"]]
    for prefix, expected in (("M ", mac), ("V ", voice)):
        observed = [line for line in raw if line.startswith(prefix)]
        if observed != expected:
            first = next((i for i, (got, want) in enumerate(zip(observed, expected)) if got != want), None)
            parser.exit(1, f"{prefix.strip()} mismatch: got {len(observed)}, expected {len(expected)}, index {first}\n")
    summaries = [line for line in raw if line.startswith("S ")]
    if len(summaries) != 1:
        parser.exit(1, "missing or repeated alignment summary\n")
    aligned, loss, rejects = map(int, summaries[0].split()[1:])
    if not aligned or loss or rejects or len(mac) != 4 or not voice:
        parser.exit(1, "unexpected loss, rejection, or empty call fixture\n")
    print(f"OrcSDR replay: {aligned} aligned bursts, {len(mac)} exact FACCH events, "
          f"{len(voice)} exact AMBE49 words, two slots, zero corrections or rejects")

    # Break one slot's clear-call start without disturbing framing or the
    # other slot. Integrity failure must not open that slot to voice.
    with tempfile.TemporaryDirectory(prefix="p25p2-kit-") as tmp:
        for slot in (0, 1):
            starts = [e for e in m["Events"] if e["Logical"] == slot
                      and bytes.fromhex(e["MAC"])[0] >> 5 == 1]
            if len(starts) != 1:
                parser.exit(1, f"expected one clear-call start on slot {slot}\n")
            bad = bytearray(source.read_bytes())
            bad[starts[0]["At"] + 30] ^= 1  # FACCH data, not ISCH or DUID.
            damaged = Path(tmp) / f"slot{slot}-broken-start.dibits"
            damaged.write_bytes(bad)
            got = [line for line in replay(damaged) if line.startswith("V ")]
            other = [line for line in voice if int(line.split()[2]) != slot]
            if got != other:
                parser.exit(1, f"slot {slot}: damaged start did not mute only this slot\n")
    print("Damaged clear-call starts: blocked both affected slots independently")


if __name__ == "__main__":
    main()
