#!/usr/bin/env python3
"""macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-pocsag-validation.ps1."""

from __future__ import annotations

import argparse
import datetime as dt
import re
import sys
import time
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "tools"))
from orcsdr_serial import DEFAULT_PAIRING_KEY, OrcSerial, resolve_port  # noqa: E402

DEFAULT_FREQS = [454025000, 454225000, 454350000, 929612500, 929662500, 929937500, 152240000]
LOCK_LABELS = {0: "no_signal", 1: "searching", 2: "locked", 3: "lost"}
# Acquisition quality ranking (enum puts lost=3 above locked=2).
LOCK_QUALITY = {0: 0, 1: 1, 3: 2, 2: 3}


def get_field(line: str, name: str) -> str:
    m = re.search(rf"(?:^| ){re.escape(name)}=([^ ]+)", line)
    if not m:
        raise RuntimeError(f"Missing {name} in status: {line}")
    return m.group(1).strip('"')


@dataclass
class PocsagStatus:
    raw: str
    lock: int
    baud: int
    inverted: int
    frequency_hz: int
    scanning: int
    batches: int
    codewords: int
    valid: int
    corrected: int
    uncorrectable: int
    messages: int


def main() -> int:
    parser = argparse.ArgumentParser(description="Run POCSAG survey/validation against an OrcSDR board.")
    parser.add_argument("--port", "-p", default=None)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--scan-list-path", default=None)
    parser.add_argument("--frequency-hz", type=int, action="append", default=None)
    parser.add_argument("--dwell-seconds", type=int, default=15)
    parser.add_argument("--skip-discovery-scan", action="store_true")
    parser.add_argument("--scan-timeout-seconds", type=int, default=90)
    parser.add_argument("--restore-frequency-hz", type=int, default=152007500)
    parser.add_argument("--pairing-key", default=str(DEFAULT_PAIRING_KEY))
    parser.add_argument("--log-path", default=None)
    args = parser.parse_args()

    port = resolve_port(args.port)
    freqs = args.frequency_hz if args.frequency_hz else DEFAULT_FREQS

    if args.log_path:
        log_path = Path(args.log_path)
    else:
        stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
        log_path = REPO_ROOT / "artifacts" / "pocsag-validation" / f"run-{stamp}.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)

    def write_log(line: str) -> None:
        stamped = f"{dt.datetime.now().strftime('%H:%M:%S.%f')[:-3]} {line}"
        print(stamped)
        with log_path.open("a", encoding="utf-8") as fh:
            fh.write(stamped + "\n")

    def open_port() -> OrcSerial:
        c = OrcSerial(port, args.baud, read_timeout=0.3, on_line=lambda ln: write_log(f"< {ln}"))
        time.sleep(0.5)
        c.discard_input()
        return c

    def get_status(c: OrcSerial) -> PocsagStatus:
        line = c.send_and_wait("RTL_POCSAG STATUS", r"^RTL_POCSAG_STATUS ", timeout=5.0, keepalive_s=2.0)
        return PocsagStatus(
            raw=line,
            lock=int(get_field(line, "lock")),
            baud=int(get_field(line, "baud")),
            inverted=int(get_field(line, "inverted")),
            frequency_hz=int(get_field(line, "frequency_hz")),
            scanning=int(get_field(line, "scanning")),
            batches=int(get_field(line, "batches")),
            codewords=int(get_field(line, "codewords")),
            valid=int(get_field(line, "valid")),
            corrected=int(get_field(line, "corrected")),
            uncorrectable=int(get_field(line, "uncorrectable")),
            messages=int(get_field(line, "messages")),
        )

    def send_tune(c: OrcSerial, hz: int) -> None:
        for attempt in range(1, 4):
            try:
                reply = c.send_and_wait(f"RTL_POCSAG_TUNE {hz}", r"^RTL_POCSAG_TUNE_", timeout=8.0, keepalive_s=2.0)
                if reply.startswith("RTL_POCSAG_TUNE_OK"):
                    return
                write_log(f'POCSAG_VALIDATION_TUNE_RETRY frequency_hz={hz} attempt={attempt} reply="{reply}"')
            except TimeoutError:
                write_log(f'POCSAG_VALIDATION_TUNE_RETRY frequency_hz={hz} attempt={attempt} reply="timeout"')
            time.sleep(1.0)
        raise RuntimeError(f"Tune to {hz} failed after 3 attempts.")

    conn = open_port()
    try:
        conn.authenticate(Path(args.pairing_key), create_key=True, send_pair=True)
        write_log("POCSAG_VALIDATION_AUTH verified=true")

        if args.scan_list_path:
            write_log(f"SD_PUSH begin path={args.scan_list_path}")
            conn.send_and_wait("RTL_STOP", r"^(?:RTL_STOPPING|RTL_STOP_RESULT ESP_OK)$", timeout=8.0, keepalive_s=2.0)
            done = conn.sd_put(
                Path(args.scan_list_path),
                "/orcsdr/pocsag_scan.cfg",
                max_bytes=16 * 1024 * 1024,
                retry_radio_busy_s=10.0,
                progress=False,
            )
            write_log(f"SD_PUSH done {done}")
            write_log("REBOOT requesting device restart to reload /orcsdr/pocsag_scan.cfg")
            conn.send_and_wait("RTL_RESET", r"^RTL_RESETTING$", timeout=5.0, keepalive_s=2.0)
            conn.close()
            time.sleep(2.0)
            reconn_deadline = time.monotonic() + 30.0
            conn = None
            while time.monotonic() < reconn_deadline:
                try:
                    conn = open_port()
                    break
                except Exception:
                    time.sleep(1.0)
            if conn is None:
                raise RuntimeError(f"Could not reopen {port} after reboot.")
            conn.wait_matching(r"^(?:RTL_POCSAG_SELF_CHECK_OK|BOOT_STAGE ready)$", timeout=25.0, keepalive_s=2.0)
            conn.authenticate(Path(args.pairing_key), create_key=False, send_pair=True)
            time.sleep(2.0)
            conn.discard_input()
            write_log("REBOOT device back online and re-authenticated")

        baseline = get_status(conn)
        write_log(f"POCSAG_VALIDATION_BASELINE {baseline.raw}")

        results = []
        for hz in freqs:
            send_tune(conn, hz)
            write_log(f"POCSAG_VALIDATION_TUNE frequency_hz={hz}")
            best_lock = 0
            start_status = get_status(conn)
            deadline = time.monotonic() + args.dwell_seconds
            while time.monotonic() < deadline:
                time.sleep(3.0)
                st = get_status(conn)
                if LOCK_QUALITY.get(st.lock, -1) > LOCK_QUALITY.get(best_lock, -1):
                    best_lock = st.lock
                write_log(f"POCSAG_VALIDATION_SAMPLE frequency_hz={hz} {st.raw}")
            end_status = get_status(conn)
            msgs = end_status.messages - start_status.messages
            valid = end_status.valid - start_status.valid
            corrected = end_status.corrected - start_status.corrected
            lock_label = LOCK_LABELS.get(best_lock, "unknown")
            results.append((hz, lock_label, valid, corrected, msgs))
            write_log(
                f"POCSAG_VALIDATION_FREQUENCY_RESULT frequency_hz={hz} best_lock={lock_label} "
                f"valid_codewords={valid} corrected_codewords={corrected} messages={msgs}"
            )

        scan_found = False
        if not args.skip_discovery_scan:
            queued = conn.send_and_wait("RTL_POCSAG_SCAN", r"^RTL_POCSAG_SCAN_", timeout=5.0, keepalive_s=2.0)
            if queued != "RTL_POCSAG_SCAN_QUEUED":
                raise RuntimeError(f"Discovery scan did not start: {queued}")
            write_log("POCSAG_VALIDATION_SCAN started=true")
            done = conn.wait_matching(r"^RTL_POCSAG_DISCOVERY_DONE ", timeout=args.scan_timeout_seconds, keepalive_s=2.0)
            scan_found = "found=1" in done

        send_tune(conn, args.restore_frequency_hz)
        any_traffic = any(r[4] > 0 or r[2] > 0 for r in results)
        write_log(
            f"POCSAG_VALIDATION_RESULT result=INFO frequencies_tested={len(results)} "
            f'traffic_observed={int(any_traffic)} discovery_scan_found={int(scan_found)} log="{log_path}"'
        )
        write_log(f"{'FrequencyHz':>12}  {'BestLock':<10}  {'Valid':>8}  {'Corrected':>10}  {'Messages':>8}")
        for hz, lock_label, valid, corrected, msgs in results:
            write_log(f"{hz:>12}  {lock_label:<10}  {valid:>8}  {corrected:>10}  {msgs:>8}")
        return 0
    finally:
        if conn is not None:
            try:
                conn.send_and_wait("RTL_POCSAG_SCAN_STOP", r"^RTL_POCSAG_SCAN_STOP_", timeout=3.0, keepalive_s=2.0)
            except Exception as exc:
                write_log(f"POCSAG_VALIDATION_CLEANUP scan_stop_warning={exc}")
            try:
                send_tune(conn, args.restore_frequency_hz)
            except Exception as exc:
                write_log(f"POCSAG_VALIDATION_CLEANUP restore_warning={exc}")
            conn.close()


if __name__ == "__main__":
    raise SystemExit(main())
