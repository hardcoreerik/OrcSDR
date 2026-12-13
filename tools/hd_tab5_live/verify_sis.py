"""Check captured PIDS bytes independently in Python and replay the host directory."""
import sys
from collections import Counter
from pathlib import Path

import numpy as np
from verify import require, verify

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from hd_pids import BLOCK, checked, number
from hd_services import Directory, descriptors


def examine(path, positive, *, device_directory=False, missing=None):
    verify(path, positive)
    rows = [line.split() for line in path.read_text().splitlines() if line.startswith("HD_SIS ")]
    require(len(rows) == 128, "missing SIS rows")
    if missing is not None:
        require([int(r[1]) for r in rows if r[2] == "-1"] == missing, "SIS gap changed")
    if device_directory:
        device = [s.split() for s in path.read_text().splitlines() if s.startswith("HD_DIR ")]
        require(len(device) == 128, "missing directory")
    table = Directory()
    names, ads, messages = Counter(), Counter(), 0
    first_name = first_both = None
    listed = ()
    for i, (_, seq, side, hexword, label, country, facility) in enumerate(rows, 1):
        require(int(seq) == i and country == "-" and facility == "0", "unexpected identity")
        bits = np.unpackbits(np.frombuffer(bytes.fromhex(hexword), np.uint8))
        if side == "-1":
            require(not bits.any(), "invalid word escaped rejection")
            bits = None
        else:
            require(side == "0" and checked(bits), "bad orientation or CRC")
            messages += 1
            if number(bits[:6]) == 1:
                text = "".join(chr(65 + number(bits[j:j+5])) for j in (6, 11, 16, 21))
                require(number(bits[26:28]) == 0, "unexpected suffix")
                names[text] += 1
            for ad in descriptors(bits):
                ads[ad.hd] += 1
        require(label == ("KRVM" if names["KRVM"] >= 2 else "-"), "name confirmation")
        if label != "-" and first_name is None:
            first_name = i
        listed = table.update(i * BLOCK, None if label == "-" else label, bits)
        if device_directory:
            mask = sum(1 << (x.hd - 1) for x in listed)
            entries = [f"{x.hd}/{x.program_type}/{x.sound}" for x in listed]
            require(not any(x.restricted for x in listed), "restricted service")
            require(device[i - 1] == ["HD_DIR", seq, str(mask), "0", *entries], "directory mismatch")
        if len(listed) == 2 and first_both is None:
            first_both = i
        if first_both:
            require([x.hd for x in listed] == [1, 2], "lost confirmed service")
    print(path.name, messages, names, ads, first_name, first_both)
    if positive:
        hd2_count = 7 if path.name == "hd-live-pie2.log" else 8
        require(ads == {1: 8, 2: hd2_count} and first_both is not None, "directory incomplete")
        enough = messages >= 125 if missing is None else messages == 128 - len(missing)
        require(first_name in ((4, 5) if device_directory else (5, 6)) and enough,
                "unexpected PIDS loss")
        for index in range(1, 17):
            listed = table.update((128 + index) * BLOCK, "KRVM", None)
        require(not listed, "expired services retained")
    else:
        require(not messages and not names and not ads and not listed, "stale metadata")


if __name__ == "__main__":
    for case in ("sis1", "siscontrol", "sis2"):
        examine(Path(sys.argv[1]) / f"hd-live-{case}.log", case != "siscontrol")
