#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-release-readiness.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

py="$(orcsdr_find_python)"
exec "$py" - "$repo_root" "$@" <<'PY'
import argparse
import datetime as dt
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path

repo = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(repo / "tools"))
from orcsdr_serial import DEFAULT_PAIRING_KEY, resolve_port  # noqa: E402

parser = argparse.ArgumentParser(description="Run OrcSDR release-readiness gates on macOS/POSIX.")
parser.add_argument("--port", "-p", default=None)
parser.add_argument("--pairing-key", default=str(DEFAULT_PAIRING_KEY))
parser.add_argument("--lora-capture", default=None)
parser.add_argument("--report-dir", default=None)
parser.add_argument("--board", default="Tab5")
parser.add_argument("--without-c6", action="store_true")
parser.add_argument("--self-check", action="store_true")
args = parser.parse_args(sys.argv[2:])

results: list[dict] = []

def add_result(name: str, status: str, seconds: float, command: str, log: str, details: str = "") -> None:
    results.append({
        "name": name,
        "status": status,
        "seconds": round(seconds, 1),
        "command": command,
        "log": log,
        "details": details,
    })

def run_step(name: str, cmd: list[str], log_path: Path) -> None:
    display = " ".join(shlex.quote(c) for c in cmd)
    started = time.monotonic()
    try:
        with log_path.open("w", encoding="utf-8") as fh:
            proc = subprocess.Popen(
                cmd,
                cwd=str(repo),
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
            )
            assert proc.stdout is not None
            for line in proc.stdout:
                sys.stdout.write(line)
                fh.write(line)
            code = proc.wait()
        if code != 0:
            raise RuntimeError(f"exit code {code}")
        add_result(name, "PASS", time.monotonic() - started, display, str(log_path))
    except Exception as exc:
        add_result(name, "FAIL", time.monotonic() - started, display, str(log_path), str(exc))

def write_report(path: Path, commit: str, branch: str, port_label: str, cap_path: str, cap_hash: str) -> str:
    failed = sum(1 for r in results if r["status"] == "FAIL")
    status = "FAIL" if failed else "PASS"
    now_utc = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%d %H:%M:%S")
    lines = [
        "# OrcSDR Release Readiness Report",
        "",
        f"- Result: **{status}**",
        f"- Generated: {now_utc} UTC",
        f"- Branch: `{branch}`",
        f"- Commit: `{commit}`",
        f"- Device: `{port_label}`",
        f"- LoRa capture: `{cap_path}`",
        f"- Capture SHA-256: `{cap_hash}`",
        "",
        "| Gate | Result | Seconds | Details |",
        "|---|---:|---:|---|",
    ]
    for r in results:
        details = r["details"].replace("|", "\\|").replace("\r", " ").replace("\n", " ")
        if not details:
            details = f"log: {r['log']}"
        lines.append(f"| {r['name']} | {r['status']} | {r['seconds']} | {details} |")
    lines += ["", "## Commands"]
    for r in results:
        lines.append(f"- **{r['name']}:** `{r['command']}`")
    lines += ["", f"Full logs: `{path.parent}`"]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return status

if args.self_check:
    with tempfile.NamedTemporaryFile(prefix="orcsdr-release-", suffix=".md", delete=False) as tmp:
        tmp_path = Path(tmp.name)
    try:
        add_result("synthetic pass", "PASS", 1.0, "pass", "pass.log")
        add_result("synthetic fail", "FAIL", 2.0, "fail", "fail.log", "expected failure")
        status = write_report(tmp_path, "deadbeef", "self-check", "/dev/cu.dryrun", "capture.orciq", "0" * 64)
        text = tmp_path.read_text(encoding="utf-8")
        if (
            status != "FAIL"
            or "synthetic pass | PASS" not in text
            or "synthetic fail | FAIL" not in text
            or "deadbeef" not in text
        ):
            raise RuntimeError("Release report self-check failed.")
        print("ORC_RELEASE_SELF_CHECK pass=1")
        sys.exit(0)
    finally:
        tmp_path.unlink(missing_ok=True)

port = resolve_port(args.port)
stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
report_dir = Path(args.report_dir).resolve() if args.report_dir else (repo / "artifacts" / "release-readiness" / stamp)
report_dir.mkdir(parents=True, exist_ok=True)

manifest = json.loads((repo / "tools" / "lora_lab" / "corpus_manifest.json").read_text(encoding="utf-8"))
corpus_root = repo / manifest["corpus_root"]

capture = None
if args.lora_capture:
    wanted = Path(args.lora_capture).resolve()
    for c in manifest["captures"]:
        if (corpus_root / c["path"]).resolve() == wanted:
            capture = c
            break
else:
    for c in manifest["captures"]:
        if (
            c.get("classification") == "controlled-positive"
            and c.get("host", {}).get("result") == "pass"
            and c.get("native", {}).get("result") == "pass"
            and c.get("differential_class") == "A"
            and (corpus_root / c["path"]).is_file()
        ):
            capture = c
            break

if not capture:
    raise RuntimeError("No matching verified positive LoRa corpus capture is available.")
cap_path = (corpus_root / capture["path"]).resolve()
cap_hash = hashlib.sha256(cap_path.read_bytes()).hexdigest()
if cap_hash != capture["sha256"]:
    raise RuntimeError(f"LoRa capture hash mismatch: {cap_path}")
expected_pkt = capture.get("expected", {}).get("packet_id")
if expected_pkt is None:
    raise RuntimeError("Selected capture has no expected packet identity.")

commit = subprocess.check_output(["git", "-C", str(repo), "rev-parse", "HEAD"], text=True).strip()
branch = subprocess.check_output(["git", "-C", str(repo), "branch", "--show-current"], text=True).strip()

ui_script = str(repo / "apps" / "orcsdr-tab5" / "tools" / "run-tab5-ui-regression.sh")
build_script = str(repo / "apps" / "orcsdr-tab5" / "tools" / "build-tab5-idf.sh")
replay_script = str(repo / "tools" / "replay_lora_orciq.py")
iq_report = report_dir / "lora-iq-replay.json"

run_step(
    "Documentation Truth unit tests",
    [sys.executable, "-m", "unittest", "discover", "-s", str(repo / "tests"), "-p", "test_documentation_truth.py", "-v"],
    report_dir / "documentation-truth-tests.log",
)
run_step(
    "Documentation Truth audit",
    [sys.executable, str(repo / "tools" / "check_documentation_truth.py")],
    report_dir / "documentation-truth-audit.log",
)
build_cmd = [build_script, "--board", args.board]
if args.without_c6:
    build_cmd.append("--without-c6")
run_step("Native firmware build", build_cmd, report_dir / "native-build.log")
run_step(
    "LoRa native IQ replay",
    [sys.executable, replay_script, str(cap_path), "--port", port, "--pairing-key", args.pairing_key, "--compare-host", "--report", str(iq_report)],
    report_dir / "lora-iq-replay.log",
)

replay_step = next((r for r in reversed(results) if r["name"] == "LoRa native IQ replay"), None)
if replay_step and replay_step["status"] == "PASS" and iq_report.is_file():
    started = time.monotonic()
    try:
        iq = json.loads(iq_report.read_text(encoding="utf-8"))
        native_ids = [int(p["packet_id"]) for p in iq.get("packets", [])]
        expected_id = int(expected_pkt)
        if (
            not iq.get("host_decode")
            or int(iq.get("host_packet_id", -1)) != expected_id
            or expected_id not in native_ids
            or not re.search(r"\bcrc_ok=[1-9][0-9]*\b", iq.get("done", ""))
        ):
            raise RuntimeError(
                f"expected_packet_id={expected_id} host_packet_id={iq.get('host_packet_id')} "
                f"native_packet_ids={native_ids} done={iq.get('done')}"
            )
        add_result("LoRa packet identity", "PASS", time.monotonic() - started, "validate LoRa replay JSON", str(iq_report), f"expected=host=native={expected_id} crc_ok=1")
    except Exception as exc:
        add_result("LoRa packet identity", "FAIL", time.monotonic() - started, "validate LoRa replay JSON", str(iq_report), str(exc))
else:
    add_result("LoRa packet identity", "FAIL", 0.0, "validate LoRa replay JSON", str(iq_report), "Replay did not produce a successful JSON report.")

run_step(
    "Tab5 serial/UI smoke",
    [ui_script, "--port", port, "--pairing-key", args.pairing_key, "--profile", "Smoke", "--log-path", str(report_dir / "tab5-ui-smoke-device.log")],
    report_dir / "tab5-ui-smoke.log",
)
run_step(
    "RTL-SDR driver regression",
    [ui_script, "--port", port, "--pairing-key", args.pairing_key, "--driver-regression"],
    report_dir / "rtl-sdr-driver.log",
)

report_path = report_dir / "release-readiness.md"
final = write_report(report_path, commit, branch, port, str(cap_path), cap_hash)
print(f"ORC_RELEASE_READINESS result={final} report={report_path}")
sys.exit(0 if final == "PASS" else 1)
PY
