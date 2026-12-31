#!/usr/bin/env bash
# macOS/POSIX equivalent of apps/orcsdr-tab5/tools/resolve-hosted-c6.ps1.
# Prints the path of the pinned ESP-Hosted C6 image on stdout (building once into
# .orcsdr-cache/hosted-c6/ beside the repo's common git dir if needed).
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$script_dir/../../.." && pwd)"
release_tools="$repo/tools/release"
# shellcheck source=../../../tools/orcsdr-env.sh
source "$repo/tools/orcsdr-env.sh"

idf_path=""
while [ $# -gt 0 ]; do
  case "$1" in
    --idf-path) idf_path="$2"; shift 2 ;;
    -h|--help)
      echo "Usage: resolve-hosted-c6.sh [--idf-path <esp-idf-5.5.4>]"
      exit 0
      ;;
    *) echo "ERROR: Unknown option: $1" >&2; exit 2 ;;
  esac
done

common_git_dir="$(git -C "$repo" rev-parse --path-format=absolute --git-common-dir)"
if [ -z "$common_git_dir" ]; then
  echo "ERROR: Could not locate the git directory for $repo." >&2
  exit 1
fi

eval "$(python3 - "$release_tools/hosted-c6-release.json" "$repo" "$common_git_dir" <<'PY'
import hashlib, json, os, shlex, sys
lock = json.load(open(sys.argv[1], encoding="utf-8"))
repo = sys.argv[2]
common_git = sys.argv[3]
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
cache_root = os.path.join(os.path.dirname(common_git), ".orcsdr-cache", "hosted-c6")
cache_dir = os.path.join(
    cache_root,
    f"{lock['hosted_version']}-{lock['source_revision'][:12]}-orcdial-{local_sha[:12]}",
)
image = os.path.join(cache_dir, lock["output_name"])
prov = os.path.join(cache_dir, "c6-provenance.json")
print(f"LOCK_HOSTED_VERSION={shlex.quote(lock['hosted_version'])}")
print(f"LOCK_SOURCE_REVISION={shlex.quote(lock['source_revision'])}")
print(f"LOCAL_SOURCE_SHA256={shlex.quote(local_sha)}")
print(f"CACHE_ROOT={shlex.quote(cache_root)}")
print(f"CACHE_DIR={shlex.quote(cache_dir)}")
print(f"IMAGE_PATH={shlex.quote(image)}")
print(f"PROVENANCE_PATH={shlex.quote(prov)}")
PY
)"

test_cached_image() {
  python3 - "$IMAGE_PATH" "$PROVENANCE_PATH" "$LOCK_SOURCE_REVISION" "$LOCAL_SOURCE_SHA256" "$LOCK_HOSTED_VERSION" <<'PY'
import hashlib, json, os, sys
img, prov_path, rev, local_sha, ver = sys.argv[1:6]
if not (os.path.isfile(img) and os.path.isfile(prov_path)):
    sys.exit(1)
try:
    prov = json.load(open(prov_path, encoding="utf-8"))
except Exception:
    sys.exit(1)
actual = hashlib.sha256(open(img, "rb").read()).hexdigest()
ok = (
    prov.get("source_revision") == rev
    and prov.get("local_source_sha256") == local_sha
    and prov.get("hosted_version") == ver
    and prov.get("sha256") == actual
)
sys.exit(0 if ok else 1)
PY
}

if ! test_cached_image; then
  echo "Building pinned ESP-Hosted $LOCK_HOSTED_VERSION C6 image into $CACHE_DIR (one time)..." >&2
  args=(--output-dir "$CACHE_DIR" --source-dir "$CACHE_ROOT/src")
  if [ -n "$idf_path" ]; then
    args+=(--idf-path "$idf_path")
  fi
  "$release_tools/build-hosted-c6.sh" "${args[@]}" >&2
  if ! test_cached_image; then
    echo "ERROR: ESP-Hosted C6 image could not be built or verified in $CACHE_DIR." >&2
    exit 1
  fi
fi

echo "Embedding ESP-Hosted $LOCK_HOSTED_VERSION C6 image: $IMAGE_PATH" >&2
printf '%s\n' "$IMAGE_PATH"
