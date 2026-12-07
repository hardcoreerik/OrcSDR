#!/bin/sh
# No-RF check of scene.py: each station cut back out of the mixed buffer goes through OrcSDR's own host receivers (D-STAR through the
# ideal-discriminator test slicer, see verify.py). Run in Linux/WSL:  sh verify_scene.sh <scene dir> [build dir]
set -e
S=$1; B=${2:-/var/tmp/dvscene}; R=$(cd "$(dirname "$0")/../.." && pwd); C=$S/check
mkdir -p "$B/out"
cmake -S "$R/components/orcsdr_digital_voice_rx" -B "$B/rx" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$B/rx" -j8 >/dev/null
cmake -S "$R/tests/digital_voice_live" -B "$B/live" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$B/live" -j8 --target dv_voice_replay nxdn_lab_replay >/dev/null
for s in mbelib imbe7200x4400 ecc; do cc -std=gnu11 -O2 -w -I"$R/components/mbelib" -c "$R/components/mbelib/$s.c" -o "$B/$s.o"; done
g++ -std=c++17 -O2 -I"$R/apps/orcsdr-tab5/ui" -I"$R/components/mbelib" "$R/tools/dv_pluto/p25_check.cpp" "$R/apps/orcsdr-tab5/ui/p25_decoder_core.cpp" \
  "$R/apps/orcsdr-tab5/ui/p25_voice.cpp" "$B/mbelib.o" "$B/imbe7200x4400.o" "$B/ecc.o" -lm -o "$B/p25_check"
while read -r name mode hz; do
  echo "== $name $mode $hz"
  rm -rf "$B/out/$name"; mkdir -p "$B/out/$name"
  case $mode in
    dmr)    "$B/live/dv_voice_replay" "$C/$name.cu8" "$hz" "$B/out/$name" lb | head -3 || echo "FAILED $?"; ls "$B/out/$name" ;;
    nxdn48) "$B/live/nxdn_lab_replay" 48 "$C/$name.cs16" "$B/out/$name/bits" "$B/out/$name/pcm" 4096 compact || echo "FAILED $?" ;;
    nxdn96) "$B/live/nxdn_lab_replay" 96 "$C/$name.cs16" "$B/out/$name/bits" "$B/out/$name/pcm" 4096 compact || echo "FAILED $?" ;;
    p25)    "$B/p25_check" "$C/$name.cf32" "$B/out/$name/speech.s16" || echo "FAILED $?" ;;
    ysf)    "$B/rx/orcsdr_ysf_iq_cli" "$C/$name.cf32" > "$B/out/$name/events" 2> "$B/out/$name/summary" || echo "FAILED $?"
            echo "events $(wc -l < "$B/out/$name/events")"; grep -m1 ORC "$B/out/$name/events" | cut -c1-300 || true; cut -c1-300 "$B/out/$name/summary" ;;
    dstar)  python3 "$R/tools/dv_pluto/verify.py" dstar "$C/$name.npz" "$(find "$B/rx" -name orcsdr_dv_rx_cli -type f)" | cut -c1-300 || echo "FAILED $?" ;;
  esac
done < "$C/list.txt"
