#!/usr/bin/env bash
# macOS/POSIX equivalent of tools/release/build-hosted-c6.ps1.
# Builds the release-owned ESP-Hosted C6 image; it never flashes hardware.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$script_dir/../.." && pwd)"
# shellcheck source=../../tools/orcsdr-env.sh
source "$repo/tools/orcsdr-env.sh"

output_dir=""
idf_path=""
source_dir="${TMPDIR:-/tmp}/OrcSDR-esp-hosted-3.0.6"

usage() {
  cat <<'EOF'
Usage: build-hosted-c6.sh --output-dir <dir> [--idf-path <esp-idf-5.5.4>] [--source-dir <dir>]
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --output-dir|-o) output_dir="$2"; shift 2 ;;
    --idf-path) idf_path="$2"; shift 2 ;;
    --source-dir) source_dir="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [ -z "$output_dir" ]; then
  echo "ERROR: --output-dir is required." >&2
  usage >&2
  exit 2
fi

lock_file="$script_dir/hosted-c6-release.json"
eval "$(python3 - "$lock_file" "$repo" <<'PY'
import hashlib, json, os, shlex, sys
lock = json.load(open(sys.argv[1], encoding="utf-8"))
repo = sys.argv[2]
project = os.path.join(repo, lock["source_project"])
local_sources = [
    ("CMakeLists.txt", "CMakeLists.txt"),
    ("main\\CMakeLists.txt", os.path.join("main", "CMakeLists.txt")),
    ("main\\main.c", os.path.join("main", "main.c")),
    ("sdkconfig.defaults", "sdkconfig.defaults"),
    ("partitions_eh_cp_ota_4m.csv", "partitions_eh_cp_ota_4m.csv"),
]
lines = []
for key, rel in local_sources:
    digest = hashlib.sha256(open(os.path.join(project, rel), "rb").read()).hexdigest()
    lines.append(f"{key}={digest}")
local_sha = hashlib.sha256("\n".join(lines).encode("utf-8")).hexdigest()
for k in ("hosted_version", "source_repository", "source_revision", "source_project",
          "target", "transport", "idf_version", "output_name"):
    print(f"LOCK_{k.upper()}={shlex.quote(str(lock[k]))}")
print(f"PROJECT_DIR={shlex.quote(project)}")
print(f"LOCAL_SOURCE_SHA256={shlex.quote(local_sha)}")
PY
)"

orcsdr_activate_idf "$idf_path" "$LOCK_IDF_VERSION"
actual_idf_ver="$(orcsdr_idf_version "${IDF_PATH:-}" || true)"
if [ "$actual_idf_ver" != "$LOCK_IDF_VERSION" ]; then
  echo "ERROR: Expected exact ESP-IDF $LOCK_IDF_VERSION for C6 release build, got '${actual_idf_ver:-unknown}'." >&2
  exit 1
fi

if ! git -C "$source_dir" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
  git clone "$LOCK_SOURCE_REPOSITORY" "$source_dir"
fi
if [ -n "$(git -C "$source_dir" status --porcelain --untracked-files=no)" ]; then
  echo "ERROR: Pinned ESP-Hosted source has tracked changes; refusing to overwrite them." >&2
  exit 1
fi
if [ "$(git -C "$source_dir" rev-parse HEAD)" != "$LOCK_SOURCE_REVISION" ]; then
  git -C "$source_dir" fetch origin "$LOCK_SOURCE_REVISION"
  git -C "$source_dir" checkout --detach "$LOCK_SOURCE_REVISION"
fi
if [ "$(git -C "$source_dir" rev-parse HEAD)" != "$LOCK_SOURCE_REVISION" ]; then
  echo "ERROR: ESP-Hosted revision mismatch." >&2
  exit 1
fi
git -C "$source_dir" submodule update --init --recursive

mkdir -p "$output_dir"
output_dir="$(cd "$output_dir" && pwd)"
source_dir="$(cd "$source_dir" && pwd)"

component_root="$source_dir/.orcsdr-components"
component_link="$component_root/esp_hosted"
if [ -e "$component_link" ] || [ -L "$component_link" ]; then
  if [ ! -L "$component_link" ] || [ "$(cd "$component_link" && pwd -P)" != "$(cd "$source_dir" && pwd -P)" ]; then
    echo "ERROR: Refusing to replace component path: $component_link" >&2
    exit 1
  fi
else
  mkdir -p "$component_root"
  ln -s "$source_dir" "$component_link"
fi

pushd "$PROJECT_DIR" >/dev/null
trap 'popd >/dev/null' EXIT
idf.py -B build -D "EXTRA_COMPONENT_DIRS=$component_root" set-target esp32c6
idf.py -B build -D "EXTRA_COMPONENT_DIRS=$component_root" build
source_image="$PROJECT_DIR/build/orcdial_hosted_c6.bin"
if [ ! -f "$source_image" ]; then
  echo "ERROR: Missing C6 application image: $source_image" >&2
  exit 1
fi
# Same SDIO behaviour as the shipped C6 image: the send-cap guard must be the patched one.
if grep -a -q -F '(0, 4092]' "$source_image" || ! grep -a -q -F 'len <= 0' "$source_image"; then
  echo "ERROR: C6 image was built against an ESP-IDF without the SDIO send-cap patch." >&2
  exit 1
fi
image="$output_dir/$LOCK_OUTPUT_NAME"
cp -f "$source_image" "$image"

hash="$(orcsdr_sha256 "$image")"
sdk_hash="$(orcsdr_sha256 "$PROJECT_DIR/sdkconfig")"
bytes="$(wc -c < "$image" | tr -d ' ')"
toolchain="$(riscv32-esp-elf-gcc --version | head -n1)"

python3 - "$output_dir/c6-provenance.json" \
  "$LOCK_HOSTED_VERSION" "$LOCK_SOURCE_REPOSITORY" "$LOCK_SOURCE_REVISION" \
  "$LOCK_SOURCE_PROJECT" "$LOCAL_SOURCE_SHA256" "$LOCK_TARGET" "$LOCK_TRANSPORT" \
  "$LOCK_IDF_VERSION" "$toolchain" "$sdk_hash" "$(basename "$image")" "$bytes" "$hash" <<'PY'
import json, sys
out = {
    "hosted_version": sys.argv[2],
    "source_repository": sys.argv[3],
    "source_revision": sys.argv[4],
    "source_project": sys.argv[5],
    "local_source_sha256": sys.argv[6],
    "target": sys.argv[7],
    "transport": sys.argv[8],
    "board_configuration": "M5Stack Tab5 internal ESP32-C6; P4 host uses ESP32P4_TAB5_C6_BOARD and qualified 4-bit SDIO at 10 MHz",
    "idf_version": sys.argv[9],
    "toolchain": sys.argv[10],
    "sdkconfig_sha256": sys.argv[11],
    "firmware": sys.argv[12],
    "bytes": int(sys.argv[13]),
    "sha256": sys.argv[14],
}
with open(sys.argv[1], "w", encoding="utf-8") as fh:
    json.dump(out, fh, indent=2)
    fh.write("\n")
PY

echo "HOSTED_C6_BUILD_OK version=$LOCK_HOSTED_VERSION bytes=$bytes sha256=$hash"
