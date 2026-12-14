"""Cross-check the C++ transport index and failure paths using private banks."""
import subprocess
import sys
import zlib
from pathlib import Path

from verify import require
from verify_payload import inspect_frame, split_pci


def reference(raw):
    programs = []
    _, streams, _ = inspect_frame(raw, boundaries=programs)
    _, data = split_pci(raw)
    digest = 2166136261
    for byte in data:
        digest = ((digest ^ byte) * 16777619) & 0xFFFFFFFF
    fields = ["ok", digest, len(data) - 219, len(programs)]
    base = 0
    for p, wire in zip(programs, streams, strict=True):
        pos = base + 1 + data[base+13]
        fields.extend([p.service, p.pdu, p.first_full, len(p.packets), base, pos - len(wire), pos])
        for piece in p.packets:
            pos += len(piece) + 1
            fields.append(pos)
        base = pos
    return " ".join(map(str, fields))


def cases(logs, raw_dir):
    for case in ("payload2", "payload3", "stored1", "stored2", "piediag", "pie2"):
        lines = (logs / f"hd-live-{case}.log").read_text().splitlines()
        fec = [dict(x.split("=") for x in s.split()[1:]) for s in lines if s.startswith("HD_FEC ")]
        require(len(fec) == 2, "bank count")
        for i, rec in enumerate(fec):
            raw = (raw_dir / f"{case}.{i}.p1").read_bytes()
            require(zlib.crc32(raw) == int(rec["crc"], 16), "capture CRC")
            yield raw, reference(raw)
            for offset, bit, code in ((14522, 128, 2), (8, 1, 3), (12121, 1, 3),
                                      (222, 4, 6), (17500, 1, 6)):
                changed = bytearray(raw)
                changed[offset] ^= bit
                # A one-byte header error is within RS(96,88) correction.
                yield changed, reference(raw) if code == 3 else f"reject {code}"


def check(binary, logs, raw_dir):
    samples = list(cases(logs, raw_dir))
    output = subprocess.check_output([binary], input=b"".join(r for r, _ in samples), timeout=15)
    rows = output.decode("ascii").splitlines()
    for i, (actual, (_, expected)) in enumerate(zip(rows, samples, strict=True)):
        require(actual == expected, f"transport mismatch at test {i}")
    print(len(rows), "checks passed,", sum(r.startswith("ok ") for r in rows), "intact banks")


if __name__ == "__main__":
    check(*map(Path, sys.argv[1:]))
