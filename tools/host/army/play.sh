#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Play an input script (play.py) with the badge's heap (badgeheap.c).
#
#   tools/host/army/play.sh <out folder> <script> [KiB of heap, 17728]
# It has the badge's one repair of the game ("quirk"): no end when scouts find no enemy.
#
# TA_BIN: the program, a PC build with TA_BADGE=1. MAP: the skirmish map.
# WIDTH: 640 for a match at 640x480, the default is the program's (800 with TA_BADGE=1).
# UNITS: the unit limit of a player. BH_LATER_S, BH_LATER_KB: see badgeheap.c.
set -u
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="$(realpath -m "$1")"; script="$(realpath "$2")"; kb="${3:-17728}"
rm -rf "$out/home"; mkdir -p "$out/home"
[ -n "${UNITS:-}" ] && printf '[Preferences]\nUnitLimit=%s\n' "$UNITS" > "$out/home/totala.ini"
# The first two values allow all cheat codes; the code itself is too long for the chat line. The match goes on without commanders.
{ printf '[Total Annihilation]\nDisplaymodeDepth=int:256\nGames=int:1\nSkirmishCommanderDeath=int:0\n'
  [ -n "${WIDTH:-}" ] && printf 'DisplaymodeWidth=int:%s\nDisplaymodeHeight=int:480\n' "$WIDTH"
  [ -n "${MAP:-}" ] && echo "SkirmishMap=str:$MAP"; } > "$out/home/settings.ini"
cp "$out/home/settings.ini" "$out/settings.start"
last=$(tail -1 "$script" | cut -d' ' -f1)
export TA_HOME="$out/home" TA_SHOT_DIR="$out/shots" TA_NO_DIALOG=1 TA_MEM_MB=15 TA_SCRIPT="$script"
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy BH_KB="$kb" BH_OUT="$out/heap.txt"
rm -rf "$out/shots"; mkdir -p "$out/shots"
LD_PRELOAD="$root/host/build/army-tools/badgeheap.so" timeout -k 5 $((last / 1000 + 30)) \
    "$(realpath "${TA_BIN:-$root/host/build/army/totala}")" '-quirks="3.1c' '+ai.patrol-null-enemy-skip"' > "$out/run.log" 2>&1
code=$?
echo "$(basename "$out"): exit $code; $(tail -1 "$out/heap.txt")"
grep -E "room:|Out of memory|fatal|touched page|sim block" "$out/run.log" | tail -"${LINES_OUT:-6}"
