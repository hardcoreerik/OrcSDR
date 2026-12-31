#!/usr/bin/env bash
# Shared macOS/POSIX environment, ESP-IDF, Python, and serial port helpers for OrcSDR scripts.
# Source this file from bash or zsh scripts:
#   source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/orcsdr-env.sh"

# Capture this file's directory at source time so orcsdr_repo_root works in both bash and zsh.
if [ -n "${ZSH_VERSION:-}" ]; then
  eval '_ORCSDR_ENV_SRC="${(%):-%x}"'
else
  _ORCSDR_ENV_SRC="${BASH_SOURCE[0]:-$0}"
fi
_ORCSDR_ENV_DIR="$(cd "$(dirname "$_ORCSDR_ENV_SRC")" && pwd)"

orcsdr_repo_root() {
  (cd "$_ORCSDR_ENV_DIR/.." && pwd)
}

orcsdr_sha256() {
  local file_path="$1"
  if command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$file_path" | awk '{print tolower($1)}'
  elif command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$file_path" | awk '{print tolower($1)}'
  else
    python3 -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$file_path"
  fi
}

orcsdr_sha256_stdin() {
  if command -v shasum >/dev/null 2>&1; then
    shasum -a 256 | awk '{print tolower($1)}'
  elif command -v sha256sum >/dev/null 2>&1; then
    sha256sum | awk '{print tolower($1)}'
  else
    python3 -c 'import hashlib, sys; print(hashlib.sha256(sys.stdin.buffer.read()).hexdigest())'
  fi
}

orcsdr_idf_version() {
  local idf_dir="$1"
  local cmake_file="$idf_dir/tools/cmake/version.cmake"
  if [ ! -f "$cmake_file" ]; then
    return 1
  fi
  local major minor patch
  major="$(sed -n 's/^set(IDF_VERSION_MAJOR[[:space:]]*\([0-9]*\)).*/\1/p' "$cmake_file" | head -n1)"
  minor="$(sed -n 's/^set(IDF_VERSION_MINOR[[:space:]]*\([0-9]*\)).*/\1/p' "$cmake_file" | head -n1)"
  patch="$(sed -n 's/^set(IDF_VERSION_PATCH[[:space:]]*\([0-9]*\)).*/\1/p' "$cmake_file" | head -n1)"
  if [ -z "$major" ] || [ -z "$minor" ]; then
    return 1
  fi
  if [ -n "$patch" ]; then
    printf '%s.%s.%s\n' "$major" "$minor" "$patch"
  else
    printf '%s.%s\n' "$major" "$minor"
  fi
}

orcsdr_version_matches() {
  local actual="$1"
  local want="$2"
  if [ -z "$want" ]; then
    return 0
  fi
  case "$actual" in
    "$want"|"$want".*) return 0 ;;
    *) return 1 ;;
  esac
}

# Locate an ESP-IDF installation and its activation script.
# Sets ORCSDR_IDF_PATH and ORCSDR_IDF_ACTIVATE.
# Usage: orcsdr_find_idf [requested_path] [major_minor]
orcsdr_find_idf() {
  local requested="${1:-}"
  local want_ver="${2:-}"
  local eim_json="$HOME/.espressif/tools/eim_idf.json"

  ORCSDR_IDF_PATH=""
  ORCSDR_IDF_ACTIVATE=""

  # 1. Explicit path or activation script provided by caller.
  if [ -n "$requested" ]; then
    if [ -f "$requested" ]; then
      local act_resolved
      act_resolved="$(cd "$(dirname "$requested")" && pwd)/$(basename "$requested")"
      local act_idf_path=""
      if [ -f "$eim_json" ] && command -v python3 >/dev/null 2>&1; then
        act_idf_path="$(python3 - "$eim_json" "$act_resolved" <<'PY'
import json, os, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
target = os.path.realpath(sys.argv[2])
for entry in data.get("idfInstalled", []):
    p = entry.get("path", "")
    act = entry.get("activationScript", "")
    if act and os.path.realpath(act) == target and p and os.path.isdir(p):
        print(p)
        break
PY
)"
      fi
      if [ -z "$act_idf_path" ] && [ -f "$(dirname "$act_resolved")/tools/cmake/version.cmake" ]; then
        act_idf_path="$(dirname "$act_resolved")"
      fi
      if [ -n "$want_ver" ] && [ -n "$act_idf_path" ]; then
        local act_ver=""
        act_ver="$(orcsdr_idf_version "$act_idf_path" || true)"
        if ! orcsdr_version_matches "$act_ver" "$want_ver"; then
          echo "ERROR: ESP-IDF at $act_idf_path is version '${act_ver:-unknown}', expected '$want_ver'." >&2
          return 1
        fi
      fi
      ORCSDR_IDF_ACTIVATE="$act_resolved"
      ORCSDR_IDF_PATH="${act_idf_path:-$(dirname "$act_resolved")}"
      return 0
    fi
    if [ ! -d "$requested" ]; then
      echo "ERROR: ESP-IDF path does not exist: $requested" >&2
      return 1
    fi
    local resolved
    resolved="$(cd "$requested" && pwd)"
    if [ -n "$want_ver" ]; then
      local req_ver=""
      req_ver="$(orcsdr_idf_version "$resolved" || true)"
      if ! orcsdr_version_matches "$req_ver" "$want_ver"; then
        echo "ERROR: ESP-IDF at $resolved is version '${req_ver:-unknown}', expected '$want_ver'." >&2
        return 1
      fi
    fi
    ORCSDR_IDF_PATH="$resolved"
    # Prefer matching EIM activation script if present.
    if [ -f "$eim_json" ] && command -v python3 >/dev/null 2>&1; then
      local eim_act
      eim_act="$(python3 - "$eim_json" "$resolved" <<'PY'
import json, os, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
target = os.path.realpath(sys.argv[2])
for entry in data.get("idfInstalled", []):
    p = entry.get("path", "")
    act = entry.get("activationScript", "")
    if p and os.path.realpath(p) == target and act and os.path.isfile(act):
        print(act)
        break
PY
)"
      if [ -n "$eim_act" ]; then
        ORCSDR_IDF_ACTIVATE="$eim_act"
        return 0
      fi
    fi
    if [ -f "$resolved/export.sh" ]; then
      ORCSDR_IDF_ACTIVATE="$resolved/export.sh"
      return 0
    fi
    echo "ERROR: No export.sh or EIM activation script found for ESP-IDF at $resolved" >&2
    return 1
  fi

  # 2. Current environment IDF_PATH if it matches requested version.
  if [ -n "${IDF_PATH:-}" ] && [ -d "$IDF_PATH" ]; then
    local env_ver=""
    env_ver="$(orcsdr_idf_version "$IDF_PATH" || true)"
    if orcsdr_version_matches "$env_ver" "$want_ver"; then
      if orcsdr_find_idf "$IDF_PATH" "$want_ver"; then
        return 0
      fi
    fi
  fi

  # 3. EIM installation registry (~/.espressif/tools/eim_idf.json).
  if [ -f "$eim_json" ] && command -v python3 >/dev/null 2>&1; then
    local eim_match
    eim_match="$(python3 - "$eim_json" "$want_ver" <<'PY'
import json, os, re, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
want = sys.argv[2]
selected_id = data.get("idfSelectedId", "")

def idf_ver(path):
    cmake = os.path.join(path, "tools", "cmake", "version.cmake")
    if not os.path.isfile(cmake):
        return ""
    text = open(cmake, encoding="utf-8", errors="ignore").read()
    m_maj = re.search(r"^set\(IDF_VERSION_MAJOR\s+(\d+)\)", text, re.M)
    m_min = re.search(r"^set\(IDF_VERSION_MINOR\s+(\d+)\)", text, re.M)
    m_pat = re.search(r"^set\(IDF_VERSION_PATCH\s+(\d+)\)", text, re.M)
    if not (m_maj and m_min):
        return ""
    return f"{m_maj.group(1)}.{m_min.group(1)}" + (f".{m_pat.group(1)}" if m_pat else "")

def matches(ver):
    if not want:
        return True
    return ver == want or ver.startswith(want + ".")

candidates = []
for entry in data.get("idfInstalled", []):
    if entry.get("status") not in (None, "finished"):
        continue
    p = entry.get("path", "")
    act = entry.get("activationScript", "")
    if not (p and os.path.isdir(p)):
        continue
    if not (act and os.path.isfile(act)):
        act = os.path.join(p, "export.sh")
        if not os.path.isfile(act):
            continue
    ver = idf_ver(p)
    if matches(ver):
        is_sel = 0 if entry.get("id") == selected_id else 1
        candidates.append((is_sel, p, act))

if candidates:
    candidates.sort(key=lambda x: x[0])
    _, p, act = candidates[0]
    print(p)
    print(act)
PY
)"
    if [ -n "$eim_match" ]; then
      ORCSDR_IDF_PATH="$(printf '%s\n' "$eim_match" | sed -n '1p')"
      ORCSDR_IDF_ACTIVATE="$(printf '%s\n' "$eim_match" | sed -n '2p')"
      return 0
    fi
  fi

  # 4. Common manual installation directories on macOS and Linux.
  [ -n "${ZSH_VERSION:-}" ] && setopt local_options null_glob
  local cand
  for cand in \
    "$HOME/.espressif/v${want_ver}"*/esp-idf \
    "$HOME/.espressif/frameworks/esp-idf-v${want_ver}"* \
    "$HOME/esp/v${want_ver}"*/esp-idf \
    "$HOME/esp/esp-idf-v${want_ver}"* \
    "$HOME/esp/esp-idf" \
    "$HOME/esp-idf" \
    /opt/esp-idf; do
    if [ -d "$cand" ] && [ -f "$cand/export.sh" ]; then
      local v=""
      v="$(orcsdr_idf_version "$cand" || true)"
      if orcsdr_version_matches "$v" "$want_ver"; then
        ORCSDR_IDF_PATH="$(cd "$cand" && pwd)"
        ORCSDR_IDF_ACTIVATE="$ORCSDR_IDF_PATH/export.sh"
        return 0
      fi
    fi
  done

  if [ -n "$want_ver" ]; then
    echo "ERROR: Could not find ESP-IDF $want_ver. Install it or pass --idf-path <path>." >&2
  else
    echo "ERROR: Could not find ESP-IDF. Install it or pass --idf-path <path>." >&2
  fi
  return 1
}

# Activate ESP-IDF in the current shell.
# Usage: orcsdr_activate_idf [requested_path] [major_minor]
orcsdr_activate_idf() {
  local requested="${1:-}"
  local want_ver="${2:-}"

  orcsdr_find_idf "$requested" "$want_ver" || return 1

  export PYTHONUTF8=1
  export PYTHONIOENCODING=utf-8
  export IDF_PATH="$ORCSDR_IDF_PATH"

  # Espressif's activate_idf_*.sh and export.sh reference unset variables (e.g. ZSH_VERSION).
  local had_u=0
  case "$-" in
    *u*) had_u=1; set +u ;;
  esac

  # Route activation chatter to stderr so scripts that emit paths on stdout remain clean.
  # shellcheck disable=SC1090
  source "$ORCSDR_IDF_ACTIVATE" >&2
  local rc=$?

  if [ "$had_u" -eq 1 ]; then
    set -u
  fi
  if [ "$rc" -ne 0 ]; then
    echo "ERROR: Failed to activate ESP-IDF via $ORCSDR_IDF_ACTIVATE" >&2
    return "$rc"
  fi
  if ! command -v idf.py >/dev/null 2>&1; then
    echo "ERROR: idf.py is not on PATH after activating $ORCSDR_IDF_ACTIVATE" >&2
    return 1
  fi
  if [ -n "$want_ver" ]; then
    local activated_ver=""
    activated_ver="$(orcsdr_idf_version "${IDF_PATH:-$ORCSDR_IDF_PATH}" || true)"
    if ! orcsdr_version_matches "$activated_ver" "$want_ver"; then
      echo "ERROR: Activated ESP-IDF at ${IDF_PATH:-$ORCSDR_IDF_PATH} is version '${activated_ver:-unknown}', expected '$want_ver'." >&2
      return 1
    fi
  fi
  return 0
}

# Find a Python 3 interpreter that has pyserial (preferring the ESP-IDF venv).
orcsdr_find_python() {
  local cand
  if [ -n "${ORCSDR_PYTHON:-}" ] && [ -x "$ORCSDR_PYTHON" ]; then
    printf '%s\n' "$ORCSDR_PYTHON"
    return 0
  fi

  # Check active IDF Python env first.
  if [ -n "${IDF_PYTHON_ENV_PATH:-}" ] && [ -x "$IDF_PYTHON_ENV_PATH/bin/python" ]; then
    if "$IDF_PYTHON_ENV_PATH/bin/python" -c 'import serial' >/dev/null 2>&1; then
      printf '%s\n' "$IDF_PYTHON_ENV_PATH/bin/python"
      return 0
    fi
  fi

  # Check EIM registry for a venv Python with pyserial.
  local eim_json="$HOME/.espressif/tools/eim_idf.json"
  if [ -f "$eim_json" ] && command -v python3 >/dev/null 2>&1; then
    cand="$(python3 - "$eim_json" <<'PY'
import json, os, subprocess, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
selected_id = data.get("idfSelectedId", "")
entries = sorted(
    data.get("idfInstalled", []),
    key=lambda e: 0 if e.get("id") == selected_id else 1,
)
for entry in entries:
    py = entry.get("python", "")
    if py and os.path.isfile(py) and os.access(py, os.X_OK):
        r = subprocess.run([py, "-c", "import serial"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode == 0:
            print(py)
            break
PY
)"
    if [ -n "$cand" ]; then
      printf '%s\n' "$cand"
      return 0
    fi
  fi

  # Check standard ~/.espressif Python venv locations.
  [ -n "${ZSH_VERSION:-}" ] && setopt local_options null_glob
  for cand in \
    "$HOME/.espressif/tools/python"/*/venv/bin/python \
    "$HOME/.espressif/python_env"/*/bin/python; do
    if [ -x "$cand" ] && "$cand" -c 'import serial' >/dev/null 2>&1; then
      printf '%s\n' "$cand"
      return 0
    fi
  done

  # Fall back to system python3.
  if command -v python3 >/dev/null 2>&1; then
    command -v python3
    return 0
  fi
  echo "ERROR: python3 not found." >&2
  return 1
}

# List candidate USB serial ports on macOS and Linux (excluding Bluetooth/debug-console).
orcsdr_list_serial_ports() {
  [ -n "${ZSH_VERSION:-}" ] && setopt local_options null_glob
  local p
  for p in \
    /dev/cu.usbmodem* \
    /dev/cu.wchusbserial* \
    /dev/cu.usbserial* \
    /dev/cu.SLAB_USBtoUART* \
    /dev/ttyACM* \
    /dev/ttyUSB*; do
    if [ -e "$p" ]; then
      printf '%s\n' "$p"
    fi
  done
}

# Resolve a serial port: explicit arg > ORCSDR_PORT > auto-detect single USB serial port.
# Usage: orcsdr_resolve_port [requested_port] [allow_missing:0|1]
orcsdr_resolve_port() {
  local requested="${1:-${ORCSDR_PORT:-}}"
  local allow_missing="${2:-0}"

  if [ -n "$requested" ]; then
    if [ "$allow_missing" != "1" ] && [ ! -e "$requested" ]; then
      echo "ERROR: Serial port does not exist: $requested" >&2
      local avail
      avail="$(orcsdr_list_serial_ports || true)"
      if [ -n "$avail" ]; then
        echo "Available USB serial ports:" >&2
        printf '%s\n' "$avail" | sed 's/^/  /' >&2
      fi
      return 1
    fi
    printf '%s\n' "$requested"
    return 0
  fi

  local count=0
  local first_port=""
  local all_ports=""
  local line
  while IFS= read -r line; do
    if [ -n "$line" ]; then
      count=$((count + 1))
      if [ "$count" -eq 1 ]; then
        first_port="$line"
      fi
      all_ports="${all_ports}${all_ports:+$'\n'}${line}"
    fi
  done < <(orcsdr_list_serial_ports)

  if [ "$count" -eq 1 ]; then
    echo "Auto-detected serial port: $first_port" >&2
    printf '%s\n' "$first_port"
    return 0
  elif [ "$count" -eq 0 ]; then
    echo "ERROR: No USB serial port detected. Connect the ESP32-P4 board and pass --port <device>." >&2
    return 1
  else
    echo "ERROR: Multiple USB serial ports detected; pass --port <device> explicitly:" >&2
    printf '%s\n' "$all_ports" | sed 's/^/  /' >&2
    return 1
  fi
}
