#!/bin/sh
# SPDX-License-Identifier: MIT
# Compares ta_path.c with and without its lists of names: test_names.c.
#   test/names.sh [rounds] [calls in a round] [first seed]
# TA_PATH_C: another source in place of ta_path.c (to see the test fail).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
rounds=${1:-250}; calls=${2:-200}; seed=${3:-1}
mkdir -p "$root/host/build/sys-scratch"
tmp=$(mktemp -d "$root/host/build/sys-scratch/names.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
CC=${CC:-gcc}
CFLAGS="-m32 -std=gnu11 -O2 -g -mstackrealign -Wall -Wextra -Werror"
INC="-iquote $root/components/totala/btm/interfaces -iquote $root/components/totala/port -iquote $here/.."

# one <idx|pln> <lists 0|1> <fold scan 0|1>: the path layer and its callers, every name with a prefix
one() {
    d="$tmp/$1$3"; mkdir -p "$d"
    $CC $CFLAGS $INC -DTA_PATH_ROOT_NAMES=$2 -DTA_PATH_FOLD_SCAN=$3 -c "${TA_PATH_C:-$here/../ta_path.c}" -o "$d/a.o"
    $CC $CFLAGS $INC -c "$here/../host_file.c" -o "$d/b.o"
    $CC $CFLAGS -D_GNU_SOURCE -c "$root/components/totala/crt/src/tacrt_io.c" -o "$d/c.o"
    nm "$d/a.o" "$d/b.o" "$d/c.o" | awk -v p="$1_" '
        $NF ~ /^(ta|tacrt|host)_/ && $(NF-1) ~ /^[TU]$/ ||
        $NF ~ /^(stat|stat64|opendir|readdir|open|open64|fopen|mkdir|rmdir|unlink|rename|realloc)$/ { print $NF, p $NF }' |
        sort -u >"$d/names.txt"
    for o in a b c; do objcopy --redefine-syms="$d/names.txt" "$d/$o.o" "$d/$o.p.o"; done
}
for scan in 0 1; do one idx 1 $scan; one pln 0 $scan; done
$CC $CFLAGS $INC -c "$here/test_names.c" -o "$tmp/test_names.o"
$CC -m32 -o "$tmp/fat" "$tmp/test_names.o" "$tmp"/idx0/*.p.o "$tmp"/pln0/*.p.o -lpthread
$CC -m32 -o "$tmp/fold" "$tmp/test_names.o" "$tmp"/idx1/*.p.o "$tmp"/pln1/*.p.o -lpthread

pids=""
for kind in fat fold; do
    for part in 0 1; do
        mkdir "$tmp/w$kind$part"
        "$tmp/$kind" $kind "$tmp/w$kind$part" $((seed + part * rounds)) "$rounds" "$calls" >"$tmp/$kind$part.txt" 2>&1 &
        pids="$pids $!"
    done
done
fail=0
for p in $pids; do wait "$p" || fail=1; done
cat "$tmp"/*[01].txt
exit $fail
