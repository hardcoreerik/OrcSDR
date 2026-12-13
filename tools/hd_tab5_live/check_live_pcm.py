"""Private KRVM regression. No packet or PCM files written, no playback."""
import argparse
import hashlib
import json
import os
import re
import subprocess
import tempfile
import zlib
from pathlib import Path

import numpy as np
from verify import require
from verify_payload import inspect_frame, units

PROBE = "a75597361d2ff939bbb7b413a5ec9954cee69ef77db0f7997a4c0a7d57e9c05a"


def recover(log, folder):
    frames = []
    for line in log.read_text().splitlines():
        if not line.startswith("HD_FEC "):
            continue
        rec = dict(item.split("=") for item in line.split()[1:])
        require(int(rec["bank"]) == len(frames) and rec["closed"] == "1", "bank order")
        path = folder / f"{log.stem.removeprefix('hd-live-')}.{len(frames)}.p1"
        data = path.read_bytes()
        require(zlib.crc32(data) == int(rec["crc"], 16), "transfer CRC")
        programs = []
        inspect_frame(data, boundaries=programs)
        frames.append((int(rec["guard"]), programs))
    require(len(frames) == 2, "expected capture pair")
    services = {1: [], 2: []}
    for hd, _, packet in units(frames):
        services[hd].append(packet)
    return services


def measure(exe, packets):
    payload = b"".join(len(p).to_bytes(2, "little") + p for p in packets)
    opts = {"user": 65534, "group": 65534, "extra_groups": []} if os.getuid() == 0 else {}
    run = subprocess.run([exe], input=payload, capture_output=True, timeout=8, cwd="/", check=False,
                         env={"LC_ALL": "C"}, **opts)
    fields = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", run.stderr.decode("ascii"))}
    fields["rc"] = run.returncode
    fields["input"] = len(packets)
    if run.stdout and len(run.stdout) % 4 == 0:
        pcm = np.frombuffer(run.stdout, dtype="<i2").reshape(-1, 2).astype(float)
        fields["pairs"] = len(pcm)
        fields["rms"] = np.round(np.sqrt(np.mean(pcm**2, axis=0)), 2).tolist()
        fields["rail"] = int(np.count_nonzero((pcm == -32768) | (pcm == 32767)))
    return fields


def main(args):
    binary = args.probe.read_bytes()
    require(hashlib.sha256(binary).hexdigest() == PROBE, "unexpected local probe")
    report = {}
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "probe"
        exe.write_bytes(binary)
        exe.chmod(0o555)
        Path(tmp).chmod(0o711)
        for case in ("payload2", "stored1", "stored2", "piediag", "pie2"):
            streams = recover(args.logs / f"hd-live-{case}.log", args.raw)
            report[case] = {str(hd): measure(exe, data) for hd, data in streams.items()}
    with args.report.open("x") as f:
        json.dump({"probe": PROBE, "runs": report}, f, indent=2)
        f.write("\n")
    for name, channels in report.items():
        for hd, r in channels.items():
            require(r["rc"] == 0 and r["errors"] == 0 and r["live"] == 0
                    and r["input"] == r["packets"] and r["first"] == 2
                    and r["pairs"] == r["stereo"] == (r["input"] - r["first"] + 1)*2048
                    and min(r["rms"]) > 0, f"{name} HD{hd} failed, inspect metrics")
    print("PASS", len(report), "capture pairs, both programs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for key in ("probe", "logs", "raw", "report"):
        parser.add_argument(key, type=Path)
    main(parser.parse_args())
