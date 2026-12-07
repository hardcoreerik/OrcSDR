#!/usr/bin/env python3
"""Digital Voice sweep judgements on recorded IQ (SigMF cu8, wider than 240 kS/s). Prints energy statistics only.

Each 34 ms block is cut into 240 kS/s windows in the frequency domain, so levels keep the recording's own scale. This is
NOT the device's 240 kS/s chain: no 240 kS/s filter roll-off, no DC spike at the window centre, AGC as recorded.

  level_milli  what the sweep's quiet rule would read for a 12.5 kHz channel (production channelizer noise bandwidth,
               12.2 kHz, measured in dv_window_tests)
  margin       dB over the 25th percentile of the channels in the same 240 kS/s window (the sensing prototype's rule)
  rule         the range-sweep quiet rule re-stated here, three ways: the original whole-number floor, the same with the
               rounding fix, and the floor-relative rule now in dv_rf_quiet.hpp (level x1000000, 6 dB over a learned floor)

usage: dv_scan_realiq.py CAPTURE.sigmf-data [...]
"""
import json
import sys

import numpy as np

M, USE, FFT = 8400, 8192, 1024
RATE240, STEP, ENBW = 240000, 12500, 12200.0


def load(path):
    meta = json.load(open(path.replace(".sigmf-data", ".sigmf-meta"), encoding="utf-8"))
    rate = int(meta["global"]["core:sample_rate"])
    centre = int(meta["captures"][0]["core:frequency"])
    raw = np.fromfile(path, np.uint8)
    iq = (raw[0::2].astype(np.float32) - 127.5) + 1j * (raw[1::2].astype(np.float32) - 127.5)
    return iq, rate, centre


def analyse(path, max_blocks=120):
    iq, rate, centre = load(path)
    n_in = M * rate // RATE240
    assert n_in * RATE240 == M * rate, "rate does not divide"
    reach = int(0.4 * rate)
    first = -(reach // STEP) * STEP
    offs = np.array([o for o in range(first, reach + 1, STEP) if abs(o) >= 30000])
    blocks = min(max_blocks, len(iq) // n_in)
    if blocks == 0:
        raise ValueError(f"{path}: capture too short ({len(iq)} samples < {n_in} required for one block)")
    stride = (len(iq) // n_in) // blocks
    level = np.zeros((blocks, len(offs)))
    margin = np.full((blocks, len(offs)), np.nan)
    win = np.hanning(FFT)
    freqs = np.fft.fftfreq(n_in, 1.0 / rate)
    bin240 = np.fft.fftshift(np.fft.fftfreq(FFT, 1.0 / RATE240))
    half = ENBW / 2.0
    spans = [(np.searchsorted(np.sort(freqs), o - half), np.searchsorted(np.sort(freqs), o + half)) for o in offs]
    for b in range(blocks):
        x = iq[b * stride * n_in:(b * stride + 1) * n_in]
        spec = np.fft.fft(x)
        power = np.fft.fftshift(np.abs(spec) ** 2) / (n_in * n_in)
        level[b] = [1000.0 * np.sqrt(power[lo:hi].sum()) / 127.5 for lo, hi in spans]
        # 240 kS/s windows side by side; each channel is judged in the window whose usable part holds it
        for wc in range(-reach + 100000, reach, 170000):
            idx = [i for i, o in enumerate(offs) if 12500 <= abs(o - wc) <= 100000 and np.isnan(margin[b, i])]
            if len(idx) < 6:
                continue
            k = int(round(wc * n_in / rate))
            sub = np.concatenate([spec[(k + np.arange(0, M // 2)) % n_in], spec[(k + np.arange(-M // 2, 0)) % n_in]])
            y = np.fft.ifft(sub)[:USE] * (M / n_in)
            p = np.zeros(FFT)
            for f in range(USE // FFT):
                p += np.abs(np.fft.fftshift(np.fft.fft(y[f * FFT:(f + 1) * FFT] * win))) ** 2
            mid = wc  # exact centre after rounding to a bin
            db = np.array([10 * np.log10(p[np.abs(bin240 - (offs[i] - mid)) <= STEP / 2].mean() + 1e-12) for i in idx])
            floor = np.sort(db)[len(db) // 4]
            margin[b, idx] = db - floor
    return centre, rate, offs, level, margin


def sweep_rule(level, offs, centre, fixed):
    """The earlier absolute rules. One channel per block, in plan order; returns (block, channel, quiet) per visit."""
    floor, floor_q, floor_hz = 14, 14 * 16, 0
    out = []
    blocks, n = level.shape
    for visit in range(max(blocks * 4, n * 4)):
        i, b = visit % n, visit % blocks
        lv, hz = int(level[b, i]), centre + int(offs[i])
        if lv == 0:
            out.append((b, i, False))
            continue
        if floor_hz == 0 or abs(hz - floor_hz) > 10000000:
            floor, floor_q, floor_hz = 12, 12 * 16, hz
        if lv < 35:
            if fixed:
                floor_q = max(floor_q - floor_q // 16 + lv, 6 * 16)
            else:
                floor = max((floor * 15 + lv) // 16, 6)
            floor_hz = hz
        out.append((b, i, lv <= (floor_q // 16 if fixed else floor) + 3))
    return out


def relative_rule(level, offs, centre, ratio=2.0, warmup=4):
    """dv_rf_quiet.hpp's range-sweep rule, every visit idle (nothing here ever raises a decoder candidate)."""
    floor, floor_hz, seen = 0.0, 0, 0
    out = []
    blocks, n = level.shape
    for visit in range(max(blocks * 4, n * 4)):
        i, b = visit % n, visit % blocks
        lv, hz = float(int(level[b, i] * 1000.0)), centre + int(offs[i])
        if lv == 0:
            out.append((b, i, False))
            continue
        if floor_hz == 0 or abs(hz - floor_hz) > 10000000:
            floor, seen = 0.0, 0
        floor_hz = hz
        seen += 1
        if floor == 0.0 or (seen <= warmup and lv < floor):
            floor = lv
        elif seen > warmup:
            floor += (lv - floor) / 4.0 if lv < floor else min(lv - floor, floor / 64.0)
        out.append((b, i, seen > warmup and lv <= floor * ratio))
    return out


def monitor_rule(level, channels):
    """dv_rf_quiet.hpp's MONITOR rule over a stored list of channel indices, every visit idle."""
    floor_q, out, n = 18 * 16, [], len(channels)
    blocks = level.shape[0]
    for visit in range(max(blocks * 4, n * 20)):
        i, b = channels[visit % n], (visit // n * 7 + visit % n) % blocks
        lv = int(level[b, i])
        if lv == 0:
            out.append((b, i, False))
            continue
        if lv < 60:
            floor_q = max(floor_q - floor_q // 16 + lv, 8 * 16)
        out.append((b, i, lv <= floor_q // 16 + 6))
    return out


def main(paths):
    for path in paths:
        centre, rate, offs, level, margin = analyse(path)
        quiet = (np.nan_to_num(np.nanpercentile(margin, 95, axis=0), nan=99) < 4.0)
        noise = level[:, quiet] if quiet.any() else level
        # Busy is judged from channel power alone, so it favours neither rule: median 10 dB or more over the quiet level.
        busy = 20 * np.log10(np.median(level, axis=0) / np.median(noise) + 1e-12) >= 10.0
        print(f"{path.split('/')[-1][4:]}: channels={len(offs)} quiet={int(quiet.sum())} busy={int(busy.sum())} blocks={level.shape[0]}")
        print("  level_milli of quiet channels p10/p50/p90 = %.0f/%.0f/%.0f" % tuple(np.percentile(noise, [10, 50, 90])))
        # False alarms of the window rule on channels that are quiet by the long record (selection uses the same data: a
        # lower bound), and on all channels that are not persistently busy.
        rest = ~busy
        for m in (5.0, 7.0):
            q = margin[:, quiet]
            q = q[~np.isnan(q)]
            r = margin[:, rest]
            r = r[~np.isnan(r)]
            b = margin[:, busy]
            b = b[~np.isnan(b)]
            print("  window rule %.0f dB: quiet flagged %.2f%%  not-busy flagged %.2f%%  busy found %s" % (
                m, 100 * np.mean(q >= m) if q.size else float("nan"), 100 * np.mean(r >= m),
                "%.1f%%" % (100 * np.mean(b >= m)) if b.size else "n/a"))
        rules = (("whole-number floor", sweep_rule(level, offs, centre, False)),
                 ("with rounding fix", sweep_rule(level, offs, centre, True)),
                 ("floor-relative", relative_rule(level, offs, centre)))
        for name, v in rules:
            qv = [x[2] for x in v if quiet[x[1]]]
            bv = [x[2] for x in v if busy[x[1]]]
            print("  %-18s: quiet channels skipped %s  busy channels skipped %s" % (
                name, "%.1f%%" % (100 * np.mean(qv)) if qv else "n/a", "%.1f%%" % (100 * np.mean(bv)) if bv else "n/a"))
        judged = ~np.isnan(margin).any(axis=0)       # channels the window cut actually covers; others compare nothing
        lists = list(np.flatnonzero(busy & judged))
        if lists:
            silent = list(np.flatnonzero(quiet & judged))
            mixed = lists + silent[::max(1, len(silent) // len(lists))][:len(lists)]
            for label, chosen in (("busy channels only", lists), ("half quiet", mixed)):
                v = monitor_rule(level, chosen)
                own = [not (margin[b, i] >= 5.0) for b, i, _ in v if busy[i]]
                print("  MONITOR list, %-18s: busy skipped by the present rule %.1f%%, by a 5 dB window rule %.1f%%" % (
                    label, 100 * np.mean([x[2] for x in v if busy[x[1]]]), 100 * np.mean(own)))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
