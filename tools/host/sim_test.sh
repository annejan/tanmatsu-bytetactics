#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Play the scripted matches in tools/host/sim with the PC build and compare
# the simulation, tick by tick, with the recorded results.
#
#   tools/host/sim_test.sh [record]     TA_BIN: another build of the program. LIMIT_S: seconds for a match (300)
#
# WANT: another list of results. tools/host/sim/expected_sse.txt is for a build
# with TA_SSE=1 (gen_build.py), which plays as the badge does. This script does
# not run the badge's code: tools/host/badge_sim_test.sh does.
#
# The game's test mode writes a hash of the state after each phase of each
# tick (trace.txt), and the sounds, events and interface calls it asked for.
# tools/host/sim/expected.txt has the checksums of those files: they must
# change only with a change that is meant to change the game's behaviour.
set -u
cd "$(dirname "$0")/../.."
bin="$(realpath "${TA_BIN:-host/build/pc/totala}")"; out="$PWD/host/build/${SIM_OUT:-sim}"; want="$(realpath "${WANT:-tools/host/sim/expected.txt}")"
rm -rf "$out"; mkdir -p "$out"
one() {
    local name; name="$(basename "$1" .scn)"
    mkdir -p "$out/$name"; cp "$1" "$out/$name/s.scn"
    (cd "$out/$name" && TA_HOME="$PWD" TA_NO_DIALOG=1 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        timeout -k 5 "${LIMIT_S:-300}" "$bin" -testmode s.scn > run.log 2>&1
     code=$?
     for f in trace.txt sound.txt events.txt ui.txt; do echo "$name $f $(sha256sum < $f | cut -c1-32) lines $(wc -l < $f)"; done
     echo "$name exit $code")
}
export -f one; export out bin
printf '%s\n' tools/host/sim/*.scn | xargs -P 5 -I{} bash -c 'one {}' | sort > "$out/result.txt"
if [ "${1:-}" = record ]; then cp "$out/result.txt" "$want"; echo "recorded"; cat "$want"; exit; fi
if diff "$want" "$out/result.txt"; then echo "SIMULATION SAME ($(grep -c trace "$want") matches)"; else echo "SIMULATION DIFFERS"; exit 1; fi
