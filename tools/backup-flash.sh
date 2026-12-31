#!/usr/bin/env bash
# Resumable, chunked ESP32 flash backup utility with post-read image verification.
# Designed for macOS/POSIX hosts — especially boards behind CH34x USB-UART bridges
# where continuous multi-megabyte esptool read-flash transfers can drop packets.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/.." && pwd)"
# shellcheck source=orcsdr-env.sh
source "$script_dir/orcsdr-env.sh"

port=""
baud="115200"
chip="esp32p4"
size_spec="full"
chunk_spec="512K"
max_retries=5
retry_delay=2
output=""
work_dir=""
keep_parts=0
verify=1
verify_only=""
dry_run=0
bootloader_offset=""
ptable_offset="0x8000"
app_offset="0x10000"

usage() {
  cat <<'EOF'
Usage: backup-flash.sh [options] [output_file]

Reads ESP32 flash in MD5-verified, resumable chunks with automatic retries,
assembles the backup image, and verifies its partition table, bootloader, and
application image headers/hashes via esptool image-info.

Options:
  -o, --output <file>           Output .bin file (default: .local/<chip>-backup-<stamp>.bin)
  -p, --port <device>           Serial port (auto-detected if single USB serial device)
  -b, --baud <rate>             UART baud rate (default: 115200; safe for CH34x on macOS)
      --chip <chip>             Target chip (default: esp32p4)
      --size <size|full>        Total bytes to read: full (auto from flash-id), 6M, 16M,
                                0x600000, etc. (default: full)
      --chunk-size <size>       Chunk size per esptool read-flash call (default: 512K)
      --max-retries <n>         Retries per failed chunk (default: 5)
      --retry-delay <sec>       Seconds to wait between retries (default: 2)
      --work-dir <dir>          Directory for resumable chunks (default: <output>.parts)
      --keep-parts              Keep chunk files after successful assembly
      --bootloader-offset <hex> Bootloader offset for verification (default: chip-dependent)
      --ptable-offset <hex>     Partition table offset (default: 0x8000)
      --app-offset <hex>        App offset for image-info check (default: 0x10000)
      --no-verify               Skip post-backup partition/image-info verification
      --verify-only <file>      Verify an existing backup file without reading hardware
      --dry-run                 Print the chunk plan and exit without touching hardware
  -h, --help                    Show this help

Examples:
  ./tools/backup-flash.sh --baud 115200 --size 6M -o .local/crowpanel9-factory-6mb.bin
  ./tools/backup-flash.sh --baud 460800 --size full -o .local/tab5-factory-16mb.bin
  ./tools/backup-flash.sh --verify-only .local/crowpanel9-factory-6mb.bin
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    -o|--output) output="$2"; shift 2 ;;
    -p|--port) port="$2"; shift 2 ;;
    -b|--baud) baud="$2"; shift 2 ;;
    --chip) chip="$2"; shift 2 ;;
    --size) size_spec="$2"; shift 2 ;;
    --chunk-size) chunk_spec="$2"; shift 2 ;;
    --max-retries) max_retries="$2"; shift 2 ;;
    --retry-delay) retry_delay="$2"; shift 2 ;;
    --work-dir) work_dir="$2"; shift 2 ;;
    --keep-parts) keep_parts=1; shift ;;
    --bootloader-offset) bootloader_offset="$2"; shift 2 ;;
    --ptable-offset) ptable_offset="$2"; shift 2 ;;
    --app-offset) app_offset="$2"; shift 2 ;;
    --no-verify) verify=0; shift ;;
    --verify-only) verify_only="$2"; shift 2 ;;
    --dry-run) dry_run=1; shift ;;
    -h|--help) usage; exit 0 ;;
    -*) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    *)
      if [ -n "$output" ]; then
        echo "ERROR: Unexpected extra argument: $1" >&2
        usage >&2
        exit 2
      fi
      output="$1"
      shift
      ;;
  esac
done

parse_size_arg() {
  local spec="$1"
  local allow_zero="$2"
  python3 - "$spec" "$allow_zero" <<'PY'
import re, sys
s = sys.argv[1].strip()
allow_zero = sys.argv[2] == "1"
if re.fullmatch(r"0[xX][0-9a-fA-F]+", s):
    val = int(s, 16)
elif re.fullmatch(r"\d+[KkMm]?", s):
    unit = s[-1].upper() if s[-1].isalpha() else ""
    num = int(s[:-1] if unit else s, 10)
    mult = {"": 1, "K": 1024, "M": 1024 * 1024}[unit]
    val = num * mult
else:
    sys.stderr.write(f"ERROR: Invalid size specification: {s}\n")
    sys.exit(2)
if (allow_zero and val < 0) or (not allow_zero and val <= 0):
    kind = "non-negative" if allow_zero else "positive"
    sys.stderr.write(f"ERROR: Value must be {kind}: {s}\n")
    sys.exit(2)
print(val)
PY
}

parse_bytes() {
  parse_size_arg "$1" 0
}

parse_offset() {
  parse_size_arg "$1" 1
}

if [ -z "$bootloader_offset" ]; then
  case "$chip" in
    esp32p4) bootloader_offset="0x2000" ;;
    esp32|esp32s2) bootloader_offset="0x1000" ;;
    *) bootloader_offset="0x0" ;;
  esac
fi

py="$(orcsdr_find_python)"
if ! "$py" -c 'import esptool' >/dev/null 2>&1; then
  echo "ERROR: esptool Python module not available in $py. Activate ESP-IDF or install esptool." >&2
  exit 1
fi

verify_backup() {
  local file="$1"
  if [ ! -f "$file" ]; then
    echo "ERROR: Backup file does not exist: $file" >&2
    return 1
  fi
  local actual_bytes
  actual_bytes="$(wc -c < "$file" | tr -d ' ')"
  local sha
  sha="$(orcsdr_sha256 "$file")"
  echo "=== Verifying backup: $file ==="
  echo "Size:   $actual_bytes bytes"
  echo "SHA256: $sha"

  local tmp_dir
  tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/orcsdr-backup-verify.XXXXXX")"
  trap 'rm -rf "$tmp_dir"' RETURN

  local bl_off pt_off app_off
  bl_off="$(parse_offset "$bootloader_offset")"
  pt_off="$(parse_offset "$ptable_offset")"
  app_off="$(parse_offset "$app_offset")"

  if [ "$pt_off" -le "$bl_off" ]; then
    echo "ERROR: Partition table offset ($ptable_offset) must be greater than bootloader offset ($bootloader_offset)." >&2
    return 1
  fi
  if [ "$app_off" -lt $((pt_off + 4096)) ]; then
    echo "ERROR: Application offset ($app_offset) must be at least 4096 bytes past partition table offset ($ptable_offset)." >&2
    return 1
  fi
  if [ "$actual_bytes" -lt $((pt_off + 4096)) ]; then
    echo "ERROR: Backup is too small ($actual_bytes bytes) to contain bootloader ($bootloader_offset) and partition table ($ptable_offset)." >&2
    return 1
  fi
  if [ "$actual_bytes" -le "$app_off" ]; then
    echo "ERROR: Backup is too small ($actual_bytes bytes) to contain application image at $app_offset." >&2
    return 1
  fi

  # 1. Partition table check (if ESP-IDF gen_esp32part.py is available).
  local gen_part=""
  if orcsdr_find_idf "" "6.1" >/dev/null 2>&1 && [ -f "$ORCSDR_IDF_PATH/components/partition_table/gen_esp32part.py" ]; then
    gen_part="$ORCSDR_IDF_PATH/components/partition_table/gen_esp32part.py"
  elif orcsdr_find_idf "" "" >/dev/null 2>&1 && [ -f "$ORCSDR_IDF_PATH/components/partition_table/gen_esp32part.py" ]; then
    gen_part="$ORCSDR_IDF_PATH/components/partition_table/gen_esp32part.py"
  fi

  if [ -n "$gen_part" ]; then
    python3 - "$file" "$pt_off" 4096 "$tmp_dir/ptable.bin" <<'PY'
import sys
src, off, length, dst = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
with open(src, "rb") as f:
    f.seek(off)
    data = f.read(length)
with open(dst, "wb") as out:
    out.write(data)
PY
    echo "--- Partition table ($ptable_offset) ---"
    "$py" "$gen_part" "$tmp_dir/ptable.bin"
  fi

  # 2. Bootloader image-info check.
  local bl_len=$((pt_off - bl_off))
  python3 - "$file" "$bl_off" "$bl_len" "$tmp_dir/bootloader.bin" <<'PY'
import sys
src, off, length, dst = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
with open(src, "rb") as f:
    f.seek(off)
    data = f.read(length)
with open(dst, "wb") as out:
    out.write(data)
PY
  echo "--- Bootloader image ($bootloader_offset) ---"
  local bl_info
  bl_info="$("$py" -m esptool --chip "$chip" image-info "$tmp_dir/bootloader.bin")"
  printf '%s\n' "$bl_info" | grep -E '^(Entry point:|Segments:|Flash size:|Flash freq:|Flash mode:|Chip ID:|Checksum:|Validation hash:)' || true
  if ! printf '%s\n' "$bl_info" | grep -q 'Checksum:.*(valid)'; then
    echo "ERROR: Bootloader checksum is NOT valid!" >&2
    return 1
  fi
  if printf '%s\n' "$bl_info" | grep -q 'Validation hash:' && ! printf '%s\n' "$bl_info" | grep -q 'Validation hash:.*(valid)'; then
    echo "ERROR: Bootloader SHA-256 validation hash is NOT valid!" >&2
    return 1
  fi

  # 3. Application image-info check.
  python3 - "$file" "$app_off" "$tmp_dir/app.bin" <<'PY'
import sys
src, off, dst = sys.argv[1], int(sys.argv[2]), sys.argv[3]
with open(src, "rb") as f:
    f.seek(off)
    data = f.read()
with open(dst, "wb") as out:
    out.write(data)
PY
  echo "--- Application image ($app_offset) ---"
  local app_info
  app_info="$("$py" -m esptool --chip "$chip" image-info "$tmp_dir/app.bin")"
  printf '%s\n' "$app_info" | grep -E '^(Project name:|App version:|Compile time:|ESP-IDF:|Segments:|Checksum:|Validation hash:)' || true
  if ! printf '%s\n' "$app_info" | grep -q 'Checksum:.*(valid)'; then
    echo "ERROR: Application checksum is NOT valid!" >&2
    return 1
  fi
  if printf '%s\n' "$app_info" | grep -q 'Validation hash:' && ! printf '%s\n' "$app_info" | grep -q 'Validation hash:.*(valid)'; then
    echo "ERROR: Application SHA-256 validation hash is NOT valid!" >&2
    return 1
  fi

  echo "BACKUP_VERIFY_OK bytes=$actual_bytes sha256=$sha"
}

if [ -n "$verify_only" ]; then
  verify_backup "$verify_only"
  exit 0
fi

if ! [[ "$baud" =~ ^[0-9]+$ ]] || [ "$baud" -le 0 ]; then
  echo "ERROR: --baud must be a positive integer (got '$baud')." >&2
  exit 2
fi

chunk_bytes="$(parse_bytes "$chunk_spec")"

if [ -z "$output" ]; then
  stamp="$(date +%Y%m%d-%H%M%S)"
  output="$repo_root/.local/${chip}-flash-backup-${stamp}.bin"
fi

if [ "$dry_run" -eq 1 ] && [ -z "$port" ]; then
  port="/dev/cu.usbserial-dryrun"
else
  port="$(orcsdr_resolve_port "$port" "$dry_run")"
fi

total_bytes=""
device_mac=""
if [ "$size_spec" = "full" ]; then
  if [ "$dry_run" -eq 1 ]; then
    total_bytes=$((16 * 1024 * 1024))
  else
    echo "Detecting flash size on $port..."
    flash_out="$("$py" -m esptool --chip "$chip" --port "$port" --baud "$baud" flash-id)"
    printf '%s\n' "$flash_out"
    size_mb="$(printf '%s\n' "$flash_out" | sed -n 's/^Detected flash size:[[:space:]]*\([0-9]*\)MB.*/\1/p' | head -n1)"
    device_mac="$(printf '%s\n' "$flash_out" | sed -n 's/^MAC:[[:space:]]*\([0-9a-fA-F:]*\).*/\1/p' | head -n1)"
    if [ -z "$size_mb" ]; then
      echo "ERROR: Could not parse detected flash size; pass --size explicitly (e.g. --size 16M)." >&2
      exit 1
    fi
    total_bytes=$((size_mb * 1024 * 1024))
  fi
else
  total_bytes="$(parse_bytes "$size_spec")"
fi

if [ -z "$work_dir" ]; then
  work_dir="${output}.parts"
fi

# Resolve output and work_dir without touching disk (safe for --dry-run).
output="$(python3 -c 'import os, sys; print(os.path.abspath(sys.argv[1]))' "$output")"
work_dir="$(python3 -c 'import os, sys; print(os.path.abspath(sys.argv[1]))' "$work_dir")"
case "$output" in
  "$work_dir"|"$work_dir"/*)
    echo "ERROR: --output ($output) must not be inside --work-dir ($work_dir)." >&2
    exit 2
    ;;
esac

chunk_count=$(( (total_bytes + chunk_bytes - 1) / chunk_bytes ))

echo "Flash backup plan:"
echo "  Chip:       $chip"
echo "  Port:       $port"
echo "  Baud:       $baud"
echo "  Total size: $total_bytes bytes ($(printf '0x%x' "$total_bytes"))"
echo "  Chunk size: $chunk_bytes bytes ($chunk_count chunks)"
echo "  Work dir:   $work_dir"
echo "  Output:     $output"

if [ "$dry_run" -eq 1 ]; then
  echo "BACKUP_DRY_RUN_OK chunks=$chunk_count total_bytes=$total_bytes baud=$baud"
  exit 0
fi

mkdir -p "$(dirname "$output")" "$work_dir"

meta_file="$work_dir/.orcsdr-backup-meta.json"
python3 - "$meta_file" "$work_dir" "$chip" "$total_bytes" "$chunk_bytes" "$device_mac" <<'PY'
import glob, json, os, sys
meta_path, work_dir, chip, total_bytes, chunk_bytes, mac = (
    sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]), sys.argv[6]
)
current = {
    "version": 1,
    "chip": chip,
    "total_bytes": total_bytes,
    "chunk_bytes": chunk_bytes,
    "device_mac": mac,
}
if os.path.isfile(meta_path):
    try:
        prev = json.load(open(meta_path, encoding="utf-8"))
    except Exception as exc:
        sys.stderr.write(f"ERROR: Unreadable backup metadata {meta_path}: {exc}\n")
        sys.exit(1)
    for k in ("chip", "total_bytes", "chunk_bytes"):
        if prev.get(k) != current[k]:
            sys.stderr.write(
                f"ERROR: Work directory {work_dir} belongs to an incompatible backup "
                f"({k}: existing={prev.get(k)!r} vs requested={current[k]!r}). "
                f"Use a fresh --work-dir or resume with matching parameters.\n"
            )
            sys.exit(1)
    if prev.get("device_mac") and mac and prev.get("device_mac") != mac:
        sys.stderr.write(
            f"ERROR: Work directory {work_dir} belongs to a different device "
            f"(MAC existing={prev.get('device_mac')} vs current={mac}).\n"
        )
        sys.exit(1)
    if not prev.get("device_mac") and mac:
        prev["device_mac"] = mac
        with open(meta_path, "w", encoding="utf-8") as fh:
            json.dump(prev, fh, indent=2)
            fh.write("\n")
else:
    existing_parts = glob.glob(os.path.join(work_dir, "part-*.bin"))
    if existing_parts:
        sys.stderr.write(
            f"ERROR: Work directory {work_dir} contains existing part-*.bin files without "
            f"{os.path.basename(meta_path)}; refusing to reuse unverified chunks.\n"
        )
        sys.exit(1)
    with open(meta_path, "w", encoding="utf-8") as fh:
        json.dump(current, fh, indent=2)
        fh.write("\n")
PY

part_files=()
for ((idx = 0; idx < chunk_count; idx++)); do
  off=$((idx * chunk_bytes))
  rem=$((total_bytes - off))
  len=$chunk_bytes
  if [ "$rem" -lt "$len" ]; then
    len=$rem
  fi
  off_hex="$(printf '0x%x' "$off")"
  len_hex="$(printf '0x%x' "$len")"
  part="$(printf '%s/part-%04d-%s-%s.bin' "$work_dir" "$idx" "$off_hex" "$len_hex")"
  part_files+=("$part")

  if [ -f "$part" ] && [ "$(wc -c < "$part" | tr -d ' ')" -eq "$len" ]; then
    echo "=== Chunk $((idx + 1))/$chunk_count ($off_hex, $len bytes): already complete, skipping ==="
    continue
  fi

  attempt=1
  while true; do
    rm -f "$part"
    echo "=== Chunk $((idx + 1))/$chunk_count ($off_hex, $len bytes) [attempt $attempt/$max_retries] ==="
    if "$py" -m esptool --chip "$chip" --port "$port" --baud "$baud" \
      read-flash "$off_hex" "$len_hex" "$part"; then
      if [ -f "$part" ] && [ "$(wc -c < "$part" | tr -d ' ')" -eq "$len" ]; then
        break
      fi
    fi
    if [ "$attempt" -ge "$max_retries" ]; then
      echo "ERROR: Chunk $((idx + 1))/$chunk_count ($off_hex) failed after $max_retries attempts." >&2
      echo "To resume from completed chunks in $work_dir, run:" >&2
      echo "  $0 --chip \"$chip\" --port \"$port\" --baud \"$baud\" --size \"$total_bytes\" --chunk-size \"$chunk_bytes\" --work-dir \"$work_dir\" --output \"$output\"" >&2
      exit 1
    fi
    attempt=$((attempt + 1))
    sleep "$retry_delay"
  done
done

tmp_out="$(mktemp "$(dirname "$output")/.$(basename "$output").XXXXXX.tmp")"
trap 'rm -f "${tmp_out:-}"' EXIT
cat "${part_files[@]}" > "$tmp_out"
assembled_bytes="$(wc -c < "$tmp_out" | tr -d ' ')"
if [ "$assembled_bytes" -ne "$total_bytes" ]; then
  rm -f "$tmp_out"
  echo "ERROR: Assembled size mismatch: got $assembled_bytes bytes, expected $total_bytes." >&2
  exit 1
fi
mv -f "$tmp_out" "$output"
tmp_out=""

if [ "$verify" -eq 1 ]; then
  verify_backup "$output"
fi

if [ "$keep_parts" -eq 0 ]; then
  rm -f "${part_files[@]}" "$meta_file"
  rmdir "$work_dir" 2>/dev/null || true
fi

echo
echo "BACKUP_COMPLETE file=$output bytes=$assembled_bytes"
echo "To restore later:"
echo "  python -m esptool --chip $chip --port $port --baud $baud write-flash 0x0 \"$output\""
