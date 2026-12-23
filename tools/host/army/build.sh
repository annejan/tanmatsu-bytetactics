#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Builds badgeheap.so (see badgeheap.c) in host/build/army-tools, with the
# allocator of the ESP-IDF tree that builds the app.
set -eu
root="$(cd "$(dirname "$0")/../../.." && pwd)"
idf="${IDF_PATH:-$(cat "$root/.IDF_PATH")}"
tlsf="$idf/components/heap/tlsf"
out="$root/host/build/army-tools"
mkdir -p "$out"
gcc -m32 -O2 -g -shared -fPIC -Wall -I"$tlsf" -I"$tlsf/include" -o "$out/badgeheap.so" \
    "$root/tools/host/army/badgeheap.c" "$tlsf/tlsf.c" -lpthread
echo "$out/badgeheap.so"
