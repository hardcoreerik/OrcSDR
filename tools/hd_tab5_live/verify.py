"""Check recorded lock decisions, stream continuity counters and DSP costs."""
import argparse
from pathlib import Path
from statistics import mean


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fields(line, name):
    tag, *items = line.split()
    require(tag == name, line)
    return {k: int(v) for k, v in (s.split("=") for s in items)}


def verify(path, positive):
    extra = ("HD_SIS ", "HD_DIR ", "HD_FEC ", "HD_BANKS ")
    lines = [s for s in path.read_text().splitlines() if not s.startswith(extra)]
    require(len(lines) == 131, "missing records")
    dev = fields(lines[0], "HD_STATUS")
    start = fields(lines[1], "HD_START")
    end = fields(lines[-1], "HD_END")
    require(dev["profile"] == 4 and dev["core"] == 0, "wrong platform")
    require(start["hz"] == end["hz"] == (91900000 if positive else 96100000), "wrong station")
    require(start["gain_rc"] == 0, "gain error")
    require(end["blocks"] == 1858 and end["symbols"] == 4096 and end["reports"] == 128,
            "incomplete stream")
    for key in ("overruns", "drops", "short", "lost", "bad", "clips", "metrics", "stop"):
        require(end[key] == 0, key)
    require(end["iq_peak"] < 8 and end["queue"] < 32, "queue filled")
    prev = None
    locks, costs, scores, stack = [], [], [], []
    for i, line in enumerate(lines[2:-1], 1):
        tag, seq, phase, strength, prom, num, epoch, hz, score, locked, timing, fft, hwm = line.split()
        require(tag == "HD_OBS" and int(seq) == i, "out-of-order report")
        require(0 <= int(phase) < 2160, "timing offset")
        obs = None
        if int(num) >= 0:
            require(int(num) < 16 and 0 <= int(epoch) < 16 * 69120, "block range")
            require(float(strength) >= 0.12 and float(prom) >= 3 and float(score) >= 0.72,
                    "weak observation")
            obs = int(num), int(epoch), float(hz)
            scores.append(float(score))
        match = False
        if prev and obs:
            dt = abs(prev[1] - obs[1])
            match = (obs[0] == (prev[0] + 1) % 16 and min(dt, 16 * 69120 - dt) <= 24
                     and abs(prev[2] - obs[2]) <= 30)
        require(int(locked) == int(match), f"inconsistent lock {i}")
        prev = obs
        locks.append(match)
        costs.append(int(timing) + int(fft))
        stack.append(int(hwm))
    require(sum(locks) == end["locks"], "lock count")
    require(locks == [False, False] + [positive] * 126, "unexpected lock pattern")
    window = 69120e6 / 744187.5
    print(path.name, "locks", sum(locks), "observations", len(scores),
          "min_score", min(scores, default=None), "convert_pct", round(100*end["convert"]/(128*window), 2),
          "sync_pct", round(100*mean(costs)/window, 2), "sync_max_us", max(costs),
          "stack_min", min(stack))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("folder", type=Path)
    args = p.parse_args()
    for case in ("krvm1", "control1", "krvm2"):
        verify(args.folder / f"hd-live-{case}.log", case.startswith("krvm"))
