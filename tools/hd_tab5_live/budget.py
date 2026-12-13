"""Summarize archived positive runs. Timed stages are not task CPU counters."""

import json
from pathlib import Path
from statistics import mean

from verify import fields, require

WINDOW = 69120e6 / 744187.5
PERIOD = WINDOW * 16


def summarize(path):
    lines = path.read_text().splitlines()
    start = fields(lines[1], "HD_START")
    end = fields(lines[-1], "HD_END")
    require(start["hz"] == end["hz"] == 91900000 and end["symbols"] == 4096, "capture")
    require(
        all(end[k] == 0 for k in ("drops", "overruns", "lost", "bad", "stop")), "loss"
    )
    windows = [s.split() for s in lines if s.startswith("HD_OBS ")]
    require(len(windows) == end["reports"] == 128, "windows")
    jobs = [
        dict(t.split("=") for t in s.split()[1:])
        for s in lines
        if s.startswith("HD_FEC ")
    ]
    active = windows[1:]
    converter = end["convert"] / end["symbols"]
    c0 = 512 * converter
    result = {}
    if jobs:
        require(len(jobs) == 2 and all(j["closed"] == "1" for j in jobs), "banks")
        first, last = [int(j["guard"]) for j in jobs]
        require(abs(last - first - 512 * 2160) <= 24, "gap")
        active = [s for s in windows if first - 473 * 2160 <= int(s[1]) * 69120 <= last]
        costs = [int(j["us"]) for j in jobs]
        reverse = mean(int(j["reverse"]) for j in jobs)
        require(
            all(int(j["forward"]) + int(j["reverse"]) == int(j["us"]) for j in jobs),
            "stage mismatch",
        )
        c0 += mean(costs)
        result.update(
            fec_mean_us=mean(costs),
            fec_max_us=max(costs),
            fec_step_peak_us=max(int(j["peak"]) for j in jobs),
            fec_budget_before_other_work_us=round(0.8 * PERIOD - 512 * converter),
            fec_estimate_pct=round(100 * mean(costs) / PERIOD, 3),
        )
    analysis = [int(s[10]) + int(s[11]) for s in active]
    if jobs:
        result.update(
            split_core0_pct=round(100 * (c0 - reverse) / PERIOD, 3),
            split_core1_pct=round(100 * (mean(analysis) * 16 + reverse) / PERIOD, 3),
            split_core0_remaining_us=round(0.8 * PERIOD - c0 + reverse),
            split_core1_remaining_us=round(
                0.8 * PERIOD - mean(analysis) * 16 - reverse
            ),
        )
    require(len(analysis) >= 30, "insufficient interior windows")
    result.update(
        conversion_mean_us=round(converter, 2),
        conversion_max_us=end["peak"],
        conversion_pct=round(100 * converter * 512 / PERIOD, 3),
        core0_stage_sum_pct=round(100 * c0 / PERIOD, 3),
        core0_remaining_to_80_us=round(0.8 * PERIOD - c0),
        analysis_windows=len(active),
        analysis_mean_us=round(mean(analysis), 2),
        analysis_max_us=max(analysis),
        analysis_pct=round(100 * mean(analysis) / WINDOW, 3),
        analysis_peak_pct=round(100 * max(analysis) / WINDOW, 3),
        core1_remaining_to_80_us=round((0.8 * WINDOW - mean(analysis)) * 16),
        producer_stack_min=end["stack"],
        consumer_stack_min=min(int(s[-1]) for s in windows),
        start_free_psram=start["psram"],
        start_largest_dma=start["dma"],
        stream_pairs_per_s=end["sps"],
        locked=end["locks"],
        reports=end["reports"],
        overruns=end["overruns"],
        drops=end["drops"],
    )
    return result


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2] / "docs/research"
    names = ("krvm1", "krvm2", "sis1", "sis2", "piediag", "pie2")
    table = {name: summarize(root / f"hd-live-{name}.log") for name in names}
    for name, r in table.items():
        print(
            name,
            r["core0_stage_sum_pct"],
            r["analysis_pct"],
            r["core0_remaining_to_80_us"],
        )
    (root / "hd-stage-budget.json").write_text(json.dumps(table, indent=2) + "\n")
