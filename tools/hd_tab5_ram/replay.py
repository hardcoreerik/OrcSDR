"""Send captured or native-rate IQ only after the RAM bench identifies itself."""
import argparse
import hashlib
import json
import time
import zlib
from pathlib import Path

import serial


def replay(port, folder, cu8=False):
    if cu8:
        meta = json.loads((folder / "capture.json").read_text())
        raw = (folder / "iq.cu8").read_bytes()
        if hashlib.sha256(raw).hexdigest() != meta["sha256"] or len(raw) != meta["rate"] * 2:
            raise ValueError("invalid tuner input")
        reference = (folder / "rate.cs16").read_bytes()
        if len(reference) != 320 * 8640:
            raise ValueError("wrong converter reference length")
        mode, advance = {2560000: (b"U", 40960), 2400000: (b"V", 38400)}[meta["rate"]]
    else:
        mode = b"R"
        raw = (folder / "native.cs16").read_bytes()
        meta = json.loads((folder / "manifest.json").read_text())
        if hashlib.sha256(raw).hexdigest() != meta["native_sha256"] or len(raw) < 320 * 8640:
            raise ValueError("invalid native input")
    port.write(mode)
    ready = port.readline()
    if not ready.startswith(b"HD_READY "):
        raise RuntimeError(ready[:100])
    print(folder, ready.decode().strip(), flush=True)
    begin = 0
    for i in range(320):
        end = (i+1)*8640
        if cu8:
            end = 2 * ((((i+1)*2160-1)*advance)//11907 + 13)
        block = raw[begin:end]
        begin = end
        port.write(b"S" + block)
        row = port.readline().decode("ascii").split()
        tag = "HD_ROW" if i % 32 == 31 else "HD_ACK"
        if row[:2] != [tag, f"{zlib.crc32(block):08x}"]:
            raise RuntimeError((i, row[:3]))
        if cu8:
            expected = reference[i*8640:(i+1)*8640]
            if row[-4] != f"{zlib.crc32(expected):08x}" or row[-1] != "0":
                raise RuntimeError((i, "converter mismatch", row))
        if tag == "HD_ROW":
            print(" ".join(row), flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--stress", action="store_true")
    p.add_argument("--cu8", action="store_true")
    p.add_argument("--port", required=True)
    p.add_argument("folders", type=Path, nargs="+")
    args = p.parse_args()
    dev = serial.Serial(None, 921600, timeout=1, write_timeout=4)
    dev.dtr = dev.rts = False
    dev.port = args.port
    with dev:
        dev.reset_input_buffer()
        for _ in range(5):
            dev.write(b"R")
            response = dev.readline()
            if response.startswith(b"HD_READY "):
                break
            print(response[:120])
            time.sleep(0.2)
        else:
            raise RuntimeError("bench not running")
        try:
            for folder in args.folders:
                replay(dev, folder, args.cu8)
            if args.stress:
                dev.timeout = 6
                dev.write(b"T")
                result = dev.readline().decode("ascii").strip()
                print(result, flush=True)
                if not result.startswith("HD_LOAD "):
                    raise RuntimeError("missing load report")
                fields = dict(item.split("=") for item in result.split()[1:])
                if any(fields[k] != "0" for k in ("producer", "errors", "late")) or fields["windows"] != "24":
                    raise RuntimeError("pipeline check failed")
        finally:
            dev.write(b"X")
            dev.flush()
