"""Sensitivity analysis for the P4 bench. Simulated times, not a device trace."""

import json
from pathlib import Path
from statistics import mean

BASE = Path(__file__).resolve().parents[2] / "docs/research"
FRAME = 512 * 2160e6 / 744187.5


def load(case):
    rows = (BASE / f"hd-live-{case}.log").read_text().splitlines()
    obs = [tuple(map(int, s.split()[-3:-1])) for s in rows if s.startswith("HD_OBS ")]
    assert len(obs) == 128
    end = dict(f.split("=") for f in rows[-1].split()[1:] if "=" in f)
    fec = [
        int(dict(t.split("=") for t in s.split()[1:])["us"])
        for s in rows
        if s.startswith("HD_FEC ")
    ]
    return obs, end, fec


def simulate(obs, conversion, estimate_share, copy_share, extra=0):
    # Arrival at the first complete 16384-pair USB block containing the
    # last required FIR input. Eleven of 24 initial taps are zero history.
    producer = consumer = 0.0
    writable = [0.0] * (len(obs) * 32 + 32)
    waits = []
    blocks = 0
    for window, (timing, analysis) in enumerate(obs):
        for j in range(32):
            n = window * 32 + j
            pairs = ((n + 1) * 2160 - 1) * 40960 // 11907 + 13
            blocks = (pairs + 16383) // 16384
            arrival = blocks * 6400
            producer = max(producer, arrival)
            wait = max(0.0, writable[n] - producer)
            waits.append(wait)
            producer += wait + conversion + extra
            consumer = max(consumer, producer) + timing * (1 - estimate_share) / 32
        consumer += timing * estimate_share
        # 37 FFTs release 32 old slots, after copying each FFT input.
        # Only the first window lacks the full 38-symbol history.
        if window:
            for k in range(32):
                writable[(window + 1) * 32 + k] = (
                    consumer + analysis * (k + copy_share) / 37
                )
        consumer += analysis
    assert blocks == 1858 and len(waits) == 4096
    # Largest sliding span of 512 output symbols, allowing unaligned frames.
    span = sum(waits[:512])
    peak = span
    for i in range(512, len(waits)):
        span += waits[i] - waits[i - 512]
        peak = max(peak, span)
    return sum(v > 0 for v in waits), peak


def main():
    trials = [load(case) for case in ("piediag", "pie2")]
    conversion = mean(int(end["convert"]) / 4096 for _, end, _ in trials)
    fec = max(t for _, _, values in trials for t in values)
    obs, failed, _ = load("concurrentB")
    assert failed["stalled"] == "1"
    margin = FRAME - conversion * 512 - fec
    models = []
    for estimate in (0, 0.025, 0.05, 0.10, 0.20):
        for copy in (0, 0.125, 0.25, 0.5, 1):
            predicted = [
                simulate(o, int(e["convert"]) / 4096, estimate, copy)[0]
                for o, e, _ in trials
            ]
            waits, peak = simulate(obs, conversion, estimate, copy)
            models.append(
                {
                    "estimate_share": estimate,
                    "copy_share": copy,
                    "predicted_control_waits": predicted,
                    "modeled_waits": waits,
                    "peak_wait_us": round(peak),
                }
            )
    actual = [int(e["waits"]) for _, e, _ in trials]
    best = min(
        models,
        key=lambda m: sum(
            abs(p - a)
            for p, a in zip(m["predicted_control_waits"], actual, strict=True)
        ),
    )
    matched = [m for m in models if m["predicted_control_waits"] == actual]
    assert matched
    sensitivity = []
    for extra in (0, 100, 200, 300, 400, 500, 600):
        costs = [
            simulate(obs, conversion, m["estimate_share"], m["copy_share"], extra)[1]
            for m in matched
        ]
        slack = margin - max(costs) - extra * 512
        sensitivity.append(
            {
                "unmeasured_us_per_symbol": extra,
                "remaining_us": round(slack),
                "fec_slowdown_pct_to_exhaust": round(100 * slack / fec, 1),
            }
        )
    print(
        "matched",
        len(matched),
        "worst wait",
        max(m["peak_wait_us"] for m in matched),
        "remaining us",
        [m["remaining_us"] for m in sensitivity],
    )
    result = {
        "observed_control_waits": actual,
        "frame_us": round(FRAME),
        "sensitivity": sensitivity,
        "conversion_per_frame_us": round(512 * conversion),
        "max_isolated_fec_us": fec,
        "unassigned_us": round(margin),
        "models": models,
    }
    print(
        actual,
        best,
        "margin us",
        round(margin),
        "worst grid us",
        max(m["peak_wait_us"] for m in models),
    )
    (BASE / "hd-schedule-model.json").write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    main()
