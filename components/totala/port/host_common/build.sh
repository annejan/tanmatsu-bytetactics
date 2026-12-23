#!/bin/sh
# SPDX-License-Identifier: MIT
# Compiles each file of port/host_common with the port's native flags into
# host/build/sys-scratch/. Any warning is an error here.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out="$root/host/build/sys-scratch"
CC=${CC:-gcc}
CFLAGS="-m32 -std=gnu11 -O2 -mstackrealign -Wall -Wextra -Werror"
# -iquote: the fork has a features.h that must not hide the C library's.
INC="-iquote $root/components/totala/btm/interfaces -iquote $root/components/totala/port"
mkdir -p "$out"
for f in "$here"/*.c; do
    o="$out/$(basename "${f%.c}").o"
    $CC $CFLAGS $INC -c "$f" -o "$o"
done
echo "compiled: $(ls "$here"/*.c | wc -l) files, no warnings"
