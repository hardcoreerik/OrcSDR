#!/usr/bin/env python3
"""Conducted POCSAG bench: Pluto TX1 -> cable -> attenuator -> the Tab5's RTL dongle, across areas, channels and modes.

Builds POCSAG transmissions with the independent encoder in tools/pocsag_golden_vectors.py (written from ITU-R M.584-2),
transmits them from the Pluto through OrcAnomaly's safety-checked `Pluto` class, and scores what the Tab5 decoded
(`RTL_POCSAG MESSAGES` over its authenticated serial link) against what was sent. Page text carries the case id, so a
page from one case is never counted for another. After every case it can photograph the Tab5's POCSAG screens.

Two tiers, over the channels in tools/pocsag_bench_profiles.py (each with its source):
  sweep  every channel of every selected area: one case (1200 bit/s alphanumeric), to prove the receiver tunes,
         decodes and reports on that frequency;
  edges  the first, middle and last channel of each area: the full mode matrix (512/1200/2400 bit/s, both polarities,
         numeric, function 1, two pages, a long page, a 6 kHz carrier offset, a neighbour channel 25 kHz away).

Safe by default: without --go nothing is transmitted and the board is not touched; the plan, the time it will take and
the estimated level at the dongle are printed. With --go it refuses unless the physical pad is stated and the level at
the dongle is no higher than -45 dBm.

    python tools/pluto_pocsag_bench.py --pad-db 30 --atten-db 50                       # dry run
    python tools/pluto_pocsag_bench.py --pad-db 30 --atten-db 50 --regions us-vhf --go

The Pluto's PA is about +23.8 dBm (measured at 145.5 MHz): level at the dongle = 23.8 - atten - pad - backoff. Re-check what is between TX1 and the receiver
before every --go; never put an antenna on a TX port. The signal is placed 100 kHz above the Pluto's LO so the LO leakage
is not on the channel.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pocsag_bench_profiles as prof  # noqa: E402
import pocsag_golden_vectors as enc  # noqa: E402

PA_DBM = 23.8           # tinySA-measured at 145.5 MHz on 2026-10-13 (the old +19 label read 4.8 dB low); not yet measured at 433.92 MHz
MAX_DONGLE_DBM = -45.0
DEV_HZ = 4500.0
FS = 2_400_000
FULL_SCALE = 0.6        # of the +-32767 DAC range
BACKOFF_DB = 0.0        # extra digital level reduction (--backoff-db): lowers the level below what the Pluto's attenuator reaches
LO_OFFSET_HZ = 100_000  # the signal sits this far above the Pluto LO
PLUTO_MIN_HZ = 72e6     # the AD9361 tunes from about 70 MHz


def bits_for(pages):
    """pages: [(capcode, function, kind, text)] -> the transmission's bits, preamble included."""
    spec = []
    for capcode, function, kind, text in pages:
        words = enc.numeric_payload(text) if kind == "numeric" else enc.alpha_payload(text)
        spec.append((capcode, function, words))
    words = enc.stream(spec)
    if len(words) >= 34 and words[-18] == enc.IDLE:   # the message batch already ends in an idle word: drop the extra idle batch
        words = words[:-17]
    out = [bool(i & 1 == 0) for i in range(576)]      # preamble 1010...
    for w in words:
        out += [bool((w >> k) & 1) for k in range(31, -1, -1)]
    return out


def fsk(bits, baud, one_is_up, offset_hz=0.0, amp=1.0):
    sps = FS / baud
    n = int(len(bits) * sps)
    idx = np.minimum((np.arange(n) / sps).astype(int), len(bits) - 1)
    b = np.array(bits, dtype=bool)[idx]
    sign = np.where(b, 1.0 if one_is_up else -1.0, -1.0 if one_is_up else 1.0)
    phase = np.cumsum(2 * np.pi * (offset_hz + DEV_HZ * sign) / FS)
    return amp * np.exp(1j * phase)


def build_case(case):
    """-> (int16 interleaved IQ for one period, period seconds)."""
    bits = bits_for(case["pages"])
    base = LO_OFFSET_HZ + case.get("offset_hz", 0.0)
    x = fsk(bits, case["baud"], case["one_is_up"], base)
    if case.get("neighbour_db") is not None:   # a second paging channel 25 kHz away, random data, opposite polarity
        rng = np.random.default_rng(7)
        nb = [bool(v) for v in rng.integers(0, 2, len(bits))]
        x = x + fsk(nb, case["baud"], not case["one_is_up"], LO_OFFSET_HZ + case.get("neighbour_hz", 25000.0),
                    10 ** (case["neighbour_db"] / 20.0))
    x = x / np.abs(x).max() * FULL_SCALE * 10 ** (-BACKOFF_DB / 20.0) * 32767.0
    lead, tail = int(0.2 * FS), int(0.3 * FS)
    iq = np.zeros(lead + len(x) + tail, dtype=complex)
    iq[lead:lead + len(x)] = x
    out = np.empty(len(iq) * 2, dtype=np.int16)
    out[0::2] = np.round(iq.real)
    out[1::2] = np.round(iq.imag)
    return out, len(iq) / FS


# name -> (baud, one_is_up, pages [(capcode, function, kind, text)], extras)
def mode_matrix():
    m = {}
    for baud in (1200, 512, 2400):
        for up in (True, False):
            m[f"A{baud}{'u' if up else 'd'}"] = (baud, up, [(1234563, 3, "alpha", "ALPHA PAGE 0123456789")], {})
    m["NUM"] = (1200, True, [(1234563, 0, "numeric", "5551234")], {})
    m["FN1"] = (1200, True, [(1234563, 1, "alpha", "FUNCTION ONE TEXT")], {})
    m["TWO"] = (1200, True, [(1000 * 8 + 1, 3, "alpha", "FIRST PAGE"), (2000 * 8 + 2, 3, "alpha", "SECOND PAGE")], {})
    m["LONG"] = (1200, True, [(1234563, 3, "alpha", "L" * 60)], {})
    m["OFF6"] = (1200, True, [(1234563, 3, "alpha", "OFFSET SIX KHZ")], dict(offset_hz=6000.0))
    m["NB25"] = (1200, True, [(1234563, 3, "alpha", "NEIGHBOUR PLUS SIX DB")], dict(neighbour_db=6.0))
    return m


def make_plan(regions, tiers, include_unverified):
    """-> (cases, notes). One case = one frequency and one mode."""
    cases, notes, modes = [], [], mode_matrix()
    counter = 0
    for region in regions:
        p = prof.PROFILES[region]
        if not p["verified"] and not include_unverified:
            notes.append(f"{region}: skipped (unverified source; add --include-unverified)")
            continue
        freqs = p["freqs_hz"]
        if not p["pluto_ok"]:
            notes.append(f"{region}: {len(freqs)} channels below the Pluto's range, not transmitted")
            continue
        edge_idx = sorted({0, len(freqs) // 2, len(freqs) - 1})
        for i, f in enumerate(freqs):
            wanted = []
            if "sweep" in tiers:
                wanted.append("A1200u")
            if "edges" in tiers and i in edge_idx:
                wanted += [k for k in modes if k not in wanted]
            for name in wanted:
                baud, up, pages, extra = modes[name]
                counter += 1
                # numeric pages can only carry digits, so every id is digits
                cid = f"{counter:04d}"
                cases.append(dict(id=cid, region=region, freq_hz=f, mode=name, baud=baud, one_is_up=up,
                                  pages=[(cap, fn, kind, f"{cid} {text}") for cap, fn, kind, text in pages],
                                  tier="edges" if i in edge_idx and "edges" in tiers else "sweep", **extra))
    return cases, notes


TAB5_PAGE_ARCHIVE = 12   # kPocsagMessageCount in the firmware


def score(case, messages, repeats):
    rows = []
    for capcode, function, kind, text in case["pages"]:
        hits = [m for m in messages if m["text"] == text and m["capcode"] == capcode and m["function"] == function]
        # a page of this case that is not exactly right (not another page of the same case, which is a hit for its own row)
        sent_texts = {(c, f, t) for c, f, _, t in case["pages"]}
        near = [m for m in messages if m["text"].startswith(case["id"])
                and (m["capcode"], m["function"], m["text"]) not in sent_texts]
        rows.append(dict(capcode=capcode, function=function, text=text, sent=repeats, received=len(hits),
                         wrong=len(near), wrong_texts=[m["text"] for m in near][:4]))
    other = [m for m in messages if not m["text"].startswith(case["id"])]
    return rows, other


def parse_messages(lines):
    msgs = []
    for line in lines:
        if not line.startswith("RTL_POCSAG_MESSAGE "):
            continue
        d = {}
        for part in line[len("RTL_POCSAG_MESSAGE "):].split(" text=")[0].split():
            k, _, v = part.partition("=")
            d[k] = v
        raw = line.split(' text="', 1)[1].rsplit('"', 1)[0] if ' text="' in line else ""
        d["text"] = re.sub(r"<([0-9a-f]{2})>", lambda m: chr(int(m.group(1), 16)), raw)
        d["capcode"] = int(d.get("capcode", 0))
        d["function"] = int(d.get("function", 0))
        msgs.append(d)
    return msgs


def main():
    sys.stdout.reconfigure(line_buffering=True)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pad-db", type=float, required=True, help="attenuation physically between TX1 and the receiver")
    ap.add_argument("--atten-db", type=float, default=50.0, help="Pluto TX attenuation to program (positive dB)")
    ap.add_argument("--backoff-db", type=float, default=0.0,
                    help="extra digital level reduction, 0 to 40 dB (12-bit DAC: beyond 40 dB the waveform is quantised too coarsely)")
    ap.add_argument("--regions", default=",".join(prof.DEFAULT_REGIONS),
                    help="profiles from pocsag_bench_profiles.py: " + ",".join(prof.PROFILES))
    ap.add_argument("--include-unverified", action="store_true", help="also run profiles without a primary source")
    ap.add_argument("--tiers", default="sweep,edges")
    ap.add_argument("--seconds", type=float, default=10.0, help="how long each edges case repeats")
    ap.add_argument("--sweep-seconds", type=float, default=6.0, help="how long each sweep case repeats")
    ap.add_argument("--uri", default="ip:fishball.local")
    ap.add_argument("--tab5-port", default="COM39")
    ap.add_argument("--key", default="F:/Ai/OrcSDR/.orclink/ui-doc.key")
    ap.add_argument("--out", type=Path, default=Path("pocsag-bench-out"))
    ap.add_argument("--max-buffer-mb", type=float, default=40.0, help="skip cases whose TX buffer is larger")
    ap.add_argument("--screens", default="live,session",
                    help="Tab5 POCSAG screens to photograph after every case (live,ids,signal,activity,session); "
                         "'' for none. PNGs go to <out>/screens/<case>/")
    ap.add_argument("--limit", type=int, default=0, help="run only the first N cases (testing the bench itself)")
    ap.add_argument("--modes", default="", help="comma list of mode names to keep (for example A1200u,A512u,A2400u)")
    ap.add_argument("--go", action="store_true", help="actually transmit")
    a = ap.parse_args()

    regions = [r for r in a.regions.split(",") if r]
    unknown = [r for r in regions if r not in prof.PROFILES]
    if unknown:
        print("unknown profile(s):", unknown, "- known:", list(prof.PROFILES))
        return 2
    cases, notes = make_plan(regions, set(a.tiers.split(",")), a.include_unverified)
    if a.modes:
        cases = [c for c in cases if c["mode"] in a.modes.split(",")]
    if a.limit:
        cases = cases[:a.limit]
    if not cases:
        print("no cases selected")
        return 2
    if not 0.0 <= a.backoff_db <= 40.0:
        print("refusing: --backoff-db must be between 0 and 40")
        return 2
    BACKOFF_DB = a.backoff_db
    globals()["BACKOFF_DB"] = BACKOFF_DB
    level = PA_DBM - a.atten_db - a.pad_db - a.backoff_db
    seconds_for = lambda c: a.sweep_seconds if c["tier"] == "sweep" else a.seconds   # noqa: E731
    est = sum(seconds_for(c) + 14.0 for c in cases)
    print(f"chain: PA {PA_DBM:+.0f} dBm - programmed {a.atten_db:g} dB - pad {a.pad_db:g} dB = about {level:+.0f} dBm at the dongle")
    print(f"{len(cases)} cases over {len({c['freq_hz'] for c in cases})} frequencies, about {est / 60:.0f} min")
    for r in regions:
        n = sum(1 for c in cases if c["region"] == r)
        print(f"  {r:<10} {n:>4} cases  {prof.PROFILES[r]['source'][:100]}")
    for n in notes:
        print("  note:", n)
    for area, why in prof.NO_PROFILE.items():
        print(f"  no profile for {area}: {why}")
    if not a.go:
        c = cases[0]
        iq, period = build_case(c)
        print(f"first case {c['id']} {c['freq_hz'] / 1e6:.4f} MHz {c['mode']}: buffer {iq.nbytes / 1e6:.1f} MB, "
              f"sha {hashlib.sha256(iq.tobytes()).hexdigest()[:16]}")
        print("dry run: nothing transmitted. Add --go to transmit.")
        return 0
    if level > MAX_DONGLE_DBM:
        print(f"refusing: {level:+.0f} dBm at the dongle is above {MAX_DONGLE_DBM:+.0f} dBm; raise --atten-db or --pad-db")
        return 2
    if a.atten_db < 40:
        print("refusing: programmed attenuation below 40 dB")
        return 2

    sys.path.insert(0, "F:/Ai/OrcAnomaly")
    from siggen.radio import Pluto, TransmitRefused  # noqa: E402
    from help_media import Tab5  # noqa: E402

    # The Tab5's serial port is opened for one command and closed again, so the screenshot tool (which needs the same
    # port) can run between commands, and so a second tool is never locked out for the length of a run.
    def ask(command, seconds=3.0):
        lines = []
        for _ in range(5):
            tab5 = None
            try:
                tab5 = Tab5(a.tab5_port, Path(a.key))
                tab5.authenticate(create_key=False)
                tab5.serial.reset_input_buffer()
                tab5.send(command)
                end = time.time() + seconds
                while time.time() < end:
                    raw = tab5.serial.readline()
                    if raw:
                        lines.append(raw.decode(errors="replace").strip())
                return lines
            except Exception as exc:  # port briefly busy, or the device is answering slowly
                print(f"   (tab5 {command.split()[0]}: {type(exc).__name__}, retrying)")
                time.sleep(1.5)
            finally:
                if tab5 is not None:
                    try:
                        tab5.serial.close()
                    except Exception:
                        pass
        return lines

    tab_x = {"live": 128, "ids": 384, "signal": 640, "activity": 896, "session": 1152}
    shots = [n for n in a.screens.split(",") if n]

    def photograph(case_id):
        folder = a.out / "screens" / case_id
        folder.mkdir(parents=True, exist_ok=True)
        for name in shots:
            if name not in tab_x:
                continue
            ask(f"RTL_UI TAP {tab_x[name]} 683", 1.0)
            time.sleep(1.2)
            r = subprocess.run([sys.executable, str(HERE / "tab5_png_screenshot.py"), "--port", a.tab5_port,
                                str(folder / name)], capture_output=True, text=True)
            print(f"   screen {name}: {'ok' if r.returncode == 0 else 'FAILED ' + r.stderr[-120:]}")
        if shots:
            ask("RTL_UI TAP 128 683", 1.0)   # back to Live

    a.out.mkdir(parents=True, exist_ok=True)
    tag = time.strftime("%Y%m%d-%H%M%S")
    ask("RTL_UI OPEN POCSAG", 3.0)
    ask("RTL_POCSAG_SET_POLARITY AUTO", 1.5)

    big = max(build_case(c)[0].nbytes for c in cases[:1]) * 2
    pluto = Pluto(a.uri, FS, (PLUTO_MIN_HZ, 1.2e9), min_atten_db=40.0, tx_buffer_bytes=big)
    results, current = [], None
    try:
        print("pluto:", json.dumps(pluto.identity(), default=str)[:200])
        for c in cases:
            iq, period = build_case(c)
            if iq.nbytes > a.max_buffer_mb * 1e6:
                print(f"-- {c['id']}: skipped, buffer {iq.nbytes / 1e6:.0f} MB above --max-buffer-mb")
                continue
            secs = seconds_for(c)
            repeats = max(1, int(secs // period))
            # The Tab5 keeps 12 pages: a longer case would evict some before they can be read, and score them as missed.
            fits = max(1, TAB5_PAGE_ARCHIVE // max(1, len(c["pages"])))
            if repeats > fits:
                repeats, secs = fits, fits * period
            if c["freq_hz"] != current:
                current = c["freq_hz"]
                pluto.retune(current - LO_OFFSET_HZ)
                ask(f"RTL_POCSAG_TUNE {int(current)}", 4.0)
                time.sleep(2.0)
            print(f"-- {c['id']} {c['region']} {current / 1e6:.4f} MHz {c['mode']}: transmitting {secs:.0f} s at {level:+.0f} dBm")
            ask("RTL_POCSAG_SET_BAUD AUTO", 1.0)          # restarts the decoder: counters are per case
            time.sleep(1.0)
            t_start = time.time()
            pluto.transmit(iq, a.atten_db)
            held = pluto.hold(secs)
            pluto.silence()
            time.sleep(1.5)
            lines = ask("RTL_POCSAG MESSAGES", 4.0)
            status = [l for l in ask("RTL_POCSAG STATUS", 2.0) if l.startswith("RTL_POCSAG_STATUS")]
            # The Tab5 keeps the last 12 pages across cases: only pages that arrived during this case count.
            window_ms = (time.time() - t_start + 3.0) * 1000.0
            msgs = [m for m in parse_messages(lines) if float(m.get("age_ms", 0)) <= window_ms]
            photograph(c["id"])                 # the pages are still on the Tab5's screen
            rows, other = score(c, msgs, repeats)
            results.append(dict(case=c["id"], region=c["region"], freq_hz=c["freq_hz"], mode=c["mode"], held=held,
                                rows=rows, other=[m["text"] for m in other][:6], status=status[:1]))
            for r in rows:
                print(f"   {r['capcode']} fn{r['function']} sent {r['sent']} received {r['received']} wrong {r['wrong']}")
            print(f"   other pages seen: {len(other)}")
            (a.out / f"results-{tag}.json").write_text(json.dumps(results, indent=1, default=str))
    except TransmitRefused as exc:
        print("REFUSED:", exc)
    finally:
        pluto.silence()
        pluto.close()
        (a.out / f"results-{tag}.json").write_text(json.dumps(results, indent=1, default=str))
        ok = sum(1 for r in results if all(x["received"] > 0 for x in r["rows"]))
        print(f"done: {len(results)} cases run, {ok} decoded every page at least once; results in {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
