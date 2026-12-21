#!/usr/bin/env python3
"""Injects a synthetic POCSAG transmission into a real noise recording and runs the Tab5's decoder over the result.

Nothing is transmitted and no hardware is touched. For each trial the tool

  1. reads a stretch of a CU8 recording (a SigMF .sigmf-data file, or any raw CU8 file) as the noise floor,
  2. resamples it to the decoder's 960 kS/s input rate and rescales it to a receiver-like level (--noise-rms),
  3. measures the noise power inside a 12.5 kHz channel at the injection frequency,
  4. adds a constant-envelope 2-FSK POCSAG burst whose power is that channel power times the requested SNR,
  5. quantises the sum back to 8 bits (clipping if it must), writes it as CU8, and
  6. runs tools/pocsag_replay.cpp (the real pocsag_decoder_core.cpp, built with g++ in WSL) over it and scores pages sent
     against pages decoded, matching address, function and text one to one (tools/pocsag_score.py).

With --multimon the same samples also go to multimon-ng. By default (--rail nominal) its front end is tuned to the same
0 Hz the Tab5 decoder is given and neither is told the injected carrier offset; its front end has no AFC. --rail oracle
tunes it to the true offset, as a diagnostic only. multimon-ng is always told the polarity; the Tab5 decoder detects it.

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
import hashlib
import json
import math
import os
import re
import shlex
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
from pocsag_score import BAD, CLASSES, adapter_centre_hz, score  # noqa: E402

DECODER_FS = 960_000
CHANNEL_HZ = 12_500.0
CAPCODE = 1234563
LEAD_S = 0.5
TAIL_S = 0.8


def wsl_path(p: Path) -> str:
    p = p.resolve()
    drive = p.drive.rstrip(":").lower()
    return "/mnt/" + drive + "/" + "/".join(p.parts[1:])


def build_runner(decoder_dir: Path) -> tuple[str, str]:
    """Builds the replay runner against the decoder in decoder_dir. The binary's name carries the source digest and this
    process id, so concurrent runs and builds of other sources never share it. Returns (WSL path, source digest)."""
    units = [HERE / "pocsag_replay.cpp", decoder_dir / "pocsag_decoder_core.cpp", decoder_dir / "flex_decoder_core.cpp"]
    if (decoder_dir / "ermes_decoder_core.cpp").exists():   # older decoder versions predate ERMES
        units.append(decoder_dir / "ermes_decoder_core.cpp")
    core = decoder_dir.parent / "core"
    app_layer = core / "pager_app_layer.cpp"
    sources = units + [decoder_dir / "pocsag_decoder_core.hpp", app_layer]
    digest = hashlib.sha256(b"".join(p.read_bytes() for p in sources)).hexdigest()
    # not /tmp: that is wiped when an idle WSL instance stops
    runner = f"/var/tmp/pocsag_replay-{digest[:12]}-{os.getpid()}"
    cmd = ["g++", "-std=c++17", "-O2", "-I" + wsl_path(decoder_dir), "-I" + wsl_path(core), *(wsl_path(u) for u in units), wsl_path(app_layer),
           "-lm", "-o", runner]   # arguments as they are: no shell to trip over a quote in a path
    r = subprocess.run(["wsl", "-e", *cmd], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("could not build the replay runner in WSL:\n" + r.stderr)
    return runner, digest


def multimon_identity() -> dict:
    cmd = 'p=$(command -v multimon-ng) || exit 1; echo "$p"; sha256sum "$p" | cut -d" " -f1; multimon-ng -h 2>&1 | head -1'
    r = subprocess.run(["wsl", "-e", "bash"], input=cmd, capture_output=True, text=True, errors="replace")
    lines = r.stdout.splitlines()
    if r.returncode != 0 or len(lines) < 3:
        sys.exit("multimon-ng is not installed in WSL:\n" + r.stderr)
    return {"path": lines[0], "sha256": lines[1], "version": lines[2].strip()}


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


def run_decoder(runner: str, files: list[Path], baud: int | None) -> dict[str, dict]:
    args = ["wsl", "-e", runner]
    if baud:
        args += ["--baud", str(baud)]
    args += [wsl_path(f) for f in files]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("decoder runner failed:\n" + r.stderr)
    per: dict[str, dict] = {}
    for line in r.stdout.splitlines():
        rec = json.loads(line)
        if rec["kind"] == "error":
            sys.exit(f"decoder runner could not read {rec['file']}: {rec['error']}")
        slot = per.setdefault(Path(rec["file"]).name, {"pages": [], "stats": None})
        if rec["kind"] == "page":
            slot["pages"].append(rec)
        elif rec["kind"] == "stats":
            slot["stats"] = rec
    unfinished = [f.name for f in files if per.get(f.name, {}).get("stats") is None]
    if unfinished:
        sys.exit("decoder runner gave no result for: " + ", ".join(unfinished[:5]))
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
    script = "".join(f"echo {shlex.quote('FILE ' + f.name)}; multimon-ng -q -t raw {'-i ' if invert else ''}{demods} -f alpha "
                     f"{shlex.quote(wsl_path(f))} 2>/dev/null; "
                     'echo "EXIT $?"; ' for f in files)
    r = subprocess.run(["wsl", "-e", "bash"], input=script, capture_output=True, text=True, errors="replace")
    per: dict[str, list[dict]] = {}
    name = None
    finished = set()
    for line in r.stdout.splitlines():
        if line.startswith("FILE "):
            name = line[5:].strip()
            per[name] = []
            continue
        if line.startswith("EXIT "):
            if line[5:].strip() != "0":
                sys.exit(f"multimon-ng failed on {name} with exit status {line[5:].strip()}")
            finished.add(name)
            continue
        m = re.match(r"POCSAG\d+: Address:\s*(\d+)\s+Function:\s*(\d)\s*(?:(?:Alpha|Numeric):\s{0,3}(.*))?$", line)
        if m and name is not None:
            per[name].append({"capcode": int(m.group(1)), "function": int(m.group(2)), "text": m.group(3) or ""})
    if len(finished) != len(files):
        sys.exit("multimon-ng did not run over every file:\n" + r.stderr[-2000:])
    return per


def totals(rows: list[dict]) -> dict:
    return {k: sum(r[k] for r in rows) for k in ("sent", "missed", *CLASSES)}


def describe(rows: list[dict]) -> str:
    t = totals(rows)
    classes = ", ".join(f"{t[k]} {k.replace('_', ' ')}" for k in (*BAD, "duplicate"))
    if not t["sent"]:
        return f"{sum(t[k] for k in CLASSES)} pages decoded from {len(rows)} noise-only trials"
    complete = sum(1 for r in rows if r["received"] == r["sent"])
    return (f"{t['received']}/{t['sent']} pages ({100.0 * t['received'] / t['sent']:5.1f}%), "
            f"{complete}/{len(rows)} trials complete; {classes}")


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
    ap.add_argument("--rail", choices=("nominal", "oracle"), default="nominal",
                    help="multimon-ng front end tuned to the nominal 0 Hz, or (diagnostic only) to the true injected offset")
    ap.add_argument("--decoder-dir", type=Path, default=REPO / "apps/orcsdr-tab5/ui",
                    help="folder holding the pocsag_decoder_core.cpp/.hpp to measure, to compare another version")
    a = ap.parse_args()

    rate = a.noise_rate
    meta = a.noise.with_suffix(".sigmf-meta")
    if rate is None and meta.exists():
        rate = int(json.loads(meta.read_text())["global"]["core:sample_rate"])
    if not rate:
        sys.exit("give --noise-rate (no .sigmf-meta beside the file)")
    file_s = a.noise.stat().st_size / 2 / rate

    pages = expected_pages(a.pages)
    bits = bench.bits_for(pages)
    carrier = burst(bits, a.baud, a.inverted, a.offset_hz, a.deviation_hz, a.drift_hz_per_s)
    burst_s = len(carrier) / DECODER_FS
    total_s = LEAD_S + burst_s + TAIL_S
    if total_s > file_s:
        sys.exit(f"the noise file is {file_s:.1f} s; a trial needs {total_s:.1f} s")

    runner, source_digest = build_runner(a.decoder_dir.resolve())
    other_id = multimon_identity() if a.multimon else None
    centre = adapter_centre_hz(a.rail, a.offset_hz)
    a.out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(a.seed)
    snrs = [float(s) for s in a.snr_db.split(",") if s.strip()]
    results = []
    t0 = time.time()
    plan = [(s, a.trials) for s in snrs] + ([(None, a.control)] if a.control else [])
    for level, (snr, trials) in enumerate(plan):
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
            name = f"snr{'ctl' if snr is None else f'{snr:+g}'}_L{level:02d}_{k:02d}.cu8"   # unique per level
            path = a.out / name
            cu8 = quantise(mix)
            cu8.tofile(path)
            files.append(path)
            if a.multimon:   # the same quantised samples the firmware decoder reads
                q = (cu8.astype(np.float32) - 127.5) / 127.5
                fm_audio(q[0::2] + 1j * q[1::2], centre, a.audio_bw_hz).tofile(path.with_suffix(".raw"))
            meta_rows.append({"file": name, "noise_start_s": round(start, 2), "channel_noise_power": n_ch,
                              "clipped_fraction": clipped})
        decoded = run_decoder(runner, files, None if a.auto_baud else a.baud)
        sent_pages = pages if snr is not None else []
        for path, row in zip(files, meta_rows):
            d = decoded[path.name]
            row.update(score(d["pages"], sent_pages))
            row["stats"] = d["stats"]
            row["snr_db"] = snr
        if a.multimon:
            other = run_multimon([f.with_suffix(".raw") for f in files], None if a.auto_baud else a.baud, a.inverted)
            for path, row in zip(files, meta_rows):
                row["multimon"] = score(other[path.with_suffix(".raw").name], sent_pages)
        if not a.keep_iq:
            for path in files:
                path.unlink(missing_ok=True)
                path.with_suffix(".raw").unlink(missing_ok=True)
        results += meta_rows
        label = "noise only" if snr is None else f"{snr:+5.1f} dB"
        print(f"{label}: {describe(meta_rows)}, clipped {max(r['clipped_fraction'] for r in meta_rows) * 100:.2f}% max")
        if a.multimon:
            print(f"   multimon-ng: {describe([r['multimon'] for r in meta_rows])}")
    subprocess.run(["wsl", "-e", "rm", "-f", runner], check=False)
    summary = {"noise": str(a.noise), "noise_rate": rate, "baud": a.baud, "inverted": a.inverted, "offset_hz": a.offset_hz,
               "deviation_hz": a.deviation_hz, "drift_hz_per_s": a.drift_hz_per_s, "noise_rms": a.noise_rms,
               "audio_bw_hz": a.audio_bw_hz if a.multimon else None, "pages": a.pages, "seed": a.seed, "channel_hz": CHANNEL_HZ, "rail": a.rail,
               "decoder_dir": str(a.decoder_dir), "decoder_source_sha256": source_digest, "multimon": other_id,
               "trials": results}
    (a.out / "results.json").write_text(json.dumps(summary, indent=1))
    print(f"done in {time.time() - t0:.0f} s; results in {a.out / 'results.json'}")


if __name__ == "__main__":
    main()
