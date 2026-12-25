#!/usr/bin/env bash
# Tests and packages the OrcSDR web console (components/orcsdr-web).
#
#   bash tools/ci/build-web-console.sh --version nightly-abc1234 --out dist/web-console [--bridge]
#
# Runs the node tests, the vite build + tsc, the server bundle, then
# tools/release/build_web_console.py. --bridge builds orcsdr-pi-bridge in a
# Debian bookworm container (the Pi OS base, so its glibc matches) and puts it in
# the linux-arm64 package; it needs an arm64 machine with docker.
set -euo pipefail

version=""
out="dist/web-console"
bridge=0
while [ $# -gt 0 ]; do
  case "$1" in
    --version) version=${2:?}; shift 2 ;;
    --out) out=${2:?}; shift 2 ;;
    --bridge) bridge=1; shift ;;
    *) echo "build-web-console.sh: unknown option $1" >&2; exit 2 ;;
  esac
done
[ -n "$version" ] || { echo "build-web-console.sh: --version is required" >&2; exit 2; }

repo=$(cd "$(dirname "$0")/../.." && pwd)
cd "$repo/components/orcsdr-web"
npm ci --no-audit --no-fund
npm test
npm run build
npm run bundle
cd "$repo"

args=()
if [ "$bridge" -eq 1 ]; then
  arch=$(uname -m)
  if [ "$arch" != aarch64 ] && [ "$arch" != arm64 ]; then
    echo "build-web-console.sh: --bridge needs an arm64 machine (this is $arch)" >&2
    exit 2
  fi
  mkdir -p "$repo/out-bridge"
  docker run --rm -v "$repo:/src" -w /src \
    debian:bookworm@sha256:b67460dbc208490b4a9bc304fbf64bdbba683ac535343686e2fe5639eeffd9e6 \
    sh -c 'set -e
      apt-get update -qq
      apt-get install -y -qq --no-install-recommends cmake g++ make pkg-config librtlsdr-dev >/dev/null
      cmake -S apps/orcsdr-pi -B /tmp/b -DCMAKE_BUILD_TYPE=Release >/dev/null
      cmake --build /tmp/b --target orcsdr-pi-bridge -j"$(nproc)"
      install -m 755 /tmp/b/orcsdr-pi-bridge /src/out-bridge/orcsdr-pi-bridge'
  file "$repo/out-bridge/orcsdr-pi-bridge" || true
  args+=(--bridge "$repo/out-bridge/orcsdr-pi-bridge")
fi

python3 tools/release/build_web_console.py --version "$version" --out "$out" --skip-build "${args[@]}"
ls -l "$out"
