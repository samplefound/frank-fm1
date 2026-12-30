#!/bin/bash
# Writes page/grooves.js, KB × FM-1's preview grooves, from the FM-1's own Generate engine
# (app/generate), built on the Mac with the firmware's per-file flags as tools/genplay builds it.
#   tools/genpreview/run.sh             writes page/grooves.js
#   tools/genpreview/run.sh --check     writes nothing; fails if page/grooves.js isn't what the
#                                       engine makes now (page/test/run.sh runs this)
#   tools/genpreview/run.sh --routes F  also writes the player's routing of those grooves to F, for
#                                       page/test/banks.js to hold the page's routing to
# Run it after any change to app/generate, then rebuild the pages (page/build.py).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
inc=(-I"$root/app/generate" -I"$root/app" -I"$root/app/synth" -I"$root/sdk/include")
cf=(-O2 -std=gnu11 -fwrapv -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror -DFM1_HOST_TEST)
clang "${cf[@]}" "${inc[@]}" -c "$root/app/generate/gen_engine.c" -o "$out/gen_engine.o"
clang "${cf[@]}" "${inc[@]}" -c "$here/genpreview.c" -o "$out/genpreview.o"
clang -o "$out/genpreview" "$out/genpreview.o" "$out/gen_engine.o" -lm
"$out/genpreview" grooves > "$out/grooves.js"
case "${1:-}" in
    --check)
        if ! cmp -s "$out/grooves.js" "$root/page/grooves.js"; then
            echo "page/grooves.js is not what app/generate makes now:"
            diff "$root/page/grooves.js" "$out/grooves.js" | head -20 || true
            echo "Run tools/genpreview/run.sh to write it again, then rebuild the pages."
            exit 1
        fi
        echo "preview grooves: page/grooves.js is what app/generate makes, byte for byte" ;;
    --routes)
        [ -n "${2:-}" ] || { echo "--routes needs a file to write" >&2; exit 2; }
        if ! cmp -s "$out/grooves.js" "$root/page/grooves.js"; then
            echo "page/grooves.js is out of date; run tools/genpreview/run.sh" >&2
            exit 1
        fi
        "$out/genpreview" routes > "$2" ;;
    "")
        cp "$out/grooves.js" "$root/page/grooves.js"
        echo "wrote page/grooves.js" ;;
    *) echo "usage: tools/genpreview/run.sh [--check | --routes FILE]" >&2; exit 2 ;;
esac
