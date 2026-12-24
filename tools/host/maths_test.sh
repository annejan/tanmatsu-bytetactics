#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Compare the integer versions of the bit-exact maths (port/rt/ta_fast.h) with
# the fork's own code, on made-up numbers. MATHS_ROUNDS: how many (20 million,
# about half a minute on five processes).
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"; bx="$root/components/totala/btm/lib/bitexact"
out="$root/host/build/${MATHS_OUT:-maths}"; mkdir -p "$out"
python3 -I "$root/components/totala/btm/tools/bitexact_tables.py" "$out/tables.c"
gcc -O2 -msse2 -mfpmath=sse -ffp-contract=off -fwrapv -fno-strict-aliasing -I"$bx" -I"$root/components/totala/port/rt" \
    "$root/tools/host/maths_test.c" "$bx"/{acos,ext,dd,fixed_trig,hypot,sqrt}.c "$out/tables.c" -o "$out/maths_test"
"$out/maths_test" "${MATHS_ROUNDS:-20000000}"
