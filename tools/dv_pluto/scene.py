#!/usr/bin/env python3
"""Ten-station test scene for the record-then-mix injector: two stations each of DMR, NXDN, P25, System Fusion and D-STAR, each with its
own made-up identity, speech and 25 kHz channel, all on the air together inside one repeating buffer. No hardware is touched here.

  scene.py build --kit F:/Ai/OrcSDR-Temp/voicekit --out <private dir> [--background <capture.npz from inject.py>] [--snr-db 25]
  scene.py extract <private dir>          cuts each station back out of mix.npz for the no-RF check (verify_scene.sh, in WSL)
  ../dmr_pluto/pluto_tx.py <private dir>/mix.npz --chip-fir --channel-hz 445.1e6 ...      then the usual cabled transmission

Speech comes from the owner's recordings in the external kit and is encoded by its encoder (GPL, a separate program run through WSL; no
GPL code is in this repository). Without --background the stations sit in synthetic noise. Everything written holds audio: keep it outside
the repository.
"""
import argparse, json, subprocess, sys
from pathlib import Path
import numpy as np
from scipy.signal import fftconvolve, firwin, resample_poly

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent / "dmr_pluto")]
import cu8_loopback, dv_modes, inject, nxdn_gen

PLAYBACK_LO_HZ = 445_000_000       # pluto_tx.py: --channel-hz 445.1e6 with the default 100 kHz offset
SPEECH_S = 3.96                    # 11 DMR superframes; every station's call then fits the 6.9 s buffer with a staggered start
SPEECH_RATE = 8000

# offset from the LO, mode, speech (recording, start second), identity
STATIONS = [
    dict(name="dmr1", offset_hz=-112_500, mode="dmr", speech=("orc_testing", 0.0), start_s=0.30, id=dict(src=1001001, dst=2001, cc=1, slot=1)),
    dict(name="nxdn1", offset_hz=-87_500, mode="nxdn48", speech=("nasa_houston", 0.0), start_s=0.55, id=dict(src=3001, dst=4001, ran=3)),
    dict(name="p251", offset_hz=-62_500, mode="p25", speech=("orc_noproblem", 0.0), start_s=0.80, id=dict(nac="1A1", tgid=501, src=700101)),
    dict(name="ysf1", offset_hz=-37_500, mode="ysf", speech=("nasa_smallstep", 0.0), start_s=1.05, id=dict(my="ORC01", ur="ORCALL")),
    dict(name="dstar1", offset_hz=-12_500, mode="dstar", speech=("orc_zugzug", 0.0), start_s=1.30, id=dict(my="ORC03", ur="CQCQCQ")),
    dict(name="dmr2", offset_hz=12_500, mode="dmr", speech=("nasa_houston", 6.0), start_s=0.45, id=dict(src=1002002, dst=2002, cc=7, slot=2)),
    dict(name="nxdn2", offset_hz=37_500, mode="nxdn96", speech=("orc_testing", 5.0), start_s=0.70, id=dict(src=3002, dst=4002, ran=12)),
    dict(name="p252", offset_hz=62_500, mode="p25", speech=("nasa_smallstep", 6.0), start_s=0.95, id=dict(nac="2B2", tgid=502, src=700202)),
    dict(name="ysf2", offset_hz=87_500, mode="ysf", speech=("orc_noproblem", 5.0), start_s=1.20, id=dict(my="ORC02", ur="ORC01")),
    dict(name="dstar2", offset_hz=112_500, mode="dstar", speech=("nasa_eagle", 0.5), start_s=0.35, id=dict(my="ORC04", ur="ORC03")),
]


def wsl_path(p):
    p = Path(p).resolve()
    return f"/mnt/{p.drive[0].lower()}{p.as_posix()[2:]}"


def cut_speech(kit, recording, start_s, out):
    pcm = np.fromfile(Path(kit) / "audio" / f"{recording}.raw", np.int16)
    first, count = int(start_s * SPEECH_RATE), int(round(SPEECH_S * SPEECH_RATE))
    if first + count > len(pcm):
        raise SystemExit(f"refused: {recording} has no {SPEECH_S} s from {start_s} s")
    pcm[first:first + count].tofile(out)


def encode(kit, mode, raw, out, *extra):
    cmd = ["wsl", "-d", "Ubuntu", "--exec", wsl_path(Path(kit) / "wrapper" / "orc_voice_enc"), mode, wsl_path(raw), wsl_path(out), *map(str, extra)]
    subprocess.run(cmd, check=True, capture_output=True)
    return Path(out).read_text()


def baseband(station, kit, work):
    """48 kS/s complex baseband of one station's call."""
    name, mode, who = station["name"], station["mode"], station["id"]
    raw, enc = work / f"{name}.raw", work / f"{name}.enc"
    cut_speech(kit, *station["speech"], raw)
    if mode.startswith("nxdn"):
        words = encode(kit, "dmr", raw, enc).split()
        words = [bytes.fromhex(w) for w in words[:len(words) // 16 * 16]]
        rate = int(mode[4:])
        return nxdn_gen.modulate(rate, nxdn_gen.build(rate, words, who["src"], who["dst"], who["ran"]))
    extra = {"p25": lambda: (who["nac"], who["tgid"], who["src"]), "ysf": lambda: (who["my"], who["ur"]),
             "dstar": lambda: (who["my"],)}.get(mode, lambda: ())()
    text = encode(kit, mode, raw, enc, *extra)
    argv = [mode, "in", "out"]
    for key in ("src", "dst", "cc", "slot", "my", "ur"):
        if mode in ("dmr", "dstar") and key in who:
            argv += [f"--{key}", str(who[key])]
    bb, _ = dv_modes.build(mode, text, dv_modes.parser().parse_args(argv))
    return bb


def scan_strings():
    channels = [(PLAYBACK_LO_HZ + s["offset_hz"], s["mode"]) for s in sorted(STATIONS, key=lambda s: s["offset_hz"])]
    return dict(range=f"RTL_DV RANGE {channels[0][0] / 1e6:.4f} {channels[-1][0] / 1e6:.4f} 25",
                plan="RTL_DV PLAN " + ",".join(f"{hz / 1e6:.4f}:{mode}" for hz, mode in channels))


def build(a):
    out = inject.outside_repository(a.out)
    out.mkdir(parents=True, exist_ok=True)
    calls = []
    for s in STATIONS:
        bb = baseband(s, a.kit, out)
        calls.append(dict(baseband=bb, offset_hz=s["offset_hz"], start_s=s["start_s"], snr_db=a.snr_db, name=s["name"]))
        print(f"{s['name']:7s} {len(bb) / 48000:.2f} s", flush=True)
    if a.background:
        d = np.load(a.background, allow_pickle=False)
        if json.loads(str(d["label"])).get("fs") != inject.FS:
            raise SystemExit(f"refused: the background is not at {inject.FS} S/s")
        bg, source = d["background"], str(a.background)
    else:
        r, n = np.random.default_rng(1), inject.MAX_SAMPLES
        bg, source = (r.standard_normal(n) + 1j * r.standard_normal(n)).astype(np.complex64), "synthetic noise, seed 1"
    iq, label = inject.mix(bg, calls, a.bg_dbfs)
    for c, s in zip(label["calls"], sorted_like(calls)):
        c.update(mode=s["mode"], channel_hz=PLAYBACK_LO_HZ + s["offset_hz"], identity=s["id"], speech=list(s["speech"]))
    label.update(background=source, scan=scan_strings())
    np.savez(out / "mix.npz", iq=iq, label=json.dumps(label))
    (out / "truth.json").write_text(json.dumps(label, indent=1))
    print(f"mix.npz: {label['seconds']} s, {len(calls)} stations, peak {20 * np.log10(label['peak']):+.1f} dBFS, background: {source}")
    for key, value in label["scan"].items():
        print(f"{key}: {value}")


def sorted_like(calls):
    by_name = {s["name"]: s for s in STATIONS}
    return [by_name[c["name"]] for c in calls]


def cut_out(iq, truth, fs=inject.FS):
    """One station back out of the mixed buffer: 48 kS/s, its own carrier at zero, unit amplitude."""
    x = (iq[0::2].astype(np.float64) + 1j * iq[1::2]) / 32767
    x *= np.exp(-2j * np.pi * truth["offset_hz"] * np.arange(len(x)) / fs)
    y = resample_poly(x, 2, 25)                       # 600 -> 48 kS/s
    y = fftconvolve(y, firwin(255, 8000, fs=48000), mode="same")
    first = max(int((truth["start_s"] - 0.1) * 48000), 0)
    last = int((truth["start_s"] + truth["seconds"] + 0.1) * 48000)
    return (y[first:last] / truth["amplitude"]).astype(np.complex64)


def extract(a):
    out = inject.outside_repository(a.out)
    d = np.load(out / "mix.npz", allow_pickle=False)
    label = json.loads(str(d["label"]))
    check = out / "check"
    check.mkdir(exist_ok=True)
    rows = []
    for t in label["calls"]:
        y, stem = cut_out(d["iq"], t), check / t["name"]
        y.tofile(f"{stem}.cf32")
        np.savez(f"{stem}.npz", baseband=y, label="{}")
        np.rint(np.clip(np.column_stack((y.real, y.imag)), -1.99, 1.99) * 16000).astype("<i2").tofile(f"{stem}.cs16")
        cu8_loopback.to_cu8(y).tofile(f"{stem}.cu8")
        rows.append(f"{t['name']} {t['mode']} {t['channel_hz']}")
    (check / "list.txt").write_text("\n".join(rows) + "\n", newline="\n")
    print(f"{len(rows)} stations cut out to {check}")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    b = sub.add_parser("build"); b.add_argument("--kit", required=True); b.add_argument("--out", required=True, type=Path)
    b.add_argument("--background"); b.add_argument("--snr-db", type=float, default=25.0); b.add_argument("--bg-dbfs", type=float, default=-30.0)
    e = sub.add_parser("extract"); e.add_argument("out", type=Path)
    a = ap.parse_args(argv)
    try:
        {"build": build, "extract": extract}[a.command](a)
    except inject.Refused as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
