#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Start every campaign mission with the badge's heap, play it and save it.
#
#   tools/host/campaign/sweep.sh <out folder> [jobs, 4] [lines "side campaign mission" on stdin with -]
#   STEPS: what to do after the start (default "play 14;save s")
#
# Without "-": all 175 missions, 35 s each. A line for each in result.txt:
# side, campaign, mission, exit code, least free heap (KB), free heap before the
# save (KB), failed allocations, most units in the log, block written (KB), size of the save, what went wrong.
# The pictures of a mission stay as one small sheet.png in its folder.
set -u
here="$(cd "$(dirname "$0")" && pwd)"
export here out steps
out="$(realpath -m "$1")"; steps="${STEPS:-play 14;save s}"; mkdir -p "$out"
all() {
    local c n
    c=0; for n in 25 12 5 10 17 14 0 1; do for ((i = 0; i < n; i++)); do echo "arm $c $i"; done; c=$((c + 1)); done
    c=0; for n in 6 13 20 15 25 12; do for ((i = 0; i < n; i++)); do echo "core $c $i"; done; c=$((c + 1)); done
}
one() {
    local d="$out/$1-$2-$3" code log
    mkdir -p "$d"
    python3 "$here/campaign.py" "mission $1 $2 $3;start;$steps;quit" > "$d.txt"
    code=$("$here/run.sh" "$d" "$d.txt" | grep -o 'exit [0-9]*' | cut -d' ' -f2)
    log="$d/run.log"
    printf '%s %s %s\texit %s\tleast %s\tbefore %s\tfailed %s\tunits %s\tblock %s\tsave %s\t%s\n' "$1" "$2" "$3" "$code" \
        "$(tail -1 "$d/heap.txt" | cut -d' ' -f5)" \
        "$(grep -o 'a save: .*' "$log" | head -1 | grep -o 'has [0-9]*' | cut -d' ' -f2)" \
        "$(tail -1 "$d/heap.txt" | cut -d' ' -f11)" \
        "$(grep -o '[0-9]* units' "$log" | sort -n | tail -1 | cut -d' ' -f1)" \
        "$(grep -o 'touched [0-9]* KiB, last' "$log" | tail -1 | grep -o '[0-9]*')" \
        "$(stat -c %s "$d"/home/SAVEGAME/*.SAV 2>/dev/null | tail -1)" \
        "$(grep -E 'room: no|cannot be read|match: |Out of memory|fatal|gaps [1-9]' "$log" | head -1 | cut -c12-120)"
    montage "$d"/shots/*.ppm -tile x1 -geometry 256x+2+2 "$d/sheet.png" && rm -f "$d"/shots/*.ppm
}
export -f one
if [ "${3:-}" = - ]; then cat; else all; fi | xargs -P "${2:-4}" -L1 bash -c 'one $0 $1 $2' | tee "$out/result.txt"
