#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-tab5-audio-validation.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

py="$(orcsdr_find_python)"
tmp_py="$(mktemp "${TMPDIR:-/tmp}/orcsdr-audio-validation.XXXXXX.py")"
trap 'rm -f "$tmp_py"' EXIT
cat <<'PY' > "$tmp_py"
import argparse
import datetime as dt
import json
import re
import sys
import time
from pathlib import Path

script_dir = Path(sys.argv[1])
repo_root = script_dir.parents[2]
sys.path.insert(0, str(repo_root / "tools"))
from orcsdr_serial import OrcSerial, resolve_port  # noqa: E402

parser = argparse.ArgumentParser(description="Run Tab5 audio validation over serial.")
parser.add_argument("--port", "-p", default=None)
parser.add_argument("--baud", type=int, default=115200)
parser.add_argument("--tone-seconds", type=int, default=60)
parser.add_argument("--fm-seconds", type=int, default=300)
parser.add_argument("--output-dir", default=str(script_dir.parent / "audio-validation"))
args = parser.parse_args(sys.argv[2:])

port = resolve_port(args.port)
stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
out_dir = Path(args.output_dir).resolve()
out_dir.mkdir(parents=True, exist_ok=True)
fatal_re = re.compile(r"Guru Meditation|panic|abort\(|rst:|watchdog|RTL_AUDIO_TEST_.*ERR")

def check_samples(samples: list[dict], require_fm: bool) -> None:
    if not samples:
        raise RuntimeError("No RTL_AUDIO_TEST_JSON telemetry received.")
    last = samples[-1]
    if last.get("speaker_enabled") != 1 or last.get("speaker_running") != 1:
        raise RuntimeError("Speaker was not enabled/running.")
    if last.get("sample_rate") != 48000 or last.get("stereo") != 1:
        raise RuntimeError("Audio is not 48 kHz stereo.")
    if last.get("speaker_core") != 1 or last.get("speaker_priority") != 6:
        raise RuntimeError("Speaker task is not Core 1 / priority 6.")
    if max(s.get("ring_overruns", 0) for s in samples) != 0:
        raise RuntimeError("PCM ring overrun detected.")
    if max(s.get("submit_failures", 0) for s in samples) != 0:
        raise RuntimeError("M5Unified submission failure detected.")
    if max(s.get("audio_drops", 0) for s in samples) != 0:
        raise RuntimeError("Audio drop detected.")
    if max(s.get("task_delta", 0) for s in samples) > 0:
        raise RuntimeError("Task count increased during test.")
    if require_fm:
        if min(s.get("effective_sps", 0) for s in samples) < 912000:
            raise RuntimeError("Effective RTL rate below 95% of 960 kS/s.")
        if max(s.get("usb_overruns", 0) for s in samples) != 0:
            raise RuntimeError("USB overrun detected.")
        if max(s.get("usb_drops", 0) for s in samples) != 0:
            raise RuntimeError("RTL consumer drop detected.")
        if max(s.get("dsp_block_us_max", 0) for s in samples) > 13653:
            raise RuntimeError("DSP block exceeded 80% input-block budget.")

def run_phase(conn: OrcSerial, label: str, command: str, seconds: int, require_fm: bool) -> dict:
    raw_path = out_dir / f"{stamp}-{label}.jsonl"
    samples: list[dict] = []
    fatals: list[str] = []
    print(f"> {command}")
    conn.write_line(command)
    deadline = time.monotonic() + seconds
    with raw_path.open("a", encoding="utf-8") as fh:
        while time.monotonic() < deadline:
            line = conn.read_line()
            if not line:
                continue
            fh.write(line + "\n")
            print(line)
            if line.startswith('{"type":"rtl_audio_test"'):
                try:
                    samples.append(json.loads(line))
                except Exception:
                    fatals.append(f"bad_json:{line}")
            if fatal_re.search(line):
                fatals.append(line)
    print("> RTL_AUDIO_TEST STOP")
    conn.write_line("RTL_AUDIO_TEST STOP")
    time.sleep(0.75)
    if fatals:
        raise RuntimeError(f"{label} fatal device output: {'; '.join(fatals)}")
    check_samples(samples, require_fm)
    return {"label": label, "raw_log": str(raw_path), "samples": len(samples), "last": samples[-1]}

with OrcSerial(port, args.baud, read_timeout=0.25, write_timeout=1.0) as conn:
    time.sleep(0.5)
    conn.discard_input()

    built_in = [
        run_phase(conn, "built-in-tone", "RTL_AUDIO_TEST TONE", args.tone_seconds, False),
        run_phase(conn, "built-in-fm", "RTL_AUDIO_TEST FM", args.fm_seconds, True),
    ]
    print("BUILT-IN AUTOMATED GATES PASS")
    if input("Confirm built-in speaker was audible and clean (yes/no): ").strip().lower() != "yes":
        raise RuntimeError("Built-in speaker manual acceptance failed.")
    print("CONNECT 3.5MM OUTPUT NOW")
    input("Connect the 3.5 mm speaker/headphones, then press Enter...")

    headphone = [
        run_phase(conn, "3.5mm-tone", "RTL_AUDIO_TEST TONE", args.tone_seconds, False),
        run_phase(conn, "3.5mm-fm", "RTL_AUDIO_TEST FM", args.fm_seconds, True),
    ]
    if input("Confirm 3.5 mm output was audible and clean (yes/no): ").strip().lower() != "yes":
        raise RuntimeError("3.5 mm manual acceptance failed.")

    summary = {
        "timestamp": stamp,
        "port": port,
        "result": "PASS",
        "built_in": built_in,
        "output_3_5mm": headphone,
    }
    summary_path = out_dir / f"{stamp}-summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"PASS: {summary_path}")
PY
"$py" "$tmp_py" "$script_dir" "$@"
