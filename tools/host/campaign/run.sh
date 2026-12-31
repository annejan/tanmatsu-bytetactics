#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Play an input script (campaign.py) on the PC with the badge's sizes and heap.
#
#   tools/host/campaign/run.sh <out folder> <script> [KiB of heap, 16496]
# It has the badge's one repair of the game ("quirk"): no end when scouts find no enemy.
#
# TA_BIN: the program, a PC build with TA_BADGE=1 (default host/build/campaign/totala).
# HOME_FROM: the out folder of an earlier run: starts with its settings and saves.
# The heap: tools/host/army/badgeheap.c (build it with tools/host/army/build.sh).
# It writes heap.txt (a line a second), run.log, ta.log in home, and shots/.
set -u
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="$(realpath -m "$1")"; script="$(realpath "$2")"; kb="${3:-16496}"
rm -rf "$out/home" "$out/shots"; mkdir -p "$out/home" "$out/shots"
if [ -n "${HOME_FROM:-}" ]; then
    cp -r "$(realpath "$HOME_FROM")/home/." "$out/home/"
else
    # The first two values allow the cheat codes for a won or lost mission.
    printf '[Total Annihilation]\nDisplaymodeDepth=int:256\nGames=int:1\n' > "$out/home/settings.ini"
fi
cp "$script" "$out/script.txt"
last=$(grep -v '^#' "$script" | tail -1 | cut -d' ' -f1)
export TA_HOME="$out/home" TA_SHOT_DIR="$out/shots" TA_SHOT_EVERY_MS="${TA_SHOT_EVERY_MS:-3600000}"
export TA_NO_DIALOG=1 TA_MEM_MB=15 TA_SCRIPT="$script" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
export BH_KB="$kb" BH_OUT="$out/heap.txt"
LD_PRELOAD="$root/host/build/army-tools/badgeheap.so" timeout -k 5 $((last / 1000 + 20)) \
    "$(realpath "${TA_BIN:-$root/host/build/campaign/totala}")" '-quirks="3.1c' '+ai.patrol-null-enemy-skip"' > "$out/run.log" 2>&1
code=$?
echo "$(basename "$out"): exit $code, least free heap $(tail -1 "$out/heap.txt" | cut -d' ' -f5) KB, failed allocations $(tail -1 "$out/heap.txt" | cut -d' ' -f11)"
grep -E "room: no|no wreck|cannot be read|match: |Out of memory|fatal|too large|gaps [1-9]" "$out/run.log" | head -"${LINES_OUT:-6}"
