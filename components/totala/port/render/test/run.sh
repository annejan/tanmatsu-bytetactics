#!/bin/bash
# SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
# Differential test of the drawing routines: original assembly against C.
#   run.sh                 build, self-check, compare (twice: -O2, and with traps
#                          on undefined behaviour), speed
#   run.sh self            only the check of the test itself; needs no C files
#   run.sh mutants         change the assembly one instruction at a time and
#                          list the changes that the inputs do not notice
#   run.sh test [ROUTINE]  only the comparison
#   run.sh case ROUTINE N  one case in full (add UB=1 for the trap build)
#   run.sh demo [ROUTINE]  what the report of a difference looks like
#   run.sh speed           ns per call
#   run.sh clip            only the line clipping helper
# BLIT_SEED=N: other random inputs than the standard ones.
# Exit code 0: no difference for inputs the game can give.
set -u
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
src=$root/components/totala/btm/src/graphics/blit.cpp
out=$root/host/build/blit-test
mode=${1:-all}
mkdir -p "$out" && cd "$out" || exit 3
rm -f fail_*.txt

# ---- build ----
stale() { [ ! -e "$1" ] || [ -n "$(find "${@:2}" -newer "$1" -print -quit)" ]; }

if stale asm.o "$src" "$here/prep_asm.py"; then
    clang++ --target=i686-pc-linux-gnu -m32 -O2 -fomit-frame-pointer -fms-extensions \
        -ffunction-sections -c "$src" -o orig.o || exit 3
    python3 -I "$here/prep_asm.py" "$src" orig.o "$out" || exit 3
fi
cflags="-m32 -std=gnu11 -g -fno-pie -Wall -Wextra"
for f in harness cases speed; do
    if stale $f.o "$here/$f.c" "$here/harness.h" mutants.h; then
        gcc $cflags -O2 -D_GNU_SOURCE -I. -c "$here/$f.c" -o $f.o || exit 3
    fi
done
gcc -m32 -c "$here/tramp.S" -o tramp.o || exit 3

shopt -s nullglob
sources=("$here"/../ta_blit*.c)
[ "$mode" = self ] || [ "$mode" = mutants ] && sources=()
rm -f c_*.o ub_*.o
state=0
for s in "${sources[@]}"; do
    n=$(basename "$s" .c)
    # The same options as the PC build, plus one build that stops on undefined
    # behaviour. Pointer wrap is left out: the original adds unsigned offsets.
    gcc $cflags -O2 -mstackrealign -I"$here/.." -c "$s" -o "c_$n.o" || { echo "$n: does not compile"; state=1; }
    gcc $cflags -O1 -mstackrealign -I"$here/.." -fsanitize=undefined -fno-sanitize=pointer-overflow \
        -fsanitize-undefined-trap-on-error -c "$s" -o "ub_$n.o" 2>/dev/null
done
link() { gcc -m32 -no-pie -Wl,--gc-sections -o "$1" harness.o cases.o speed.o tramp.o asm.o mut.o "${@:2}"; }
link blit_test c_*.o || exit 3
link blit_test_ub ub_*.o || exit 3
[ -e blit_test ] || exit 3
[ "${UB:-}" ] && prog=./blit_test_ub || prog=./blit_test

# ---- run ----
names=$(./blit_test list)
# each MODE PROGRAM: every routine in its own process, 4 at a time.
each() {
    export mode_=$1 prog_=$2
    rm -f part_*.txt
    echo "$names" | xargs -P 4 -I{} bash -c \
        'timeout 50 "$prog_" "$mode_" {} > part_{}.txt 2>&1; s=$?; echo $s > part_{}.code
         [ $s -le 2 ] || echo "{}: the test program ended with code $s" >> part_{}.txt'
    local worst=0
    for n in $names; do
        cat "part_$n.txt"
        case $(cat "part_$n.code") in 0) ;; 2) [ $worst = 0 ] && worst=2 ;; *) worst=1 ;; esac
    done
    return $worst
}
judge() {
    case $1 in
    0) echo "result: no difference" ;;
    2) echo "result: differences only for inputs beyond the game" ;;
    *) echo "result: DIFFERENCES" ; state=1 ;;
    esac
}
clip() {
    gcc $cflags -O2 -c "$here/clip.c" -o clip.o && gcc -m32 -no-pie -Wl,--gc-sections -o clip clip.o asm.o &&
        timeout 50 ./clip || state=1
}
selfcheck() {
    echo "== self-check: assembly against assembly (must show no difference)"
    ./blit_test head
    each self ./blit_test; judge $?
    echo "== self-check: wrong stubs (seen/expected: draws nothing, wrong pixel, stray byte,"
    echo "   read after, read before, input written, ebx lost, no end)"
    if each wrong ./blit_test; then echo "result: every wrong stub was seen"
    else echo "result: THE TEST MISSES FAULTS"; state=1; fi
}
compare() {
    if [ ${#sources[@]} = 0 ]; then echo "no C files yet: nothing to compare"; state=1; return; fi
    if [ -e "$here/../ta_blit.h" ]; then
        gcc $cflags -I"$here/.." -fsyntax-only "$here/check_header.c" && echo "ta_blit.h: as agreed" || state=1
    fi
    local have
    have=$(nm --defined-only -g --format=just-symbols c_*.o | grep -v '^$\|:$' | sort -u)
    diff <(echo "$names" | sort -u) <(echo "$have") > names.diff ||
        { echo "global names of the C files (< missing, > extra):"; grep '^[<>]' names.diff; }
    echo "== assembly against C, -O2"
    ./blit_test head
    each test ./blit_test; judge $?
    echo "== assembly against C, build that traps on undefined behaviour (signal 4)"
    each test ./blit_test_ub; judge $?
    clip
}
case $mode in
all) selfcheck; compare; echo "== speed"; timeout 30 ./blit_test speed ;;
self) selfcheck ;;
mutants) each mutants ./blit_test ;;
test) if [ $# -gt 1 ]; then ./blit_test head; timeout 50 $prog test "${@:2}"; state=$?; else compare; fi ;;
case) timeout 50 $prog case "$2" "$3"; state=$? ;;
demo) timeout 50 ./blit_test demo "${2:-BlitCompressed}" 200 ;;
clip) clip ;;
speed) timeout 50 ./blit_test speed ;;
*) sed -n "3,16p" "$here/run.sh"; exit 3 ;;
esac
exit $state
