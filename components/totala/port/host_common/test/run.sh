#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds port/host_common and its test with the port's native flags and runs
# the test against temporary folders in host/build/sys-scratch/.
#   test/run.sh          the tests
#   test/run.sh list     the archives of the real data root (reads only)
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
out="$root/host/build/sys-scratch"
CC=${CC:-gcc}
CFLAGS="-m32 -std=gnu11 -O2 -mstackrealign -Wall -Wextra -Werror"
INC="-iquote $root/components/totala/btm/interfaces -iquote $root/components/totala/port -iquote $here/.."

"$here/../build.sh"
objs=""
for f in "$here"/../*.c; do
    objs="$objs $out/$(basename "${f%.c}").o"
done
$CC $CFLAGS $INC -c "$here/stubs.c" -o "$out/test_stubs.o"
$CC $CFLAGS $INC -c "$here/test_sys.c" -o "$out/test_sys.o"
$CC -m32 -o "$out/test_sys" "$out/test_sys.o" "$out/test_stubs.o" $objs -lpthread -lm
t="$out/test_sys"

tmp=$(mktemp -d "$out/run.XXXXXX")
trap 'chmod -R u+w "$tmp" 2>/dev/null; rm -rf "$tmp"' EXIT

if [ "$1" = "list" ]; then
    # The real data root, or TA_DATA_DIR. The home root is a scratch folder.
    TA_HOME="$tmp/home" "$t" list 2>/dev/null
    exit 0
fi

snapshot() {
    (cd "$1" && find . -printf '%P %s %T@\n' | sort)
}

fail=0
run() {
    echo "== $*"
    "$@" 2>>"$tmp/stderr.txt" || fail=1
}

export TA_DATA_DIR="$tmp/data" TA_HOME="$tmp/home"
unset TA_MOVIES TA_MEM_MB TA_USER
"$t" setup
snapshot "$tmp/data" >"$tmp/before.txt"

run "$t" main
cp "$tmp/home/ta.log" "$out/last-main-ta.log"
run "$t" settings2
TA_MOVIES=1 run "$t" movies
chmod -R a-w "$tmp/data"
run "$t" readonly
chmod -R u+w "$tmp/data"

# The roots when the environment does not name them.
mkdir -p "$tmp/rel/data dir"
(cd "$tmp/rel" && unset TA_HOME && TA_DATA_DIR="data dir//" XDG_DATA_HOME="$tmp/xdg" \
    run "$t" roots "$tmp/rel/data dir" "$tmp/xdg/tanmatsu-ta")
[ -d "$tmp/xdg/tanmatsu-ta" ] || fail=1
(unset TA_HOME TA_DATA_DIR XDG_DATA_HOME && HOME="$tmp/fakehome" \
    run "$t" roots "$tmp/fakehome/.local/share/Steam/steamapps/common/Total Annihilation" \
    "$tmp/fakehome/.local/share/tanmatsu-ta") || fail=1

# The data root is never written.
snapshot "$tmp/data" >"$tmp/after.txt"
if cmp -s "$tmp/before.txt" "$tmp/after.txt"; then
    echo "data root: unchanged by the tests"
else
    echo "FAIL: the tests changed the data root"
    diff "$tmp/before.txt" "$tmp/after.txt" || true
    fail=1
fi
# The lists of names in ta_path.c, which only the badge uses.
echo "== names.sh"
"$here/names.sh" || fail=1
cp "$tmp/stderr.txt" "$out/last-stderr.txt"
[ $fail = 0 ] && echo "ALL TESTS PASSED" || echo "SOME TESTS FAILED"
exit $fail
