"""Pipe private assembled units to the pre-existing Linux codec probe."""
import json
import subprocess
import sys
from pathlib import Path

from check_live_pcm import measure, recover, require
from check_text import messages


def run(binary, logs, raw, probe, out):
    prior = json.loads((logs / "hd-live-pcm.json").read_text())["runs"]
    results = {}
    for name, reference in prior.items():
        signals = recover(logs / f"hd-live-{name}.log", raw)
        banks = [(raw / f"{name}.{i}.p1").read_bytes() for i in range(2)]
        pair = b"".join(banks)
        expected_text = messages(name, banks)
        for hd, expected in signals.items():
            r = subprocess.run([binary, str(hd)], input=pair, capture_output=True,
                               timeout=8, check=True)
            *text, counters = r.stderr.decode("ascii").splitlines()
            require(sorted(text, key=lambda row: row[0]) == expected_text, "metadata mismatch")
            first, second, size, state = map(int, counters.split())
            require(first+second == len(r.stdout), "byte accounting")
            pos = 0
            units = []
            while pos < len(r.stdout):
                n = int.from_bytes(r.stdout[pos:pos+2], "little")
                require(0 < n <= 1024 and pos+n+2 <= len(r.stdout), "length")
                units.append(r.stdout[pos+2:pos+2+n])
                pos += n+2
            require(units == expected, "reassembled bytes")
            stats = measure(probe, units)
            for k in ("rc", "errors", "input", "pairs", "rms", "rail", "live"):
                require(stats[k] == reference[str(hd)][k], f"PCM mismatch {k}")
            results[f"{name}-{hd}"] = {"first": first, "second": second,
                                       "state": size, "pairs": stats["pairs"],
                                       "receiver_bytes": state, "messages": len(text)}
    with out.open("x") as fp:
        json.dump(results, fp, indent=2)
        fp.write("\n")
    for hd in (1, 2):
        rows = [v for k, v in results.items() if k.endswith(f"-{hd}")]
        print(hd, "max burst", max(max(r["first"], r["second"]) for r in rows),
              "two bursts", max(r["first"]+r["second"] for r in rows),
              "pairs", sum(r["pairs"] for r in rows))


if __name__ == "__main__":
    import hashlib
    import tempfile

    from check_live_pcm import PROBE

    binary, logs, raw, source, out = map(Path, sys.argv[1:])
    with tempfile.TemporaryDirectory() as d:
        probe = Path(d) / "probe"
        image = source.read_bytes()
        require(hashlib.sha256(image).hexdigest() == PROBE, "unexpected codec binary")
        probe.write_bytes(image)
        probe.chmod(0o555)
        Path(d).chmod(0o711)
        run(binary, logs, raw, probe, out)
