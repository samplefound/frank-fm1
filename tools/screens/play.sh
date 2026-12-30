#!/bin/bash
# Draws the FM-1's screens for Frank x FM-1's Play page: play.c over run.sh's build.
#   tools/screens/play.sh [output folder]      default: build/screens/play
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
dest="${1:-$root/build/screens/play}"
mkdir -p "$dest"
SCREENS_DRIVER="$here/play.c" exec "$here/run.sh" "$dest"
