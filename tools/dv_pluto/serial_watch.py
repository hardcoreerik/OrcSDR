#!/usr/bin/env python3
"""Continuous, read-only serial log of a Tab5 during a digital-voice bench run.

Every line the device prints is kept with a timestamp. The only commands sent are
three status queries. Nothing is filtered out: the earlier bench script kept the
status rows only, and the lines that explain a receiver stop were lost.

Opening the Tab5's USB Serial/JTAG port can reset it, even with DTR and RTS low.
Start this first, wait for boot, and set the receiver up on the screen afterwards.

The log can hold network names and radio identities: keep it outside any repository.
"""
from __future__ import annotations

import argparse
import re
import sys
import time
from pathlib import Path

QUERIES = ("RTL_DV STATUS", "RTL_DV AUDIO STATUS", "RTL_DRIVER STATUS")
FORBIDDEN_PORTS = {"COM39"}  # the owner's baseline unit
EVENT_PREFIXES = (
    "RTL_STOP", "RTL_START", "RTL_STREAM_STALL", "RTL_HOTPLUG", "RTL_SDR_PROBE",
    "RTL_BIAS_TEE", "RTL_RADIO_PAUSE", "RTL_SETUP_PAUSE", "RTL_WIFI_", "RTL_MAIN_STALL",
    "rst:", "Guru Meditation", "abort()",
)
# status lines that begin with one of the prefixes but carry no event
NOT_EVENTS = ("RTL_WIFI_COEX", "RTL_WIFI_DMA")
WATCHED = {
    "RTL_DRIVER_STATUS": ("state",),
    "RTL_DV_STATUS": ("link", "epoch", "gaps", "loss"),
}
COUNTERS = {"RTL_DRIVER_STATUS": "blocks", "RTL_DV_STATUS": "blocks"}


def check_port(port: str) -> str:
    name = port.strip().upper().replace("\\\\.\\", "")
    if not name:
        raise ValueError("name the port; it is never auto-detected")
    if name in FORBIDDEN_PORTS:
        raise ValueError(f"{name} is the baseline unit and is not to be opened")
    return port.strip()


def check_output(path: Path) -> Path:
    path = path.resolve()
    for parent in (path, *path.parents):
        if (parent / ".git").exists():
            raise ValueError(f"{path} is inside a repository ({parent}); logs stay private")
    return path


class Events:
    """Picks out stop, start and state changes from the full line stream."""

    def __init__(self) -> None:
        self.last: dict[tuple[str, str], str] = {}
        self.count: dict[str, int] = {}

    def feed(self, line: str) -> list[str]:
        found = []
        if line.startswith(EVENT_PREFIXES) and not line.startswith(NOT_EVENTS):
            found.append(line)
        head = line.split(" ", 1)[0]
        if head in WATCHED:
            values = dict(re.findall(r"(\w+)=(\S+)", line))
            for key in WATCHED[head]:
                if key not in values:
                    continue
                old = self.last.get((head, key))
                if old is not None and old != values[key]:
                    found.append(f"{head} {key} {old} -> {values[key]}")
                self.last[(head, key)] = values[key]
            counter = COUNTERS[head]
            if values.get(counter, "").isdigit():
                now = int(values[counter])
                if now < self.count.get(head, 0):
                    found.append(f"{head} {counter} reset {self.count[head]} -> {now}")
                self.count[head] = now
        return found


def watch(port, log, say, clock=time.time, seconds: float = 0, interval: float = 3.0,
          tick=None, events: Events | None = None) -> int:
    """Runs until `seconds` have passed (0: until interrupted). Returns the event count."""
    events, pending, total = events or Events(), b"", 0
    start = clock()
    due, queue = start, []

    def record(text: str, stamp: float) -> None:
        log.write(f"{stamp:.3f}\t{text}\n")
        log.flush()

    def take(raw: bytes) -> None:
        nonlocal total
        line = raw.decode("utf-8", "replace").rstrip("\r")
        if not line:
            return
        stamp = clock()
        record(line, stamp)
        for event in events.feed(line):
            total += 1
            say(f"{stamp - start:8.1f}s  {event}")

    try:
        while not seconds or clock() - start < seconds:
            if tick is not None and tick(record) is False:
                break
            now = clock()
            if interval > 0 and now >= due and not queue:
                queue, due = list(QUERIES), now + interval
                next_send = now
            if queue and now >= next_send:
                command = queue.pop(0)
                record("> " + command, now)
                port.write((command + "\n").encode("ascii"))
                next_send = now + 0.3
            pending += port.read(max(1, port.in_waiting))
            *lines, pending = pending.split(b"\n")
            for raw in lines:
                take(raw)
    except KeyboardInterrupt:
        pass
    finally:
        take(pending)
    return total


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", required=True, help="serial port of the test unit, e.g. COM17")
    parser.add_argument("--out", required=True, type=Path, help="new log file, outside any repository")
    parser.add_argument("--seconds", type=float, default=0, help="stop after this long (default: Ctrl+C)")
    parser.add_argument("--interval", type=float, default=3.0, help="status query period; 0 listens only")
    args = parser.parse_args(argv)
    try:
        name, out = check_port(args.port), check_output(args.out)
    except ValueError as error:
        parser.error(str(error))
    import serial

    port = serial.Serial(None, 921600, timeout=0.05, write_timeout=5)
    port.dtr = False
    port.rts = False
    port.port = name
    with out.open("x", encoding="utf-8") as log:
        port.open()
        try:
            total = watch(port, log, lambda text: print(text, flush=True),
                          seconds=args.seconds, interval=args.interval)
        finally:
            port.close()
    print(f"{total} events; full log: {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
