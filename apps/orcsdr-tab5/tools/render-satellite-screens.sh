#!/usr/bin/env bash
# Host-renders the Satellite dashboard's six pages to PNG with real M5GFX (LovyanGFX SDL platform; no window opens).
# Needs SDL2 (brew install sdl2) and an M5GFX checkout at the managed-component version (0.2.27).
#   tools/render-satellite-screens.sh [out_dir]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
app="$(cd "$here/.." && pwd)"
repo="$(cd "$app/../.." && pwd)"
out="${1:-$repo/docs/user-guide/images/satellite}"
gfx="${M5GFX_DIR:-$repo/build/hostgfx/M5GFX}"
if [ ! -d "$gfx/src" ]; then
  git clone --depth 1 --branch 0.2.27 https://github.com/m5stack/M5GFX.git "$gfx"
fi
obj="$repo/build/hostgfx/obj"
mkdir -p "$obj" "$out"
src="$gfx/src"
cflags="-O1 -isystem $src $(sdl2-config --cflags)"
gfx_sources=(
  "$src"/lgfx/v1/*.cpp "$src"/lgfx/v1/misc/*.cpp "$src"/lgfx/v1/platforms/sdl/*.cpp
  "$src"/lgfx/v1/panel/Panel_Device.cpp "$src"/lgfx/v1/panel/Panel_HasBuffer.cpp
  "$src"/lgfx/v1/panel/Panel_FrameBufferBase.cpp "$src"/lgfx/utility/*.c
  "$src"/lgfx/Fonts/efont/*.c "$src"/lgfx/Fonts/IPA/*.c
)
objs=()
for f in "${gfx_sources[@]}"; do
  o="$obj/$(echo "${f#$src/}" | tr '/' '_').o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    case "$f" in
      *.c) cc $cflags -w -c "$f" -o "$o" ;;
      *) c++ -std=c++17 $cflags -w -c "$f" -o "$o" ;;
    esac
  fi
  objs+=("$o")
done
ui="$app/ui"
c++ -std=c++17 -O1 -Wall -Wextra $cflags -I"$ui" \
  "$here/render_satellite_screens.cpp" "$ui"/satellite_{dashboard,model,ui,catalog,orbit}.cpp "$ui/ft8_world_data.cpp" \
  "${objs[@]}" $(sdl2-config --libs) -o "$obj/render_satellite_screens"
"$obj/render_satellite_screens" "$out"
