#!/usr/bin/env python3
"""Record-then-mix: capture real RF on the lab Pluto's RX1, add our own digital voice calls to it, and save one repeating buffer that
pluto_tx.py plays back through the cable. The background is identical on every playback and the injected calls are known exactly.

  inject.py capture --rx-lo-hz 444.9e6 --rx-gain 40 --seconds 6.8 --out D:/private/bg.npz     receive only; antenna on RX1
  inject.py mix D:/private/bg.npz --call call.npz:100000:0.5:20 --out D:/private/mix.npz     OFFSET_HZ:START_S:SNR_DB after the file
  pluto_tx.py D:/private/mix.npz --chip-fir --channel-hz 445.0e6 --atten-db 60 ... --dry-run   then the usual cabled transmission

Offsets are from the playback LO, which pluto_tx.py puts --offset-hz (100 kHz) below --channel-hz: offset 100000 is the test channel.
SNR is the injected call's power over the capture's median noise in 12.5 kHz. It does not include the noise of the playback chain or the
receiver under test.

CABLE ONLY, and keep the files private: a capture holds other people's transmissions. Playing it into a cable is a lab test; it must never
reach an antenna. Captures and mixes are refused inside the repository.
"""
import argparse, hashlib, json, math, sys, time
from pathlib import Path
import numpy as np
from scipy.signal import resample_poly, welch

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import chip_fir, pluto_tx, stream_tx

FS = chip_fir.RATE
CHANNEL_HZ = 12_500.0
MAX_OFFSET_HZ = 120_000.0          # the flat part of the 600 kS/s filter, as pluto_tx.py requires for its carrier
RX_FULL_SCALE = 2048.0             # 12-bit receive samples, right-aligned
MAX_SAMPLES = stream_tx.CYCLIC_LIMIT_BYTES // 4 // 8 * 8


class Refused(ValueError):
    pass


def outside_repository(path):
    root = HERE.parent.parent
    if Path(path).resolve().is_relative_to(root):
        raise Refused(f"refused: {path} is inside the repository. Captures hold other people's transmissions: keep them outside it.")
    return Path(path)


def spectrum(x, fs=FS):
    f, p = welch(x, fs, nperseg=4096, return_onesided=False, detrend=False)
    return f, p


def noise_power(x, fs=FS):
    """Median noise power in one 12.5 kHz channel, over the usable part of the band, DC excluded."""
    f, p = spectrum(x, fs)
    use = (np.abs(f) <= MAX_OFFSET_HZ + CHANNEL_HZ) & (np.abs(f) > 2000)
    return float(np.median(p[use]) * CHANNEL_HZ)


def channel_power(x, offset_hz, fs=FS):
    f, p = spectrum(x, fs)
    use = np.abs(f - offset_hz) <= CHANNEL_HZ / 2
    return float(np.sum(p[use]) * (f[1] - f[0]))


def mix(background, calls, bg_dbfs=-30.0, fs=FS):
    """background: complex samples at fs, receive full scale = 1. calls: dicts with baseband (48 kS/s, unit envelope), offset_hz, start_s,
    snr_db, name. Returns (interleaved int16 for the transmitter, label)."""
    n = min(len(background), MAX_SAMPLES) // 8 * 8
    if n < fs // 2:
        raise Refused("refused: the background is shorter than half a second")
    bg = np.asarray(background[:n], np.complex128)
    bg = bg - bg.mean()                                    # the receiver's own DC offset is not part of the air
    rms = float(np.sqrt(np.mean(np.abs(bg) ** 2)))
    noise = noise_power(bg, fs)
    if rms <= 0 or noise <= 0:
        raise Refused("refused: the background is silent (all zeros or constant)")
    scale = 10 ** (bg_dbfs / 20) / rms
    bg *= scale
    noise *= scale * scale
    out, truth = bg.copy(), []
    g = math.gcd(fs, 48000)
    for c in calls:
        x = resample_poly(np.asarray(c["baseband"], np.complex128), fs // g, 48000 // g)
        first = int(round(c["start_s"] * fs))
        if abs(c["offset_hz"]) > MAX_OFFSET_HZ:
            raise Refused(f"refused: offset {c['offset_hz']} Hz is beyond +-{MAX_OFFSET_HZ:.0f} Hz")
        if first < 0 or first + len(x) > n:
            raise Refused(f"refused: {c['name']} ({len(x) / fs:.2f} s from {c['start_s']} s) does not fit in the {n / fs:.2f} s background")
        amplitude = math.sqrt(noise * 10 ** (c["snr_db"] / 10))
        t = np.arange(first, first + len(x)) / fs
        out[first:first + len(x)] += amplitude * x * np.exp(2j * np.pi * c["offset_hz"] * t)
        occupied = 10 * math.log10(max(channel_power(bg[first:first + len(x)], c["offset_hz"], fs), 1e-30) / noise)
        truth.append(dict(name=c["name"], offset_hz=c["offset_hz"], start_s=first / fs, seconds=round(len(x) / fs, 3), snr_db=c["snr_db"],
                          amplitude=amplitude, background_in_channel_db=round(occupied, 1)))
    peak = float(max(np.abs(out.real).max(), np.abs(out.imag).max()))
    if peak > 0.98:
        raise Refused(f"refused: the sum peaks at {20 * math.log10(peak):+.1f} dBFS and would clip; lower --bg-dbfs or the SNR")
    iq = np.empty(2 * n, np.int16)
    iq[0::2] = np.round(out.real * 32767)
    iq[1::2] = np.round(out.imag * 32767)
    label = dict(kind="mixed", fs=fs, seconds=round(n / fs, 3), background_dbfs=bg_dbfs, noise_12k5_dbfs=round(10 * math.log10(noise), 1),
                 peak=peak, calls=truth)
    return iq, label


def parse_call(text):
    try:
        path, offset, start, snr = text.rsplit(":", 3)
        offset, start, snr = float(offset), float(start), float(snr)
    except ValueError:
        raise Refused(f"refused: --call wants FILE:OFFSET_HZ:START_S:SNR_DB, got {text!r}")
    d = np.load(path, allow_pickle=False)
    return dict(baseband=d["baseband"], offset_hz=offset, start_s=start, snr_db=snr, name=Path(path).name)


def capture(a):
    out = outside_repository(a.out)
    n = int(round(a.seconds * FS)) // 8 * 8
    if not FS // 2 <= n <= MAX_SAMPLES:
        raise Refused(f"refused: --seconds must be 0.5 to {MAX_SAMPLES / FS:.2f}, the longest buffer that plays back whole")
    if not pluto_tx.TUNE_RANGE[0] <= a.rx_lo_hz <= pluto_tx.TUNE_RANGE[1]:
        raise Refused("refused: --rx-lo-hz is outside the tuning range")
    sys.path.insert(0, r"F:\Ai\OrcAnomaly")
    from siggen.radio import Pluto            # silences the transmitter on open and on every exit
    import adi
    radio = Pluto(a.uri, pluto_tx.FS, pluto_tx.TUNE_RANGE, pluto_tx.MIN_ATTEN_DB)
    sdr = None
    try:
        radio.retune(a.rx_lo_hz)
        sdr = adi.ad9361(a.uri)
        chip_fir.enter(radio, sdr)
        sdr.rx_enabled_channels = [0]
        sdr.gain_control_mode_chan0 = "manual"
        sdr.rx_hardwaregain_chan0 = a.rx_gain
        sdr.rx_buffer_size = n                # one buffer, so there is no seam inside the capture
        sdr._ctx.set_timeout(int(1000 * (2 * n / FS + 10)))    # it takes seconds to fill; the default timeout gives up first
        time.sleep(1.0)
        sdr.rx()                              # the first buffer may hold samples from before the settings
        raw = np.asarray(sdr.rx())
        sdr.rx_destroy_buffer()
    finally:
        radio.silence()
        if sdr is not None:
            try:
                chip_fir.leave(radio, sdr, pluto_tx.FS); print("rate and filter restored")
            except Exception as e:
                print("WARNING: rate/filter not restored (a Pluto reboot clears it):", e)
        radio.close()
    x = (raw / RX_FULL_SCALE).astype(np.complex64)
    clipped = int(np.sum((np.abs(raw.real) >= 2047) | (np.abs(raw.imag) >= 2047)))
    label = dict(kind="background", fs=FS, rx_lo_hz=a.rx_lo_hz, rx_gain_db=a.rx_gain, seconds=n / FS, utc=int(time.time()), clipped=clipped,
                 rms_dbfs=round(float(10 * np.log10(np.mean(np.abs(x - x.mean()) ** 2) + 1e-30)), 1),
                 noise_12k5_dbfs=round(float(10 * np.log10(noise_power(x - x.mean()) + 1e-30)), 1))
    np.savez(out, background=x, label=json.dumps(label))
    print(json.dumps(label))
    if clipped:
        print(f"WARNING: {clipped} samples clipped at the receiver; lower --rx-gain and capture again")


def do_mix(a):
    out = outside_repository(a.out)
    raw = Path(a.background).read_bytes()
    d = np.load(a.background, allow_pickle=False)
    source = json.loads(str(d["label"]))
    if source.get("fs") != FS:
        raise Refused(f"refused: the background is not at {FS} S/s")
    iq, label = mix(d["background"], [parse_call(c) for c in a.call], a.bg_dbfs)
    label.update(background_sha256=hashlib.sha256(raw).hexdigest(), background_rx_lo_hz=source.get("rx_lo_hz"),
                 background_rx_gain_db=source.get("rx_gain_db"))
    np.savez(out, iq=iq, label=json.dumps(label))
    print(json.dumps(label, indent=1))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    c = sub.add_parser("capture", help="record RX1 (receive only)")
    c.add_argument("--rx-lo-hz", type=float, required=True); c.add_argument("--rx-gain", type=float, default=40.0)
    c.add_argument("--seconds", type=float, default=6.8); c.add_argument("--uri", default="ip:192.168.2.1"); c.add_argument("--out", required=True)
    m = sub.add_parser("mix", help="add calls to a capture")
    m.add_argument("background"); m.add_argument("--call", action="append", required=True, help="FILE:OFFSET_HZ:START_S:SNR_DB, repeatable")
    m.add_argument("--bg-dbfs", type=float, default=-30.0, help="background RMS on the transmitter, dB below full scale")
    m.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    try:
        {"capture": capture, "mix": do_mix}[a.command](a)
    except Refused as e:
        sys.exit(str(e))


if __name__ == "__main__":
    main()
