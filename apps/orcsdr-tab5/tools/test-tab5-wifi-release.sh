#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/test-tab5-wifi-release.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo_root/tools/orcsdr-env.sh"

py="$(orcsdr_find_python)"
exec "$py" - "$script_dir" "$@" <<'PY'
import argparse
import datetime as dt
import re
import sys
from pathlib import Path

script_dir = Path(sys.argv[1])
repo_root = script_dir.parents[2]
sys.path.insert(0, str(repo_root / "tools"))
from orcsdr_serial import OrcSerial, resolve_port  # noqa: E402

parser = argparse.ArgumentParser(description="Run Tab5 Wi-Fi release test over serial.")
parser.add_argument("--port", "-p", default=None)
parser.add_argument("--baud", type=int, default=921600)
parser.add_argument("--timeout", type=float, default=45.0)
args = parser.parse_args(sys.argv[2:])

port = resolve_port(args.port)
stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
log_path = script_dir / f"wifi-release-{stamp}.log"

def log_line(line: str) -> None:
    with log_path.open("a", encoding="utf-8") as fh:
        fh.write(line + "\n")

with OrcSerial(port, args.baud, read_timeout=0.25, on_line=log_line) as conn:
    conn.discard_input()
    conn.write_line("RTL_WIFI_STATUS")
    status = conn.wait_matching(r"^RTL_WIFI_STATUS ", args.timeout, keepalive_s=None, check_fatal=False)
    conn.write_line("RTL_WIFI_SCAN")
    if not re.search(r"hosted_match=1", status):
        conn.wait_matching(r"^RTL_WIFI_HOSTED .* match=1$", args.timeout, keepalive_s=None, check_fatal=False)
    results = conn.wait_matching(r"^RTL_WIFI_SCAN_RESULTS count=([0-9]+)$", args.timeout, keepalive_s=None, check_fatal=False)
    if not re.search(r"count=([1-9][0-9]*)$", results):
        raise RuntimeError(f"Wi-Fi scan returned no access points: {results}")
    conn.wait_matching(r"^RTL_WIFI_COEX event=scan_complete ", args.timeout, keepalive_s=None, check_fatal=False)
    conn.write_line("RTL_WIFI_STATUS")
    status = conn.wait_matching(r"^RTL_WIFI_STATUS .*hosted_match=1", args.timeout, keepalive_s=None, check_fatal=False)
    if re.search(r"saved_profiles=([1-9][0-9]*)", status):
        conn.write_line("RTL_WIFI_CONNECT_SAVED")
        conn.wait_matching(r"^RTL_WIFI_COEX event=connect_complete ", args.timeout, keepalive_s=None, check_fatal=False)
    else:
        log_line("RTL_WIFI_CONNECT_SKIPPED no_saved_profile")
    log_line("RTL_WIFI_RELEASE_TEST PASS")

print(f"PASS {log_path}")
PY
