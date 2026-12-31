#!/usr/bin/env bash
# macOS/POSIX equivalent of apply-m5gfx-tab5-pageflip.ps1.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
app_root="$(cd "$script_dir/.." && pwd)"
patch="$script_dir/patches/m5gfx-tab5-pageflip.patch"
repo_root="$(git -C "$app_root" rev-parse --show-toplevel)"
app_relative="$(git -C "$app_root" rev-parse --show-prefix)"
app_relative="${app_relative%/}"

if git -C "$repo_root" apply --check --ignore-space-change --directory="$app_relative" -- "$patch" 2>/dev/null; then
  git -C "$repo_root" apply --ignore-space-change --directory="$app_relative" -- "$patch"
  exit 0
fi

if ! git -C "$repo_root" apply --reverse --check --ignore-space-change --directory="$app_relative" -- "$patch" 2>/dev/null; then
  echo "ERROR: The installed M5GFX component does not match the Tab5 page-flip patch." >&2
  exit 1
fi
