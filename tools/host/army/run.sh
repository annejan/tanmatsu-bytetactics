#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Play one test-mode scenario with the badge's heap (badgeheap.c).
#
#   tools/host/army/run.sh <out folder> <scenario> [KiB of heap, 17728]
#
# TA_BIN: the program, a PC build with TA_BADGE=1 (tools/host/gen_build.py).
# UNITS: the unit limit of a player (the game's totala.ini).
set -u
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="$(realpath -m "$1")"; kb="${3:-17728}"
mkdir -p "$out"; cp "$2" "$out/s.scn"; rm -f "$out/settings.ini" "$out/totala.ini"
[ -n "${UNITS:-}" ] && printf '[Preferences]\nUnitLimit=%s\n' "$UNITS" > "$out/totala.ini"
bin="$(realpath "${TA_BIN:-$root/host/build/army/totala}")"
cd "$out" || exit 1
TA_HOME="$out" TA_NO_DIALOG=1 TA_MEM_MB=15 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    BH_KB="$kb" BH_OUT="$out/heap.txt" LD_PRELOAD="$root/host/build/army-tools/badgeheap.so" \
    timeout -k 5 "${LIMIT_S:-300}" "$bin" -testmode s.scn > run.log 2>&1
code=$?
echo "$(basename "$out"): exit $code; $(tail -1 heap.txt)"
grep -E "room:|Out of memory|fatal|touched page|sim block|testmode" run.log | tail -"${LINES_OUT:-6}"
