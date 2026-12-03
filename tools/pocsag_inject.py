#!/usr/bin/env python3
"""Injects a synthetic POCSAG transmission into a real noise recording and runs the Tab5's decoder over the result.

Nothing is transmitted and no hardware is touched. For each trial the tool

  1. reads a stretch of a CU8 recording (a SigMF .sigmf-data file, or any raw CU8 file) as the noise floor,
  2. resamples it to the decoder's 960 kS/s input rate and rescales it to a receiver-like level (--noise-rms),
  3. measures the noise power inside a 12.5 kHz channel at the injection frequency,
  4. adds a constant-envelope 2-FSK POCSAG burst whose power is that channel power times the requested SNR,
  5. quantises the sum back to 8 bits (clipping if it must), writes it as CU8, and
  6. runs tools/pocsag_replay.cpp (the real pocsag_decoder_core.cpp, built with g++ in WSL) over it and scores pages sent
     against pages decoded.

SNR is signal power over the noise power in a 12.5 kHz channel centred on the injected carrier. It is a ratio inside the
recording, so it does not depend on the receiver's absolute gain or on the Pluto's calibration.

Examples:
  python tools/pocsag_inject.py --noise F:/OASE/.../HF-007K.sigmf-data --noise-rate 256000 --snr-db 20,15,10,5,0 --trials 10
  python tools/pocsag_inject.py --noise noise.cu8 --noise-rate 2400000 --snr-db 12 --offset-hz 6000 --baud 512 --trials 20

The recordings are read only and never copied into the repository. Output (results.json, optional IQ) goes to --out.
Note: HF recordings are atmospheric/impulsive noise, not what a UHF or VHF pager channel sees; prefer a recording made on
a paging band for sensitivity figures and use HF files as a hostile-noise stress test.
"""
from __future__ import annotations

import argparse
import json
import math
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
from scipy import signal

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(HERE))
import pluto_pocsag_bench as bench  # noqa: E402  (bits_for builds the transmission bits from the independent encoder)

DECODER_FS = 960_000
CHANNEL_HZ = 12_500.0
CAPCODE = 1234563
LEAD_S = 0.5
TAIL_S = 0.8
WSL_RUNNER = "/var/tmp/pocsag_replay"   # not /tmp: that is wiped when an idle WSL instance stops


def wsl_path(p: Path) -> str:
    p = p.resolve()
    drive = p.drive.rstrip(":").lower()
    return "/mnt/" + drive + "/" + "/".join(p.parts[1:])


def build_runner() -> None:
    cmd = (f"cd {wsl_path(REPO)} && g++ -std=c++17 -O2 -Iapps/orcsdr-tab5/ui tools/pocsag_replay.cpp "
           f"apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp -lm -o {WSL_RUNNER}")
    r = subprocess.run(["wsl", "-e", "bash", "-lc", cmd], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("could not build the replay runner in WSL:\n" + r.stderr)


def read_noise(path: Path, rate: int, start_s: float, seconds: float) -> np.ndarray:
    count = int(seconds * rate)
    raw = np.fromfile(path, dtype=np.uint8, count=count * 2, offset=int(start_s * rate) * 2)
    if len(raw) < count * 2:
        raise SystemExit(f"{path.name}: only {len(raw) // 2 / rate:.1f} s available at {start_s:.1f} s, need {seconds:.1f} s")
    iq = (raw.astype(np.float32) - 127.5) / 127.5
    return iq[0::2] + 1j * iq[1::2]


def to_decoder_rate(x: np.ndarray, rate: int) -> np.ndarray:
    if rate != DECODER_FS:
        g = math.gcd(DECODER_FS, rate)
        x = signal.resample_poly(x, DECODER_FS // g, rate // g)
    return x - x.mean()


def channel_noise_power(x: np.ndarray, centre_hz: float) -> float:
    f, p = signal.welch(x, fs=DECODER_FS, nperseg=65536, return_onesided=False, scaling="density")
    sel = np.abs(f - centre_hz) <= CHANNEL_HZ / 2
    return float(np.sum(p[sel]) * (f[1] - f[0]))


def burst(bits, baud, one_is_up, offset_hz, deviation_hz, drift_hz_per_s):
    sps = DECODER_FS / baud
    n = int(len(bits) * sps)
    idx = np.minimum((np.arange(n) / sps).astype(int), len(bits) - 1)
    b = np.array(bits, dtype=bool)[idx]
    sign = np.where(b, 1.0 if one_is_up else -1.0, -1.0 if one_is_up else 1.0)
    t = np.arange(n) / DECODER_FS
    inst = offset_hz + drift_hz_per_s * t + deviation_hz * sign
    return np.exp(1j * np.cumsum(2 * np.pi * inst / DECODER_FS))


def quantise(x: np.ndarray) -> np.ndarray:
    out = np.empty(len(x) * 2, dtype=np.uint8)
    out[0::2] = np.clip(np.round(x.real * 127.5 + 127.5), 0, 255)
    out[1::2] = np.clip(np.round(x.imag * 127.5 + 127.5), 0, 255)
    return out


def expected_pages(n: int):
    return [(CAPCODE, 3, "alpha", f"{i + 1:04d} ALPHA PAGE 0123456789") for i in range(n)]


def run_decoder(files: list[Path], baud: int | None) -> dict[str, dict]:
    args = ["wsl", "-e", WSL_RUNNER]
    if baud:
        args += ["--baud", str(baud)]
    args += [wsl_path(f) for f in files]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("decoder runner failed:\n" + r.stderr)
    per: dict[str, dict] = {}
    for line in r.stdout.splitlines():
        rec = json.loads(line)
        slot = per.setdefault(Path(rec["file"]).name, {"pages": [], "stats": None})
        if rec["kind"] == "page":
            slot["pages"].append(rec)
        elif rec["kind"] == "stats":
            slot["stats"] = rec
    return per


MM_RATE = 22_050


def fm_audio(mix: np.ndarray, centre_hz: float, bw_hz: float) -> np.ndarray:
    """The front end in front of multimon-ng: channel low-pass of +-bw_hz around the carrier, quadrature discriminator,
    resample to the 22050 Hz signed 16-bit audio multimon-ng reads."""
    n = np.arange(len(mix))
    x = mix * np.exp(-2j * np.pi * centre_hz * n / DECODER_FS)
    x = signal.fftconvolve(x, signal.firwin(511, bw_hz, fs=DECODER_FS, window=("kaiser", 5.65)), mode="same")
    d = np.angle(x[1:] * np.conj(x[:-1])) * DECODER_FS / (2 * np.pi)
    audio = signal.resample_poly(d, 147, 6400)   # 960000 -> 22050
    return np.clip(audio / 12_000.0 * 32767.0, -32768, 32767).astype("<i2")


def run_multimon(files: list[Path], baud: int | None, invert: bool) -> dict[str, list[dict]]:
    modes = [baud] if baud else [512, 1200, 2400]
    demods = " ".join(f"-a POCSAG{m}" for m in modes)
    script = "".join(f"echo 'FILE {f.name}'; multimon-ng -q -t raw {'-i ' if invert else ''}{demods} -f alpha '{wsl_path(f)}' 2>/dev/null; "
                     for f in files)
    r = subprocess.run(["wsl", "-e", "bash"], input=script, capture_output=True, text=True, errors="replace")
    per: dict[str, list[dict]] = {}
    name = None
    for line in r.stdout.splitlines():
        if line.startswith("FILE "):
            name = line[5:].strip()
            per[name] = []
            continue
        m = re.match(r"POCSAG\d+: Address:\s*(\d+)\s+Function:\s*(\d)\s*(?:(?:Alpha|Numeric):\s{0,3}(.*))?$", line)
        if m and name is not None:
            text = re.sub(r"(<(NUL|EOT|ETX|STX)>)+$", "", (m.group(3) or "").rstrip()).rstrip()
            per[name].append({"capcode": int(m.group(1)), "function": int(m.group(2)), "text": text})
    if len(per) != len(files):
        sys.exit("multimon-ng did not run over every file:\n" + r.stderr[-2000:])
    return per


def score(pages: list[dict], expected: list[str]) -> dict:
    texts = [p["text"] for p in pages]
    got = sum(1 for e in expected if e in texts)
    wrong = sum(1 for p in pages if p["capcode"] == CAPCODE and p["text"] not in expected)
    false = sum(1 for p in pages if p["capcode"] != CAPCODE)
    return {"sent": len(expected), "received": got, "wrong": wrong, "false": false}


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--noise", type=Path, required=True, help="CU8 noise recording (.sigmf-data or raw .cu8)")
    ap.add_argument("--noise-rate", type=int, help="its sample rate; read from the .sigmf-meta beside it if omitted")
    ap.add_argument("--noise-start", type=float, help="seconds into the file (default: a different random stretch per trial)")
    ap.add_argument("--noise-rms", type=float, default=0.08,
                    help="rescale the noise so its per-component rms is this fraction of full scale (receiver AGC); 0 keeps the recording's own level")
    ap.add_argument("--snr-db", default="20,15,10,5,0", help="comma list; SNR in a 12.5 kHz channel at the injected carrier")
    ap.add_argument("--trials", type=int, default=10, help="independent noise stretches per SNR")
    ap.add_argument("--control", type=int, default=0, help="extra trials with noise only (false-page rate)")
    ap.add_argument("--pages", type=int, default=3, help="pages per transmission")
    ap.add_argument("--baud", type=int, default=1200, choices=(512, 1200, 2400))
    ap.add_argument("--auto-baud", action="store_true", help="let the decoder detect the baud rate instead of fixing it")
    ap.add_argument("--inverted", action="store_true", help="invert the FSK polarity of the transmission")
    ap.add_argument("--offset-hz", type=float, default=0.0, help="carrier offset from the recording's centre")
    ap.add_argument("--deviation-hz", type=float, default=4500.0)
    ap.add_argument("--drift-hz-per-s", type=float, default=0.0, help="linear carrier drift during the burst")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--out", type=Path, default=Path("pocsag-inject-out"))
    ap.add_argument("--keep-iq", action="store_true")
    ap.add_argument("--multimon", action="store_true",
                    help="also decode every trial with multimon-ng (installed in WSL) behind a host FM discriminator")
    ap.add_argument("--audio-bw-hz", type=float, default=7500.0, help="channel low-pass in front of the multimon-ng discriminator")
    a = ap.parse_args()

    rate = a.noise_rate
    meta = a.noise.with_suffix(".sigmf-meta")
    if rate is None and meta.exists():
        rate = int(json.loads(meta.read_text())["global"]["core:sample_rate"])
    if not rate:
        sys.exit("give --noise-rate (no .sigmf-meta beside the file)")
    file_s = a.noise.stat().st_size / 2 / rate

    pages = expected_pages(a.pages)
    expected = [p[3] for p in pages]
    bits = bench.bits_for(pages)
    carrier = burst(bits, a.baud, not a.inverted, a.offset_hz, a.deviation_hz, a.drift_hz_per_s)
    burst_s = len(carrier) / DECODER_FS
    total_s = LEAD_S + burst_s + TAIL_S
    if total_s > file_s:
        sys.exit(f"the noise file is {file_s:.1f} s; a trial needs {total_s:.1f} s")

    build_runner()
    a.out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(a.seed)
    snrs = [float(s) for s in a.snr_db.split(",") if s.strip()]
    results = []
    t0 = time.time()
    plan = [(s, a.trials) for s in snrs] + ([(None, a.control)] if a.control else [])
    for snr, trials in plan:
        files, meta_rows = [], []
        for k in range(trials):
            start = a.noise_start if a.noise_start is not None else float(rng.uniform(0, file_s - total_s))
            noise = to_decoder_rate(read_noise(a.noise, rate, start, total_s), rate)
            if a.noise_rms > 0:
                noise = noise * (a.noise_rms / np.sqrt(np.mean(np.abs(noise) ** 2) / 2))
            n_ch = channel_noise_power(noise, a.offset_hz)
            mix = noise.copy()
            if snr is not None:
                amp = math.sqrt(n_ch * 10 ** (snr / 10.0))
                lead = int(LEAD_S * DECODER_FS)
                mix[lead:lead + len(carrier)] += amp * carrier
            clipped = float(np.mean((np.abs(mix.real) > 1) | (np.abs(mix.imag) > 1)))
            name = f"snr{'ctl' if snr is None else f'{snr:+.0f}'}_{k:02d}.cu8"
            path = a.out / name
            cu8 = quantise(mix)
            cu8.tofile(path)
            files.append(path)
            if a.multimon:   # the same quantised samples the firmware decoder reads
                q = (cu8.astype(np.float32) - 127.5) / 127.5
                fm_audio(q[0::2] + 1j * q[1::2], a.offset_hz, a.audio_bw_hz).tofile(path.with_suffix(".raw"))
            meta_rows.append({"file": name, "noise_start_s": round(start, 2), "channel_noise_power": n_ch,
                              "clipped_fraction": clipped})
        decoded = run_decoder(files, None if a.auto_baud else a.baud)
        for path, row in zip(files, meta_rows):
            d = decoded.get(path.name, {"pages": [], "stats": None})
            row.update(score(d["pages"], expected) if snr is not None else
                       {"sent": 0, "received": 0, "wrong": sum(1 for p in d["pages"] if p["capcode"] == CAPCODE),
                        "false": sum(1 for p in d["pages"] if p["capcode"] != CAPCODE)})
            row["stats"] = d["stats"]
            row["snr_db"] = snr
        if a.multimon:
            other = run_multimon([f.with_suffix(".raw") for f in files], None if a.auto_baud else a.baud, not a.inverted)
            for path, row in zip(files, meta_rows):
                pgs = other[path.with_suffix(".raw").name]
                row["multimon"] = score(pgs, expected) if snr is not None else {
                    "sent": 0, "received": 0, "wrong": sum(1 for p in pgs if p["capcode"] == CAPCODE),
                    "false": sum(1 for p in pgs if p["capcode"] != CAPCODE)}
        if not a.keep_iq:
            for path in files:
                path.unlink(missing_ok=True)
                path.with_suffix(".raw").unlink(missing_ok=True)
        results += meta_rows
        sent = sum(r["sent"] for r in meta_rows)
        got = sum(r["received"] for r in meta_rows)
        full = sum(1 for r in meta_rows if r["sent"] and r["received"] == r["sent"])
        label = "noise only" if snr is None else f"{snr:+5.1f} dB"
        if snr is None:
            print(f"{label}: {sum(r['false'] + r['wrong'] for r in meta_rows)} pages decoded from {trials} noise-only trials")
        else:
            print(f"{label}: {got}/{sent} pages ({100.0 * got / max(sent, 1):5.1f}%), {full}/{trials} trials complete, "
                  f"{sum(r['wrong'] for r in meta_rows)} wrong, {sum(r['false'] for r in meta_rows)} false, "
                  f"clipped {max(r['clipped_fraction'] for r in meta_rows) * 100:.2f}% max")
        if a.multimon:
            m = [r["multimon"] for r in meta_rows]
            if snr is None:
                print(f"   multimon-ng: {sum(r['false'] + r['wrong'] for r in m)} pages from noise only")
            else:
                mg = sum(r["received"] for r in m)
                print(f"   multimon-ng: {mg}/{sent} pages ({100.0 * mg / max(sent, 1):5.1f}%), "
                      f"{sum(1 for r in m if r['received'] == r['sent'])}/{trials} trials complete, "
                      f"{sum(r['wrong'] for r in m)} wrong, {sum(r['false'] for r in m)} false")
    summary = {"noise": str(a.noise), "noise_rate": rate, "baud": a.baud, "inverted": a.inverted, "offset_hz": a.offset_hz,
               "deviation_hz": a.deviation_hz, "drift_hz_per_s": a.drift_hz_per_s, "noise_rms": a.noise_rms,
               "audio_bw_hz": a.audio_bw_hz if a.multimon else None, "pages": a.pages, "seed": a.seed, "channel_hz": CHANNEL_HZ, "trials": results}
    (a.out / "results.json").write_text(json.dumps(summary, indent=1))
    print(f"done in {time.time() - t0:.0f} s; results in {a.out / 'results.json'}")


if __name__ == "__main__":
    main()
