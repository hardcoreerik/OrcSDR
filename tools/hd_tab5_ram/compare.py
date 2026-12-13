"""Check the two ten-window bench runs and report compute-only headroom."""
import argparse
from pathlib import Path
from statistics import mean


def read(path):
    lines = [line.split() for line in path.read_text().splitlines()]
    if len(lines) != 22:
        raise ValueError("expected two ten-window captures")
    result = []
    for offset, freq in ((0, "91900000"), (11, "96100000")):
        header = lines[offset]
        if header[:3] != [freq, "HD_READY", "360"] or len(header) != 5:
            raise ValueError("expected normalized frequency and 360 MHz")
        rows = lines[offset + 1 : offset + 11]
        for i, row in enumerate(rows, 1):
            if len(row) != 13 or row[0] != "HD_ROW" or int(row[2]) != i * 69120:
                raise ValueError("invalid report window")
        result.append((int(header[3]), rows))
    return result


def compare(before, after):
    old, new = read(before), read(after)
    for (_, previous), (_, current) in zip(old, new):
        for a, b in zip(previous, current):
            if a[:-2] != b[:-2]:
                raise ValueError(f"changed signal result at pair {a[2]}")
    for name, result in (("baseline", old), ("candidate", new)):
        size, rows = result[0]
        # Exclude the first window, when there is insufficient FFT history.
        active = rows[1:]
        if any(int(r[6]) < 0 for r in active):
            raise ValueError("missing KRVM reference observation")
        times = [int(r[-2]) + int(r[-1]) for r in active]
        slack = 1 - mean(times) * 744187.5 / (69120 * 1e6)
        print(
            name, "bytes", size, "reference_us", round(mean(int(r[-1]) for r in active)),
            "average_us", round(mean(times)), "max_us", max(times),
            "headroom", f"{slack:.2%}",
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    compare(**vars(parser.parse_args()))
