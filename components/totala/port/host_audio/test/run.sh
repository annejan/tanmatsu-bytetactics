#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Builds test_music.c for the PC and runs it on files that ffmpeg makes, and
# on tracks of the game when it is installed. About 30 s.
#
#   run.sh [out folder]     default host/build/music-test
#   SAN="-fsanitize=thread" M= run.sh ...   the same with a checker, in 64 bits
set -u
here="$(cd "$(dirname "$0")" && pwd)"; audio="$(cd "$here/.." && pwd)"; root="$(cd "$here/../../../../.." && pwd)"
out="${1:-$root/host/build/music-test}"
steam="${TA_DATA_DIR:-$HOME/.local/share/Steam/steamapps/common/Total Annihilation}"
mkdir -p "$out/a/MuSiC" "$out/b" || exit 1
# shellcheck disable=SC2086
gcc ${M--m32 -mstackrealign} ${SAN:-} -std=gnu11 -O2 -g -Wall -Wextra -Werror -D_GNU_SOURCE -o "$out/test_music" \
    "$here/test_music.c" "$audio/ta_music.c" "$audio/ta_mp3.c" "$audio/ta_mixer.c" -Wl,--wrap=read -lpthread -lm || exit 1

# make <file> <seconds> <rate> <channels> <options...>: a tone of 440 Hz with a level of 8000
make() {
    f="$1"; s="$2"; r="$3"; c="$4"; shift 4
    [ -s "$f" ] || ffmpeg -v error -y -f lavfi -i "aevalsrc=8000/32768*sin(2*PI*440*t):s=$r:d=$s" "$@" -ac "$c" -c:a libmp3lame "$f" || exit 1
}
m="$out/a/MuSiC"
make "$m/2.mp3" 30 44100 2 -b:a 320k
make "$m/3.MP3" 4 48000 2 -b:a 192k
make "$m/4.mp3" 4 22050 1 -b:a 64k
make "$m/5.Mp3" 4 32000 1 -b:a 96k
make "$out/6.mp3" 4 44100 2 -q:a 2
make "$m/7.mp3" 4 8000 1 -b:a 32k
make "$m/16.mp3" 4 44100 2 -b:a 128k
make "$m/17.mp3" 5 44100 2 -b:a 128k
python3 - "$m" "$out/6.mp3" <<'PY' || exit 1
import random, sys
m = sys.argv[1]
random.seed(1)
noise = lambda n: bytes(random.randrange(256) for _ in range(n))
size = 40000
tag = b"ID3\3\0\0" + bytes([0, size >> 14 & 127, size >> 7 & 127, size & 127])
open(m + "/6.mp3", "wb").write(tag + noise(size) + open(sys.argv[2], "rb").read())
two = open(m + "/2.mp3", "rb").read()
open(m + "/9.mp3", "wb")
open(m + "/10.mp3", "wb").write(noise(300000))
open(m + "/11.mp3", "wb").write(two[:124000 + 333])
open(m + "/12.mp3", "wb").write(two[:120000] + noise(20000) + two[140000:240000])
open(m + "/99.mp3", "wb"); open(m + "/x.mp3", "wb"); open(m + "/3.mp3.txt", "wb")
PY

python3 - "$m" >"$out/a/levels.txt" <<'PY' || exit 1
import array, glob, math, subprocess, sys
for n in range(2, 8):
    f = [p for p in glob.glob(sys.argv[1] + "/*") if p.lower().endswith(f"/{n}.mp3")][0]
    a = array.array("h", subprocess.run(["ffmpeg", "-v", "error", "-i", f, "-f", "s16le", "-ar", "44100", "-ac", "1", "-"],
                                        check=True, capture_output=True).stdout)[44100:132300]
    print(n, math.sqrt(2 * sum(x * x for x in a) / len(a)))
PY

failed=0
report() { cat "$out/$1.out"; [ "$2" -eq 0 ] || { echo "$1: FAILED"; failed=1; }; }
tests="none:$out/b case:$out/a rates:$out/a broken:$out/a orders:$out/a storm:$out/a slow:$out/a"
declare -A pid
for t in $tests; do
    timeout 100 "$out/test_music" "${t%%:*}" "${t#*:}" >"$out/${t%%:*}.out" 2>"$out/${t%%:*}.log" & pid[${t%%:*}]=$!
done
for t in $tests; do wait "${pid[${t%%:*}]}"; report "${t%%:*}" $?; done
TA_MUSIC=0 "$out/test_music" none "$out/a" >"$out/off.out" 2>"$out/off.log"; report off $?

if [ -d "$steam/music" ] && [ -z "${SAN:-}" ]; then
    whole() {
        timeout 200 "$out/test_music" "whole$1" "$steam" "$out/whole$1.raw" >"$out/whole$1.out" 2>"$out/whole$1.log" \
            && python3 -I "$here/compare.py" "$out/whole$1.raw" "$steam/music/$1.mp3" >>"$out/whole$1.out" 2>&1
        s=$?; rm -f "$out/whole$1.raw"; return $s
    }
    for n in ${TRACKS:-3 9 17}; do whole "$n" & pid[$n]=$!; done
    for n in ${TRACKS:-3 9 17}; do wait "${pid[$n]}"; report "whole$n" $?; done
else
    echo "the game's own tracks: not tested"
fi
[ $failed -eq 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $failed
