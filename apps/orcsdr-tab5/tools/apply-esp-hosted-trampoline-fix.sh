#!/usr/bin/env bash
# macOS/POSIX equivalent of apply-esp-hosted-trampoline-fix.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
app_root="$(cd "$script_dir/.." && pwd)"
repo_root="$(git -C "$app_root" rev-parse --show-toplevel)"
app_relative="$(git -C "$app_root" rev-parse --show-prefix)"
app_relative="${app_relative%/}"

hosted_manifest="$app_root/managed_components/espressif__esp_hosted/idf_component.yml"
if [ ! -f "$hosted_manifest" ]; then
  echo "ERROR: Missing ESP-Hosted manifest: $hosted_manifest" >&2
  exit 1
fi

hosted_version="$(sed -n 's/^version:[[:space:]]*\([^[:space:]]*\).*/\1/p' "$hosted_manifest" | head -n1)"
hosted_version="${hosted_version%\"}"
hosted_version="${hosted_version#\"}"
hosted_version="${hosted_version%\'}"
hosted_version="${hosted_version#\'}"

patch_files=()
patch_names=()
if [ "$hosted_version" = "3.1.0" ]; then
  patch_files=(
    "esp-hosted-trampoline-null-delete.patch"
    "esp-hosted-sdio-unresponsive-failure.patch"
    "esp-hosted-3.1.0-sdio-credit-deadline.patch"
    "esp-hosted-3.1.0-sdio-aligned-packet-buffers.patch"
  )
  patch_names=(
    "trampoline null-delete"
    "SDIO unresponsive failure event (#106)"
    "SDIO credit elapsed-time deadline (3.1.0)"
    "SDIO aligned packet buffers (3.1.0)"
  )
elif [ "$hosted_version" = "3.0.6" ]; then
  patch_files=(
    "esp-hosted-trampoline-null-delete.patch"
    "esp-hosted-detached-task-handle.patch"
    "esp-hosted-sdio-unresponsive-failure.patch"
    "esp-hosted-sdio-credit-deadline.patch"
    "esp-hosted-sdio-aligned-packet-buffers.patch"
  )
  patch_names=(
    "trampoline null-delete"
    "detached task handle (#103)"
    "SDIO unresponsive failure event (#106)"
    "SDIO credit elapsed-time deadline"
    "SDIO aligned packet buffers"
  )
else
  echo "ERROR: No local patch set for ESP-Hosted ${hosted_version}." >&2
  exit 1
fi

for i in "${!patch_files[@]}"; do
  patch="$script_dir/patches/${patch_files[$i]}"
  name="${patch_names[$i]}"
  if git -C "$repo_root" apply --check --ignore-space-change --directory="$app_relative" -- "$patch" 2>/dev/null; then
    git -C "$repo_root" apply --ignore-space-change --directory="$app_relative" -- "$patch" || {
      echo "ERROR: Unable to apply the ESP-Hosted ${name} patch." >&2
      exit 1
    }
    continue
  fi
  if ! git -C "$repo_root" apply --reverse --check --ignore-space-change --directory="$app_relative" -- "$patch" 2>/dev/null; then
    echo "ERROR: The installed ESP-Hosted component does not match the ${name} patch." >&2
    exit 1
  fi
done
