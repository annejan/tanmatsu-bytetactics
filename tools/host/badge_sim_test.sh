#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Play the start of the matches in tools/host/sim with the badge's own game
# library in rvrun, and with a PC build that counts as the badge does (TA_SSE=1).
# The two must be equal, tick by tick.
#
#   TA_SSE=1 TA_OUT=<sse> tools/host/gen_build.py && ninja -C <sse>
#   TA_TARGET=badge TA_HARNESS=1 TA_OUT=<lib> tools/host/gen_build.py && ninja -C <lib>
#   LIB=<lib> PC=<sse> tools/host/rvrun/run.sh <rv>
#   RV=<rv> PC=<sse> tools/host/badge_sim_test.sh
#
# TICKS: how many (1200, about a minute). The matches are cut there and do not
# save. LIMIT_S: seconds for a match (400).
#
# The normal PC build plays as the original, with the x87, and leaves the badge
# after some hundred ticks. With TA_SSE=1 a difference is a fault of the badge's
# library: an argument that arrives in another way, a compiler, our maths.
set -u
cd "$(dirname "$0")/../.."
rv="$(realpath "${RV:?the output folder of tools/host/rvrun/run.sh}")"; pc="$(realpath "${PC:?a PC build with TA_SSE=1}")"
out="$PWD/host/build/${SIM_OUT:-badge-sim}"; ticks="${TICKS:-1200}"
grep -q "^gamecc = -msse2" "$pc/build.ninja" || { echo "PC: not a build with TA_SSE=1"; exit 2; }
rm -rf "$out"; mkdir -p "$out"
one() {
    local name kind program f same=1; name="$(basename "$1" .scn)"
    for kind in rv pc; do
        mkdir -p "$out/$name/$kind"
        awk -v t="$ticks" '$1 == "ticks" { print "ticks", (t < $2 ? t : $2); next } $1 == "save" { next }
            ($1 == "spawn" || $1 == "console") && $2 > t { next } { print }' "$1" > "$out/$name/$kind/s.scn"
        program="$pc/totala"; [ $kind = rv ] && program="$rv/rvrun"
        (cd "$out/$name/$kind" && TA_RV_IMAGE="$rv/image.elf" TA_HOME="$PWD" TA_NO_DIALOG=1 SDL_VIDEODRIVER=dummy \
             SDL_AUDIODRIVER=dummy timeout -k 5 "${LIMIT_S:-400}" "$program" -testmode s.scn > run.log 2>&1; echo $? > code)
    done
    cd "$out/$name" || exit
    for f in code trace.txt sound.txt events.txt ui.txt; do cmp -s rv/$f pc/$f || { same=0; echo "$name $f differs"; }; done
    [ "$(cat rv/code)" = 0 ] && [ -s rv/trace.txt ] || { same=0; echo "$name exit $(cat rv/code)"; }
    if [ $same = 1 ]; then echo "$name same, $(tail -n 1 rv/trace.txt | cut -d' ' -f1) ticks"
    else echo "$name first difference: $(diff rv/trace.txt pc/trace.txt | sed -n 2p | cut -c1-60)"; fi
}
export -f one; export out rv pc ticks
printf '%s\n' "$PWD"/tools/host/sim/*.scn | xargs -P 5 -I{} bash -c 'one {}' | sort | tee "$out/result.txt"
if [ "$(grep -c ' same, ' "$out/result.txt")" = "$(ls tools/host/sim/*.scn | wc -l)" ]; then echo "BADGE SIMULATION SAME"
else echo "BADGE SIMULATION DIFFERS"; exit 1; fi
