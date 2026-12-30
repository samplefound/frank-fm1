#!/bin/bash
# Draws Frank × FM-1's three screens on the Mac and checks how they behave: the real
# app/screen.c and player, running in M-VAVE's open browser engine (web/engine) built natively
# with the browser build's flags, driven by tools/screens/screens.c through the simulator's own
# entry points. Writes each screen as a PNG, at 1x and 3x.
#   tools/screens/run.sh [output folder]      default: build/screens
# To watch what the firmware asks of the engine, a few of the engine's functions are renamed when
# they are compiled here, and screens.c stands in front of them: the audio gate, the MIDI input
# queue, local MIDI, Bluetooth status, flash reads, writes and erases, track roles and sources.
# Nothing else changes.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
dest="${1:-$root/build/screens}"
mkdir -p "$dest"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
inc=(-I"$root/web/engine" -I"$root/web/synth" -I"$root/third_party/synth" -I"$root/sdk/include" -I"$root/app/synth" -I"$root/app")
cf=(-std=c11 -O2 -fwrapv -fno-fast-math -ffp-contract=off -DFM1_HOST_TEST -DFM1_OPEN_WEB
    -Wall -Wextra -Werror -Wno-unused-function -Wno-array-parameter)
objects=()
cd "$root"
for source in $(find app web third_party/synth -name '*.c' -not -path 'app/board/*' | sort); do
    object="$out/$(echo "$source" | tr / _).o"
    extra=()
    case "$source" in
        web/engine/Simulator.c) extra=(-Dfm1_web_pause=sim_real_pause -Dfm1_midi_post=sim_real_midi_post
                                       -Dfm1_ble_get_status=sim_real_ble_get_status -Dfm1_flash_write=sim_real_flash_write
                                       -Dfm1_flash_read=sim_real_flash_read -Dfm1_flash_erase=sim_real_flash_erase) ;;
        web/engine/sound.c) extra=(-Dgroove_track_role_set=sim_real_role_set -Dgroove_source_set=sim_real_source_set) ;;
        app/midi_router.c) extra=(-Dgroove_midi_local=sim_real_midi_local) ;;
    esac
    clang "${cf[@]}" "${inc[@]}" ${extra[@]+"${extra[@]}"} -c "$source" -o "$object"
    objects+=("$object")
done
# SCREENS_DRIVER swaps in another driver over the same build: play.sh's play.c, which borrows screens.c's helpers.
clang "${cf[@]}" "${inc[@]}" -I"$root/app/generate" -I"$here" -c "${SCREENS_DRIVER:-$here/screens.c}" -o "$out/screens.o"
# midi_router.c refers weakly to two panel hooks no build defines; Apple's linker wants that said.
# GNU's linker lets a weak one stay undefined by itself.
weak=()
[ "$(uname)" = Darwin ] && weak=(-Wl,-U,_groove_midi_panel_reset -Wl,-U,_groove_midi_panel_track_reset)
clang -o "$out/screens" "$out/screens.o" "${objects[@]}" -lm ${weak[@]+"${weak[@]}"}
"$out/screens" "$dest"
