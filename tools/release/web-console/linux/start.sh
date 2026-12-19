#!/bin/sh
# Runs the OrcSDR web console in this terminal (Ctrl-C stops it), with the
# settings in orcsdr-web.env next to this script. For a service, use install.sh.
here=$(cd "$(dirname "$0")" && pwd)
exec "$here/runtime/node" --env-file-if-exists="$here/orcsdr-web.env" "$here/app/server.mjs"
