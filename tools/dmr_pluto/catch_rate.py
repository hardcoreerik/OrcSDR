#!/usr/bin/env python3
"""How often does the Tab5 range sweep catch a short DMR call? CABLE ONLY, same wiring rules as pluto_tx.py.

For each trial: wait until the scan is not holding, wait a random time (longer than one pass, so the call starts anywhere in the sweep),
put exactly one synthetic call of a chosen length on the cable, then see whether the scanner's hold counter rose. Trial lengths are
shuffled. The Tab5 is only asked for status while a call is on the air; its scan plan and splash gate are restored at the end.

  python catch_rate.py --port COM17 --key <ui key file> --trials 30 --atten-db 60 --physical-pad-db 30 \
      --wiring "TX1 -> 30 dB pad -> cable -> RTL-SDR on the Tab5" --yes-conducted-no-antenna --out catch.jsonl
"""
import collections
import argparse, json, math, random, re, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import chip_fir, dmr_gen, pluto_tx, stream_tx

SUPERFRAMES = (1, 3, 7, 15)       # 1.32, 2.04, 3.48 and 6.36 s on the air
GAP_S = 0.5                       # silence after the call in the repeating buffer: it is switched off inside this gap
AFTER_S = 3.0                     # time after the call in which a late hold still counts


def wilson(k, n, z=1.96):
    """95 % interval for k successes in n trials."""
    if not n:
        return 0.0, 1.0
    p, d = k / n, 1 + z * z / n
    mid, half = (p + z * z / (2 * n)) / d, z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return max(0.0, mid - half), min(1.0, mid + half)


def summarise(rows):
    out = []
    for secs in sorted({r["call_s"] for r in rows}):
        g = [r for r in rows if r["call_s"] == secs]
        k, ids = sum(r["caught"] for r in g), sum(r["identified"] for r in g)
        lo, hi = wilson(k, len(g))
        out.append(dict(call_s=secs, trials=len(g), caught=k, identified=ids, ci95=[round(lo, 2), round(hi, 2)]))
    return out


def kv(line):
    return dict(re.findall(r"(\w+)=(\S+)", line))


class Poller(threading.Thread):
    """Owns the serial port while running: asks RTL_DV STATUS about once a second and keeps every complete answer."""

    def __init__(self, tab):
        super().__init__(daemon=True)
        self.tab, self.samples, self.stop, self.error = tab, [], threading.Event(), None
        self.recent = collections.deque(maxlen=12)       # the last serial lines, for when no status comes

    def run(self):
        try:
            while not self.stop.is_set():
                asked = time.monotonic()
                self.tab.serial.reset_input_buffer()
                self.tab.send("RTL_DV STATUS")
                ui = status = None
                while time.monotonic() - asked < 1.5 and not (ui and status):
                    line = self.tab.serial.readline().decode("utf-8", "replace").strip()
                    if line:
                        self.recent.append(line[:200])
                    if line.startswith("RTL_DV_UI "):
                        ui = kv(line)
                    elif line.startswith("RTL_DV_STATUS "):
                        status = kv(line)
                if ui and status and all(k in ui for k in ("scan", "holds", "visited")) and all(k in status for k in ("ch_hz", "dmr_ev", "dmr_id", "ring_drops")):
                    self.samples.append(dict(t=asked, phase=ui["scan"], holds=int(ui["holds"]), visited=int(ui["visited"]), ch_hz=int(status["ch_hz"]),
                                             dmr_ev=int(status["dmr_ev"]), dmr_id=int(status["dmr_id"]), ring_drops=int(status["ring_drops"])))
                self.stop.wait(max(0.0, asked + 0.8 - time.monotonic()))
        except Exception as e:
            self.error = e

    def after(self, t, timeout=15.0):
        """The first complete answer asked for after time t."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.error:
                raise RuntimeError(f"serial poller failed: {self.error}")
            for s in self.samples[-5:]:
                if s["t"] >= t:
                    return s
            time.sleep(0.1)
        raise RuntimeError("no complete status from the Tab5; last serial lines: " + " | ".join(self.recent))


def command(tab, cmd, window=1.5):
    if not cmd.endswith("STATUS") or (cmd.startswith("RTL_DV ") and cmd != "RTL_DV STATUS"):   # only the plain status needs no sign-in
        for attempt in range(4):                       # a log line merged into the reply loses it: ask again
            try:
                tab.serial.reset_input_buffer()
                tab.authenticate(create_key=False)
                break
            except TimeoutError:
                if attempt == 3:
                    raise
    tab.serial.reset_input_buffer()
    tab.send(cmd)
    end, lines = time.monotonic() + window, []
    while time.monotonic() < end:
        line = tab.serial.readline().decode("utf-8", "replace").strip()
        if line.startswith("RTL_"):
            lines.append(line)
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True); ap.add_argument("--key", required=True, type=Path); ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--trials", type=int, default=30, help="per call length")
    ap.add_argument("--channel-hz", type=float, default=445.0e6); ap.add_argument("--range", default="444.95 445.05 12.5")
    ap.add_argument("--atten-db", type=float, default=60.0); ap.add_argument("--physical-pad-db", type=float, required=True)
    ap.add_argument("--wiring", required=True); ap.add_argument("--yes-conducted-no-antenna", action="store_true")
    ap.add_argument("--uri", default="ip:192.168.2.1"); ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--frames", default=str(HERE / "test_frames_18.txt"))
    ap.add_argument("--reuse", choices=("on", "off", "judge"), default="off", help="RTL_DV REUSE: sweep inside the captured window without retuning; judge also passes quiet channels")
    a = ap.parse_args()
    if not a.yes_conducted_no_antenna:
        sys.exit("refused: pass --yes-conducted-no-antenna. TX1 goes through a cable and attenuation to the receiver, never to an antenna.")
    level = pluto_tx.PA_DBM - a.atten_db - pluto_tx.BACKOFF_DB - a.physical_pad_db
    if a.atten_db < pluto_tx.MIN_ATTEN_DB or level > -20.0:
        sys.exit(f"refused: attenuation {a.atten_db} dB / expected {level:.1f} dBm at the receiver is outside the limits")

    frames = dmr_gen.read_frames(a.frames)
    fs, calls = chip_fir.RATE, {}
    for n in SUPERFRAMES:
        dibits, label = dmr_gen.build_call(frames, 4106008, 6011885, 8, 1, n)
        iq = pluto_tx.build_buffer(dmr_gen.modulate48(dibits), chip_fir.DEFAULT_OFFSET_HZ, GAP_S, fs=fs)
        if len(iq) * 2 > stream_tx.CYCLIC_LIMIT_BYTES:
            sys.exit(f"refused: the {label['seconds']} s call does not fit a repeating buffer")
        calls[n] = (iq, label["seconds"])
    plan = [n for n in SUPERFRAMES for _ in range(a.trials)]
    rng = random.Random(a.seed); rng.shuffle(plan)
    print(f"{len(plan)} trials, about {level:.0f} dBm at the receiver (estimate), calls of {[calls[n][1] for n in SUPERFRAMES]} s", flush=True)

    from help_media import Tab5
    sys.path.insert(0, r"F:\Ai\OrcAnomaly")
    from siggen.radio import Pluto
    import adi

    tab = Tab5(a.port, a.key); tab.authenticate(create_key=False)
    radio = sdr = poller = None
    preset, rows = None, []
    try:
        command(tab, "RTL_SPLASH_GATE OFF"); time.sleep(8)
        command(tab, "RTL_UI OPEN DIGITAL_VOICE", 3); time.sleep(8)
        for _ in range(5):
            ui = next((kv(l) for l in command(tab, "RTL_DV STATUS") if l.startswith("RTL_DV_UI ")), {})
            if "opt" in ui:
                preset = ui["opt"].split("/")[0]
                break
        if preset is None:
            raise RuntimeError("could not read the scan plan to restore")
        command(tab, "RTL_DV SCAN STOP", 2)
        range_reply = command(tab, f"RTL_DV RANGE {a.range}")
        if not any(l.startswith("RTL_DV_RANGE_OK") for l in range_reply):
            raise RuntimeError(f"the Tab5 rejected RTL_DV RANGE {a.range}: {range_reply}")
        want = f"RTL_DV_REUSE enabled={0 if a.reuse == 'off' else 1} judge={1 if a.reuse == 'judge' else 0}"
        if not any(l.startswith(want) for l in command(tab, f"RTL_DV REUSE {a.reuse.upper()}")) and a.reuse != "off":
            raise RuntimeError(f"the Tab5 did not accept RTL_DV REUSE {a.reuse.upper()} (older firmware?)")
        for line in command(tab, "RTL_DV ACQ STATUS"):      # which acquisition path and driver settings this run used
            if line.startswith("RTL_DV_ACQ"):
                print(line, flush=True)
        radio = Pluto(a.uri, pluto_tx.FS, pluto_tx.TUNE_RANGE, pluto_tx.MIN_ATTEN_DB, tx_buffer_bytes=max(len(c[0]) for c in calls.values()) * 2)
        radio.retune(a.channel_hz - chip_fir.DEFAULT_OFFSET_HZ)
        sdr = adi.ad9361(a.uri)
        chip_fir.enter(radio, sdr)
        stream_tx.require_full_dac_rate(radio, fs)
        radio.set_cyclic_bound_s(15)
        for _ in range(8):
            reply = [l for l in command(tab, "RTL_DV SCAN START", 2) if l.startswith("RTL_DV_SCAN")]
            if reply and "REFUSED" not in reply[0]:
                break
            time.sleep(3)
        else:
            raise RuntimeError("the scan did not start")
        poller = Poller(tab); poller.start()
        time.sleep(15)                                  # the sweep learns its floor
        with open(a.out, "a") as log:
            for i, n in enumerate(plan):
                iq, secs = calls[n]
                while True:
                    free = poller.after(time.monotonic())
                    limit = time.monotonic() + 60
                    while "hold" in free["phase"].lower():
                        if time.monotonic() > limit:
                            raise RuntimeError("the scan has been holding for 60 s with nothing on the air")
                        free = poller.after(time.monotonic())
                    time.sleep(rng.uniform(0.0, 7.0))
                    before = poller.after(time.monotonic())
                    if "hold" not in before["phase"].lower():
                        break
                on = time.monotonic()
                radio.transmit(iq, a.atten_db)
                result = radio.hold(secs + 0.2)
                radio.silence()
                off = time.monotonic()
                time.sleep(AFTER_S)
                end = poller.after(time.monotonic())
                seen = [s for s in poller.samples if on <= s["t"] <= end["t"]]
                first = next((s for s in seen if s["holds"] > before["holds"]), None)
                row = dict(trial=i, call_s=secs, on_air_s=round(off - on, 2), caught=int(end["holds"] > before["holds"]),
                           identified=int(end["dmr_id"] > before["dmr_id"]), dmr_ev=end["dmr_ev"] - before["dmr_ev"],
                           holds=end["holds"] - before["holds"], idle_holds=before["holds"] - free["holds"],
                           seen_s=round(first["t"] - on, 1) if first else None,
                           hold_hz=sorted({s["ch_hz"] for s in seen if "hold" in s["phase"].lower()}),
                           ms_per_visit=round(1000 * (before["t"] - free["t"]) / (before["visited"] - free["visited"])) if before["visited"] > free["visited"] else None,
                           ring_drops=end["ring_drops"] - before["ring_drops"], tx_completed=result["completed"], atten_db=a.atten_db, reuse=a.reuse)
                rows.append(row)
                log.write(json.dumps(row) + "\n"); log.flush()
                print(json.dumps(row), flush=True)
    finally:
        if radio is not None:
            radio.silence()
            if sdr is not None:
                try:
                    chip_fir.leave(radio, sdr, pluto_tx.FS); print("rate and filter restored")
                except Exception as e:
                    print("WARNING: rate/filter not restored (a Pluto reboot clears it):", e)
            radio.close(); print("transmitter silenced")
        if poller is not None:
            poller.stop.set(); poller.join(5)
        try:
            for step_name, fn in [
                ("RTL_DV REUSE OFF", lambda: print([l for l in command(tab, "RTL_DV REUSE OFF") if l.startswith("RTL_DV_REUSE")])),
                ("RTL_DV SCAN STOP", lambda: command(tab, "RTL_DV SCAN STOP")),
                ("RTL_DV PRESET", (lambda: command(tab, f"RTL_DV PRESET {preset}")) if preset is not None else None),
                ("RTL_SPLASH_GATE ON", lambda: print([l for l in command(tab, "RTL_SPLASH_GATE ON") if "SPLASH" in l])),
            ]:
                if fn is None:
                    continue
                try:
                    fn()
                except Exception as e:
                    print(f"WARNING: cleanup step {step_name} failed: {e}", flush=True)
        finally:
            tab.close()
        print(json.dumps(summarise(rows), indent=1))


if __name__ == "__main__":
    main()
