"""Check a live rolling-bank capture, including private P1 files when supplied."""
import argparse
import zlib
from pathlib import Path

from verify import fields, require, verify
from verify_payload import inspect_frame, verify_units


def check(path, raw_dir, control):
    verify(path, not control)
    lines = path.read_text().splitlines()
    start = fields(lines[1], "HD_START")
    require(start["pie_checks"] == 520 and start["staged"] == 1, "filter preflight")
    end = fields(lines[-1], "HD_END")
    require(0 <= end["reserve_us"] < end["elapsed"], "history wait time")
    occupied = end["reserve_us"] + end["convert"] + end["receive_us"]
    require(end["receive_us"] >= 0 and occupied <= end["elapsed"], "producer timing overlap")
    count = 0 if control else 4
    banks = [fields(s, "HD_BANKS") for s in lines if s.startswith("HD_BANKS ")]
    require(banks == [{"count": count, "broken": 0, "workspace": 1925984}], "banks")
    records = [s.split()[1:] for s in lines if s.startswith("HD_FEC ")]
    require(len(records) == count, "missing FEC record")
    prev_guard = prev_seq = None
    walls = []
    packets = 0
    audio = []
    for i, row in enumerate(records):
        rec = dict(v.split("=") for v in row)
        require(int(rec["bank"]) == i and rec["closed"] == "1" and rec["steps"] == "286",
                "FEC closure or bank order")
        guard = int(rec["guard"])
        if prev_guard is not None:
            require(abs(guard - prev_guard - 512*2160) <= 24, "frame gap")
        prev_guard = guard
        wall = int(rec["wall"])
        stages = [int(rec[k]) for k in ("dispatch_us", "score_us", "trace_us", "transport_us")]
        require(min(stages) >= 0 and sum(stages) <= wall, "worker timing overlap")
        require(rec["transport"] == "0" and 0 < int(rec["transport_us"]) <= wall,
                "device transport error")
        require(64 <= int(rec["packets"]) <= 68, "device packet count")
        require(0 < wall < 512 * 2160e6 / 744187.5, "frame deadline")
        require(int(rec["before_stop"]) > 0 and int(rec["stack"]) > 0, "late or exhausted")
        walls.append(wall)
        if raw_dir:
            raw = (raw_dir / f"{path.stem.removeprefix('hd-live-')}.{i}.p1").read_bytes()
            require(zlib.crc32(raw) == int(rec["crc"], 16), "transfer CRC")
            programs = []
            seq, _, passed = inspect_frame(raw, boundaries=programs)
            require(passed == int(rec["packets"]), "host/device packet disagreement")
            audio.append((guard, programs))
            if prev_seq is not None:
                require(seq == [v ^ 1 for v in prev_seq], "PDU sequence")
            prev_seq = seq
            packets += passed
    if audio:
        verify_units(audio)
    print("history wait us", end["reserve_us"], "frame wall us", walls,
          "packet CRC passes", packets if raw_dir else "unchecked")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("log", type=Path)
    parser.add_argument("--raw-dir", type=Path)
    parser.add_argument("--control", action="store_true")
    args = parser.parse_args()
    check(args.log, args.raw_dir, args.control)
