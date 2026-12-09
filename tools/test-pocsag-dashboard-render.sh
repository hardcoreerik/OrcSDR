#!/usr/bin/env bash
# No-flicker regression for the POCSAG dashboard (tests/pocsag_dashboard_render_tests.cpp).
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root"
build_dir="$(mktemp -d)"
trap 'rm -rf "$build_dir"' EXIT

g++ -std=c++17 -Wall -Wextra -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Itests/pocsag_dashboard_render/mock -Iapps/orcsdr-tab5/ui -Iapps/orcsdr-tab5/core \
  tests/pocsag_dashboard_render_tests.cpp apps/orcsdr-tab5/ui/pocsag_dashboard.cpp \
  apps/orcsdr-tab5/core/pager_app_layer.cpp apps/orcsdr-tab5/core/pager_forecast.cpp \
  apps/orcsdr-tab5/ui/freq_keypad.cpp apps/orcsdr-tab5/ui/focus_nav.cpp apps/orcsdr-tab5/ui/screen_controller.cpp -o "$build_dir/pocsag_render"
"$build_dir/pocsag_render"
