#!/usr/bin/env python3
"""Conducted POCSAG bench: Pluto TX1 -> cable -> attenuator -> the Tab5's RTL dongle.

Builds POCSAG transmissions with the independent encoder in tools/pocsag_golden_vectors.py (written from ITU-R M.584-2),
transmits them from the Pluto through OrcAnomaly's safety-checked `Pluto` class, and scores what the Tab5 decoded
(`RTL_POCSAG MESSAGES` over its authenticated serial link) against what was sent. Page text carries the case id, so a
page from one case is never counted for another.

Safe by default: without --go nothing is transmitted and the board is not touched; the plan, the buffer hashes and the
estimated level at the dongle are printed. With --go it refuses unless the physical pad is stated and the level at the
dongle is no higher than -45 dBm.

    python tools/pluto_pocsag_bench.py --pad-db 30 --atten-db 50            # dry run
    python tools/pluto_pocsag_bench.py --pad-db 30 --atten-db 50 --go       # transmit

The Pluto's PA is about +19 dBm: level at the dongle = 19 - atten - pad. Re-check what is between TX1 and the receiver
before every --go; never put an antenna on a TX port.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pocsag_golden_vectors as enc  # noqa: E402

PA_DBM = 19.0           # Pluto devkit onboard PA, flat (see the Pluto workspace rules)
MAX_DONGLE_DBM = -45.0
DEV_HZ = 4500.0
FS = 2_400_000
FULL_SCALE = 0.6        # of the +-32767 DAC range
BAUD_FOR = {"512": 512, "1200": 1200, "2400": 2400}


def bits_for(pages):
    """pages: [(capcode, function, kind, text)] -> the transmission's bits after the preamble."""
    spec = []
    for capcode, function, kind, text in pages:
        words = enc.numeric_payload(text) if kind == "numeric" else enc.alpha_payload(text)
        spec.append((capcode, function, words))
    words = enc.stream(spec)
    if len(words) >= 34 and words[-18] == enc.IDLE:   # the message batch already ends in an idle word: drop the extra idle batch
        words = words[:-17]
    out = [bool(i & 1 == 0) for i in range(576)]   # preamble 1010...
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
    """-> (int16 interleaved IQ for one period, expected pages, period seconds)."""
    bits = bits_for(case["pages"])
    x = fsk(bits, case["baud"], case["one_is_up"], case.get("offset_hz", 0.0))
    if case.get("neighbour_db") is not None:
        # A second paging channel 25 kHz away, random data, the opposite polarity.
        rng = np.random.default_rng(7)
        nb = [bool(v) for v in rng.integers(0, 2, len(bits))]
        x = x + fsk(nb, case["baud"], not case["one_is_up"], case.get("neighbour_hz", 25000.0),
                    10 ** (case["neighbour_db"] / 20.0))
    peak = np.abs(x).max()
    x = x / peak * FULL_SCALE * 32767.0
    lead, tail = int(0.2 * FS), int(0.3 * FS)
    iq = np.zeros(lead + len(x) + tail, dtype=complex)
    iq[lead:lead + len(x)] = x
    out = np.empty(len(iq) * 2, dtype=np.int16)
    out[0::2] = np.round(iq.real)
    out[1::2] = np.round(iq.imag)
    return out, len(iq) / FS


def cases(tag):
    """The first-pass matrix. Every page text starts with the case id."""
    out = []
    def add(cid, baud, one_up, pages, **kw):
        out.append(dict(id=cid, baud=baud, one_is_up=one_up,
                        pages=[(cap, fn, kind, f"{cid} {text}") for cap, fn, kind, text in pages], **kw))
    for baud in (1200, 512, 2400):
        for up in (True, False):
            pol = "up" if up else "dn"
            add(f"{tag}A{baud}{pol}", baud, up, [(1234563, 3, "alpha", "ALPHA PAGE 0123456789")])
    add(f"{tag}77", 1200, True, [(1234563, 0, "numeric", "5551234")])   # numeric: the id must be digits
    add(f"{tag}F1A", 1200, True, [(1234563, 1, "alpha", "FUNCTION ONE TEXT")])
    add(f"{tag}TWO", 1200, True, [(1000 * 8 + 1, 3, "alpha", "FIRST PAGE"), (2000 * 8 + 2, 3, "alpha", "SECOND PAGE")])
    add(f"{tag}LONG", 1200, True, [(1234563, 3, "alpha", "L" * 60)])
    add(f"{tag}OFF6K", 1200, True, [(1234563, 3, "alpha", "OFFSET SIX KHZ")], offset_hz=6000.0)
    add(f"{tag}NB25", 1200, True, [(1234563, 3, "alpha", "NEIGHBOUR PLUS SIX DB")], neighbour_db=6.0)
    return out


def score(case, messages, repeats):
    want = case["pages"]
    rows = []
    for capcode, function, kind, text in want:
        hits = [m for m in messages if m["text"] == text and m["capcode"] == capcode and m["function"] == function]
        wrong_text = [m for m in messages if m["text"].startswith(case["id"]) and m not in hits and
                      m["capcode"] == capcode]
        rows.append(dict(capcode=capcode, function=function, text=text, sent=repeats, received=len(hits),
                         wrong=len(wrong_text)))
    other = [m for m in messages if not any(m["text"] == w[3] for w in want)]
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
        d["text"] = line.split(' text="', 1)[1].rsplit('"', 1)[0] if ' text="' in line else ""
        d["capcode"] = int(d.get("capcode", 0))
        d["function"] = int(d.get("function", 0))
        msgs.append(d)
    return msgs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pad-db", type=float, required=True, help="attenuation physically between TX1 and the receiver")
    ap.add_argument("--atten-db", type=float, default=50.0, help="Pluto TX attenuation to program (positive dB)")
    ap.add_argument("--freq", type=float, default=433.92e6)
    ap.add_argument("--seconds", type=float, default=12.0, help="how long each case repeats")
    ap.add_argument("--uri", default="ip:192.168.2.1", help="Pluto; USB link preferred for transmit work")
    ap.add_argument("--tab5-port", default="COM39")
    ap.add_argument("--key", default="F:/Ai/OrcSDR/.orclink/ui-doc.key")
    ap.add_argument("--only", default="", help="comma list of case ids to run")
    ap.add_argument("--out", type=Path, default=Path("pocsag-bench-out"))
    ap.add_argument("--max-buffer-mb", type=float, default=32.0, help="skip cases whose TX buffer is larger")
    ap.add_argument("--go", action="store_true", help="actually transmit")
    a = ap.parse_args()

    tag = time.strftime("%H%M")
    plan = cases(tag)
    if a.only:
        keep = set(a.only.split(","))
        plan = [c for c in plan if c["id"] in keep or c["id"][len(tag):] in keep]
    level = PA_DBM - a.atten_db - a.pad_db
    print(f"chain: PA {PA_DBM:+.0f} dBm - programmed {a.atten_db:g} dB - pad {a.pad_db:g} dB = about {level:+.0f} dBm at the dongle")
    built = []
    for c in plan:
        iq, period = build_case(c)
        if iq.nbytes > a.max_buffer_mb * 1e6:
            print(f"  {c['id']:<14} skipped: buffer {iq.nbytes / 1e6:.0f} MB is above --max-buffer-mb")
            continue
        repeats = max(1, int(a.seconds // period))
        sha = hashlib.sha256(iq.tobytes()).hexdigest()[:16]
        built.append((c, iq, period, repeats))
        print(f"  {c['id']:<14} {c['baud']:>5} bit/s {'1=up' if c['one_is_up'] else '1=dn'} period {period:.2f} s x{repeats} "
              f"buffer {iq.nbytes / 1e6:.1f} MB sha {sha}")
    if not a.go:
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
    sys.path.insert(0, str(HERE))
    from help_media import Tab5  # noqa: E402

    tab5 = Tab5(a.tab5_port, Path(a.key))
    tab5.authenticate(create_key=False)

    def ask(command, seconds=3.0):
        tab5.serial.reset_input_buffer()
        tab5.send(command)
        end, lines = time.time() + seconds, []
        while time.time() < end:
            raw = tab5.serial.readline()
            if raw:
                lines.append(raw.decode(errors="replace").strip())
        return lines

    ask(f"RTL_POCSAG_TUNE {int(a.freq)}", 4.0)
    ask("RTL_POCSAG_SET_BAUD AUTO", 1.5)
    ask("RTL_POCSAG_SET_POLARITY AUTO", 1.5)
    time.sleep(3.0)

    a.out.mkdir(parents=True, exist_ok=True)
    big = max(iq.nbytes for _, iq, _, _ in built)
    pluto = Pluto(a.uri, FS, (a.freq - 1e6, a.freq + 1e6), min_atten_db=40.0, tx_buffer_bytes=big)
    results = []
    try:
        print("pluto:", json.dumps(pluto.identity(), default=str)[:200])
        pluto.retune(a.freq)
        for c, iq, period, repeats in built:
            print(f"-- {c['id']}: transmitting {a.seconds:.0f} s at {level:+.0f} dBm")
            ask("RTL_POCSAG_SET_BAUD AUTO", 1.0)          # restarts the decoder: counters are per case
            time.sleep(1.0)
            pluto.transmit(iq, a.atten_db)
            held = pluto.hold(a.seconds)
            pluto.silence()
            time.sleep(1.5)
            lines = ask("RTL_POCSAG MESSAGES", 4.0)
            status = [l for l in ask("RTL_POCSAG STATUS", 2.0) if l.startswith("RTL_POCSAG_STATUS")]
            msgs = parse_messages(lines)
            rows, other = score(c, msgs, repeats)
            results.append(dict(case=c["id"], held=held, rows=rows, other=[m["text"] for m in other][:6],
                                status=status[:1]))
            for r in rows:
                print(f"   {r['capcode']} fn{r['function']} sent {r['sent']} received {r['received']} wrong {r['wrong']}")
            print(f"   other pages seen: {len(other)}")
    except TransmitRefused as exc:
        print("REFUSED:", exc)
    finally:
        pluto.silence()
        pluto.close()
        (a.out / f"results-{tag}.json").write_text(json.dumps(results, indent=1, default=str))
    return 0


if __name__ == "__main__":
    sys.exit(main())
