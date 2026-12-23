#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Run the PC build with no screen and no sound card, and keep its pictures.
# Usage: tools/host/run_headless.sh <out folder> <milliseconds> [script file] [game options...]
# TA_BIN: another build of the program.
# The script format is in components/totala/port/host_sdl (TA_SCRIPT).
set -u
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$1"; ms="$2"; script="${3:-}"; shift 2; [ $# -gt 0 ] && shift
rm -rf "$out"; mkdir -p "$out/home" "$out/shots"
export TA_HOME="${TA_HOME:-$out/home}" TA_SHOT_DIR="$out/shots" TA_EXIT_AFTER_MS="$ms" TA_NO_DIALOG=1
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
[ -n "$script" ] && export TA_SCRIPT="$script"
timeout $((ms / 1000 + 20)) "${TA_BIN:-$root/host/build/pc/totala}" "$@" > "$out/run.log" 2>&1
echo "exit code $?"
