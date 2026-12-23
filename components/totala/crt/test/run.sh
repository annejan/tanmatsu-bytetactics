#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Builds the native C runtime and runs its tests on the PC.
#   1. the native sources, with the port's flags, warnings as errors
#   2. test_vectors: the fork's runtime vectors (28 entries)
#   3. test_native: heap, files, folder search, formats, exit handlers
#   4. test_mixed: a game-side C++ object (clang, Microsoft ABI) linked
#      with the native runtime
#   5. symbols.txt: every name the game's headers link to, checked
#      against the native objects
# Usage: components/totala/crt/test/run.sh
# Output: host/build/crt-scratch/ (objects, binaries, test files).
set -eu
root="$(cd "$(dirname "$0")/../../../.." && pwd)"
crt="$root/components/totala/crt"
out="$root/host/build/crt-scratch"
vectors="$root/components/totala/btm/tests/runtime/vectors"
CC="${CC:-gcc}"
CFLAGS=(-m32 -std=gnu11 -O2 -mstackrealign -Wall -Wextra)
GAME=(clang++ --target=i686-pc-windows-msvc-elf -mno-sse -mrtd -std=gnu++14
      -fms-extensions -fms-compatibility -fms-compatibility-version=11.00
      -fsigned-char -fshort-wchar -fno-strict-aliasing -fwrapv
      -fno-delete-null-pointer-checks -fno-exceptions -fno-rtti
      -ffp-contract=off -nostdinc -nostdinc++ -Wno-unused-command-line-argument
      -isystem "$crt/include" -O2 -Wall)

mkdir -p "$out/obj"
objects=()
for src in "$crt"/src/*.c; do
    obj="$out/obj/$(basename "$src" .c).o"
    "$CC" "${CFLAGS[@]}" -Werror -c "$src" -o "$obj"
    objects+=("$obj")
done
echo "native sources: ${#objects[@]} built, no warnings"

status=0
"$CC" "${CFLAGS[@]}" "$crt/test/test_vectors.c" "$crt/test/stub_port.c" "${objects[@]}" -lm -o "$out/test_vectors"
"$out/test_vectors" "$vectors" || status=1

rm -rf "$out/files" "$out/mixed-files"
mkdir -p "$out/files" "$out/mixed-files"
"$CC" "${CFLAGS[@]}" "$crt/test/test_native.c" "$crt/test/stub_port.c" "${objects[@]}" -lm -o "$out/test_native"
"$out/test_native" "$out/files" || status=1

"${GAME[@]}" -c "$crt/test/mixed_game.cpp" -o "$out/mixed_game.o"
"$CC" "${CFLAGS[@]}" "$crt/test/mixed_main.c" "$crt/test/stub_port.c" "$out/mixed_game.o" "${objects[@]}" -lm -o "$out/test_mixed"
"$out/test_mixed" "$out/mixed-files" || status=1

"$crt/test/symbols.sh" || status=1
exit $status
