"""Validate normalized device reports against the serial SRAM replay."""
import argparse
from pathlib import Path


def verify(previous, candidate):
    before = previous.read_text().splitlines()
    after = candidate.read_text().splitlines()
    if len(before) != 22 or len(after) != 23:
        raise ValueError("expected two ten-window recordings and one load report")
    for i, (old, new) in enumerate(zip(before, after[:22])):
        a, b = old.split(), new.split()
        if i in (0, 11):
            freq = "91900000" if i == 0 else "96100000"
            if a[:4] != b[:4] or b[:3] != [freq, "HD_READY", "360"] or b[5:] != [
                "producer=0", "lp_slots=0"
            ]:
                raise ValueError("wrong device configuration")
        elif (
            len(b) != 17 or b[0] != "HD_ROW" or int(b[2]) != i % 11 * 69120
            or a[:11] != b[:11] or a[13] != b[13] or b[16] != "0"
        ):
            raise ValueError(f"unexpected sample or signal result at row {i}")
    tag, *fields = after[-1].split()
    values = {k: int(v) for k, v in (field.split("=") for field in fields)}
    if tag != "HD_LOAD" or values["windows"] != 24:
        raise ValueError("incomplete load test")
    if any(values[k] for k in ("producer", "late", "errors")):
        raise ValueError("wrong core, late publication or corrupted transfer")
    period = 69120 * 1e6 / 744187.5
    duration = values["windows"] * period
    if not (duration <= values["elapsed"] < duration + period):
        raise ValueError("invalid run duration or failure to drain")
    if values["queue"] >= 32 or values["lag"] >= period:
        raise ValueError("full queue or excessive report latency")
    print("20 windows matched, 768 symbols on time")
    for name in ("convert", "dsp"):
        print(name, f"{values[name] / duration:.2%} of input time")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("previous", type=Path)
    parser.add_argument("candidate", type=Path)
    verify(**vars(parser.parse_args()))
