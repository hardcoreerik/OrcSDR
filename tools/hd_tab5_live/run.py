"""Run one bounded receive-only test on the temporary HD bench."""
import argparse
import time
import zlib
from pathlib import Path

import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True)
parser.add_argument("frequency", choices=["91900000", "96100000"])
parser.add_argument("output", type=Path)
args = parser.parse_args()
dev = serial.Serial(None, 115200, timeout=0.25, write_timeout=2)
dev.dtr = dev.rts = False
dev.port = args.port
with dev, args.output.open("x") as out:
    chunks = {}
    records = {}
    pending = bytearray()

    def read_until(tags, timeout):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            while b"\n" not in pending and time.monotonic() < end:
                pending.extend(dev.read(max(1, dev.in_waiting)))
                if len(pending) > 65536:
                    raise RuntimeError("unframed serial data")
            if b"\n" not in pending:
                break
            pos = pending.index(10)
            line = pending[:pos].decode("ascii", "replace").strip()
            del pending[:pos+1]
            if not line.startswith("HD_"):
                continue
            if line.startswith("HD_DATA "):
                _, bank, off, data = line.split()
                frame = chunks.setdefault(bank, bytearray())
                if len(frame) != int(off) or len(frame) + len(data)//2 > 18272:
                    raise RuntimeError("payload sequence")
                if len(data) % 2 or len(data) > 256:
                    raise RuntimeError(f"incomplete hex at {off} length={len(data)}")
                frame.extend(bytes.fromhex(data))
                continue
            if line.startswith("HD_FEC "):
                rec = dict(x.split("=") for x in line.split()[1:])
                if rec["closed"] == "1":
                    records[rec["bank"]] = int(rec["crc"], 16)
            print(line, file=out, flush=True)
            if not line.startswith(("HD_OBS ", "HD_SIS ", "HD_DIR ")) or line.startswith(("HD_OBS 1 ", "HD_SIS 8 ", "HD_DIR 56 ")):
                print(line, flush=True)
            if line.startswith("HD_FAIL"):
                raise RuntimeError(line)
            if line.startswith(tags):
                return line
        raise TimeoutError(tags)

    dev.write(b"HD STATUS\n")
    if "profile=4 core=0 " not in read_until("HD_STATUS ", 4):
        raise RuntimeError("receiver unavailable")
    dev.write(f"HD TEST {args.frequency}\n".encode())
    end = read_until("HD_END ", 40)
    if set(records) != set(chunks):
        raise RuntimeError("missing bank")
    for bank, crc in records.items():
        frame = chunks[bank]
        if bank not in ("0", "1", "2", "3") or len(frame) != 18272 or zlib.crc32(frame) != crc:
            raise RuntimeError("invalid frame")
        with args.output.with_suffix(f".{bank}.p1").open("xb") as f:
            f.write(frame)
    stats = dict(field.split("=") for field in end.split()[1:])
    if stats["hz"] != args.frequency or stats["reports"] != "128" or any(
        int(stats[key]) for key in ("overruns", "drops", "short", "lost", "bad", "metrics", "stop")
    ):
        raise RuntimeError("incomplete or discontinuous stream")
