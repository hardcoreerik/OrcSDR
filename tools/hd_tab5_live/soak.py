"""Measure live HD playback on the FM dashboard. No RF/audio recording."""
import argparse
from pathlib import Path
import re
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from help_media import Tab5


def fields(line):
    if line.startswith("RTL_FM_HD "):
        # Everything from station name onward can contain broadcast text.
        line = line.partition(" name=")[0]
    return dict(re.findall(r"\b(\w+)=([^ ]+)", line))


def run(c, log, seconds, navigation=False, manual=False):
    start = time.monotonic()
    faults = set()
    monitoring = False

    def receive(duration, prefix=None):
        end = time.monotonic() + duration
        while time.monotonic() < end:
            line = c.serial.readline().decode(errors="replace").strip()
            if line.startswith(("HD_", "RTL_FM_HD", "RTL_UI_", "RTL_SIGNAL_STATUS",
                                "RTL_HEALTH_STATUS", "RTL_VOLUME_", "RTL_SOUND_",
                                "RTL_START ", "RTL_STOP_RESULT", "RTL_DRIVER_STATUS")):
                print(f"{time.monotonic()-start:.3f} {line}", file=log, flush=True)
                if monitoring and line.startswith(("HD_FAIL ", "HD_STOP ", "HD_INVALID ",
                                                   "HD_ERASURE ", "HD_TRANSPORT ")):
                    faults.add(line.split()[0])
                if monitoring and line.startswith("HD_INPUT "):
                    counters = fields(line)
                    if int(counters["lost"]) or int(counters["bad"]):
                        faults.add("HD_INPUT")
                if prefix and line.startswith(prefix):
                    return fields(line)
        if prefix:
            raise TimeoutError(prefix)

    def query(command, prefix):
        c.send(command)
        try:
            return receive(3, prefix)
        except TimeoutError:
            print(f"{time.monotonic()-start:.3f} TEST_TIMEOUT {prefix}", file=log, flush=True)
            if command not in ("RTL_FM HD STATUS", "RTL_HEALTH", "RTL_UI STATUS",
                               "RTL_SIGNAL", "RTL_DRIVER STATUS"):
                raise
            c.authenticate(create_key=False)
            c.send(command)
            return receive(4, prefix)

    def ui():
        return query("RTL_UI STATUS", "RTL_UI_STATUS")

    def status(action="STATUS"):
        # Never repeat a control action if a diagnostic line damaged its reply.
        required = ("busy", "live", "hd", "hz", "frames", "gaps", "erased", "rejected")
        for attempt in range(2):
            row = query("RTL_FM HD " + (action if not attempt else "STATUS"), "RTL_FM_HD ")
            if all(row.get(k, "").isdecimal() for k in required):
                return row
            print(f"{time.monotonic()-start:.3f} TEST_MALFORMED hd_status", file=log, flush=True)
        raise RuntimeError("Malformed HD status after read-only retry")

    original = ui()
    if original.get("screen") != "fm" or original.get("audio_enabled") != "0":
        raise RuntimeError("Start with the FM dashboard muted")
    if status()["busy"] != "0":
        raise RuntimeError("HD receiver already busy")
    deadline = time.monotonic() + 25
    while query("RTL_DRIVER STATUS", "RTL_DRIVER_STATUS")["state"] != "STREAMING":
        if time.monotonic() >= deadline:
            raise RuntimeError("SDR never reached STREAMING before test")
        receive(1)
    original = ui()
    if original.get("screen") != "fm" or original.get("audio_enabled") != "0":
        raise RuntimeError("Dashboard changed during startup")
    volume = int(original["volume"])
    try:
        query("RTL_VOLUME 0", "RTL_VOLUME_OK")
        if ui()["volume"] != "0":
            raise RuntimeError("volume did not reach zero")
        monitoring = True
        enabled = time.monotonic()
        query("RTL_SOUND ON", "RTL_SOUND_OK")
        receive(1)
        query("RTL_SIGNAL", "RTL_SIGNAL_STATUS")
        query("RTL_HEALTH", "RTL_HEALTH_STATUS")
        query("RTL_DRIVER STATUS", "RTL_DRIVER_STATUS")
        row = status()
        if manual and row["busy"] == "0":
            row = status("1")
        # A passive start must never help the receiver acquire HD1.
        while row["busy"] == "0":
            if time.monotonic()-enabled >= 10:
                raise RuntimeError("No manual start" if manual else "No automatic HD start")
            receive(.25)
            row = status()
        if row["hd"] != "1" or row["hz"] != original["frequency_hz"]:
            raise RuntimeError("Unexpected starting service or frequency")
        mode = "manual" if manual else "automatic"
        print(f"{time.monotonic()-start:.3f} TEST_START mode={mode}",file=log,flush=True)
        begin = time.monotonic()
        switched = False
        seen = set()
        next_sample = 0
        lost = False
        previous_frames = 0
        next_nav = 20
        nav_step = 0
        # Centers of the six integrated FM tabs. End on Listen.
        tabs = [955, 745, 532, 319, 1171, 105]
        progress_at = begin
        while (elapsed := time.monotonic()-begin) < seconds:
            if not switched and elapsed >= seconds/2:
                if "1" not in seen:
                    raise RuntimeError("HD1 never became live")
                status("2")
                switched = True
            if navigation and elapsed >= next_nav and nav_step < 2*len(tabs):
                # Repeat the active service, then navigate without retuning.
                previous = status()
                if previous["live"] != "1":
                    lost = True
                else:
                    # During a handoff "hd" describes the samples still
                    # playing. Re-select the requested service, never the old one.
                    status("2" if switched else "1")
                    before = time.monotonic()
                    query(f"RTL_UI TAP {tabs[nav_step%len(tabs)]} 675", "RTL_UI_TAP_OK")
                    print(f"{time.monotonic()-start:.3f} TEST_NAV tab={nav_step%len(tabs)} "
                          f"ack_ms={round((time.monotonic()-before)*1000)}", file=log, flush=True)
                    if nav_step % len(tabs) == 0:
                        # Exercise both the actual HD page buttons and named controls.
                        x = 640 if switched else 224
                        before = time.monotonic()
                        query(f"RTL_UI TAP {x} 560", "RTL_UI_TAP_OK")
                        print(f"{time.monotonic()-start:.3f} TEST_BUTTON program={1+int(switched)} "
                              f"ack_ms={round((time.monotonic()-before)*1000)}", file=log, flush=True)
                    if ui()["screen"] != "fm":
                        raise RuntimeError("left FM dashboard during navigation")
                nav_step += 1
                next_nav += 22
            row = status()
            frames = int(row["frames"])
            if frames < previous_frames:
                lost = True
            if frames != previous_frames:
                progress_at = time.monotonic()
                previous_frames = frames
            if time.monotonic()-progress_at > (6 if frames else 18):
                lost = True
            if switched and elapsed >= seconds/2 + 12 and row.get("hd") != "2":
                lost = True
            if row["hz"] != original["frequency_hz"] or (not switched and row["hd"] != "1"):
                lost = True
            # The requested program can lead the speaker during a handoff.
            expected = "2" if switched else "1"
            if "requested" in row and row["requested"] != expected:
                lost = True
            speaker = row["hd"] if row["live"] == "1" else "0"
            if "speaker_hd" in row and row["speaker_hd"] != speaker:
                lost = True
            if row["live"] == "1":
                if not seen:
                    print(f"{time.monotonic()-start:.3f} TEST_ACQUIRED mode={mode} "
                          f"elapsed_ms={round((time.monotonic()-enabled)*1000)}",file=log,flush=True)
                seen.add(row["hd"])
            elif seen:
                lost = True
            if (row["busy"] == "0" or int(row["gaps"]) or
                    int(row.get("erased", 0)) or int(row.get("rejected", 0))):
                # Mark the run degraded even when the PCM clock stays continuous.
                lost = True
            if elapsed >= next_sample:
                print(round(elapsed), row["hd"], row["live"], row["frames"], row["gaps"])
                query("RTL_HEALTH", "RTL_HEALTH_STATUS")
                next_sample += 30
            if row["busy"] == "0":
                break
            receive(1)
        if navigation and nav_step != 2*len(tabs):
            lost = True
        last = status()
        query("RTL_DRIVER STATUS", "RTL_DRIVER_STATUS")
        if (faults or lost or seen != {"1","2"} or last["live"] != "1" or last["hd"] != "2"
                or any(int(last.get(k, 0)) for k in ("gaps", "erased", "rejected"))):
            raise RuntimeError("Stream continuity check failed")
    finally:
        monitoring = False
        query("RTL_SOUND OFF", "RTL_SOUND_OK")
        receive(1)
        if ui()["audio_enabled"] != "0":
            raise RuntimeError("mute not confirmed, leaving volume at zero")
        deadline = time.monotonic() + 5
        while status()["busy"] != "0":
            if time.monotonic() >= deadline:
                status("STOP")
                raise RuntimeError("mute failed to stop HD, leaving volume at zero")
            receive(.2)
        query(f"RTL_VOLUME {volume}", "RTL_VOLUME_OK")
        restored = ui()
        print("restored", restored["volume"], restored["audio_enabled"])
        if restored["volume"] != str(volume) or restored["audio_enabled"] != "0":
            raise RuntimeError("audio settings not restored")


def observe(client, log, seconds):
    """Read status without changing the receiver, even during audible playback."""
    start = poll = health = time.monotonic()
    samples = live = 0
    while (now := time.monotonic()) - start < seconds:
        if now >= poll:
            client.send("RTL_FM HD STATUS")
            poll = now + 2
        if now >= health:
            client.send("RTL_SIGNAL")
            client.send("RTL_HEALTH")
            health = now + 15
        line = client.serial.readline().decode(errors="replace").strip()
        if line.startswith("RTL_FM_HD "):
            line = line.partition(" name=")[0]
            samples += 1
            live += " live=1 " in line
        elif not line.startswith(("HD_START ", "HD_STOP ", "HD_NO_LOCK ", "HD_LIVE ",
                                  "HD_FAIL ", "HD_INPUT ", "RTL_MAIN_STALL ",
                                  "RTL_SIGNAL_STATUS ", "RTL_HEALTH_STATUS ")):
            continue
        print(f"{now-start:.3f} {line}", file=log, flush=True)
    if not samples:
        raise RuntimeError("No HD status samples")
    print(f"Observed {live}/{samples} live status samples. Diagnostic only.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--pairing-key", type=Path, required=True)
    parser.add_argument("--seconds", type=int, default=300)
    parser.add_argument("--log", type=Path, required=True)
    parser.add_argument("--navigation", action="store_true")
    parser.add_argument("--manual", action="store_true",
                        help="Allow an explicit HD1 request for decoder diagnostics")
    parser.add_argument("--observe", action="store_true",
                        help="Read status only, leaving volume, tuning and service unchanged")
    args = parser.parse_args()
    if args.observe and (args.navigation or args.manual):
        parser.error("--observe cannot control the receiver")
    if args.navigation and args.seconds < 270:
        parser.error("navigation sequence needs at least 270 seconds")
    with args.log.open("x") as log:
        client = Tab5(args.port, args.pairing_key)
        try:
            client.authenticate(create_key=False)
            if args.observe:
                observe(client, log, args.seconds)
            else:
                run(client, log, args.seconds, args.navigation, args.manual)
        finally:
            client.close()
