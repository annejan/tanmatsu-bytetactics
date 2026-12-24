#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Counts the calls to the card (stat, opendir, open) while the PC program
# starts and loads a skirmish by script, with ta_path.c as the badge compiles
# it and names found without regard to letter case, as on FAT (card_calls.c).
#
#   test/card_calls.sh <build folder> <ta_path.c> <one|two> <name>
#
# The build folder is one of tools/host/gen_build.py, already built; nothing
# in it is changed. one: settings in the game's folder. two: in a folder
# "test" below it, as TA_HOME=/sd/totala/test on the badge. The game's folder
# is copied (a reflink where the file system can) to host/build/runs/names.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
build=$(realpath "$1"); src=$(realpath "$2"); layout=$3
game=${TA_GAME_DIR:-$HOME/.local/share/Steam/steamapps/common/Total Annihilation}
out="$root/host/build/runs/names/$4"
rm -rf "$out"; mkdir -p "$out"
trap 'rm -rf "$out/card"' EXIT
cp -r --reflink=auto "$game" "$out/card"
chmod -R u+w "$out/card"
# The badge has no movies and no Windows programs on its card.
rm -rf "$out/card/Data"; rm -f "$out"/card/*.dll "$out"/card/*.EXE

gcc -m32 -O2 -Wall -Wextra -Werror -D_GNU_SOURCE -shared -fPIC -o "$out/card_calls.so" "$here/card_calls.c" -ldl
flags=$(sed -n 's/^native = //p' "$build/build.ninja")
gcc $flags -DTA_PATH_ROOT_NAMES=1 -DTA_PATH_FOLD_SCAN=0 -I"$here/.." -c "$src" -o "$out/ta_path.o"
link=$(cd "$build" && ninja -t commands totala | tail -1)
link=${link//native\/port_host_common_ta_path.o/$out/ta_path.o}
link=${link/-o totala/-o $out/totala}
(cd "$build" && eval "$link") > "$out/link.log" 2>&1

cat > "$out/script.txt" <<'LIST'
4000 click 190 406
6000 click 507 187
8000 click 550 445
LIST
home="$out/card"; [ "$layout" = two ] && home="$out/card/test"
TA_CARD_LOG="$out/calls.txt" LD_PRELOAD="$out/card_calls.so" TA_DATA_DIR="$out/card" TA_HOME="$home" \
    TA_SCRIPT="$out/script.txt" TA_SHOT_DIR="$out" TA_SHOT_EVERY_MS=16000 TA_EXIT_AFTER_MS=17000 TA_NO_DIALOG=1 \
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 60 "$out/totala" > "$out/run.log" 2>&1 && code=0 || code=$?
echo "$4 ($layout): exit code $code"
# The badge keeps archives open (tan_file.c), so they are counted apart.
awk '
{ part = $1 < 8000 ? "start and menus" : "loading the match"
  p = tolower($0); kind = p ~ /\.(hpi|ufo|ccx|gp3)$/ ? "archives" : "others"
  n[part "  " kind "  " $2 "  " $3]++ }
END { for (k in n) print "  " k "  " n[k] }' "$out/calls.txt" | sort
