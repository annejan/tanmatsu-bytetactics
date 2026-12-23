#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build and run the library test on the PC: the test files compiled as the
# game is, linked with a small native main. Also compiles them for the
# badge's CPU (objects only; they cannot run here).
# Output: host/build/cxx-scratch/. Exit status 0 when every check passed.
# OPT=-O0 components/totala/libcxx5/test/run.sh   # another optimisation level
#
# An ELF linker reads the '@' of a Microsoft C++ name as the start of a
# symbol version: lld and mold then take two overloads for one function, and
# GNU ld reports names defined twice. So each '@' in a symbol name becomes
# '.' before the link. A Microsoft C++ name has no '.' of its own.

set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../../../.." && pwd)"
out="$root/host/build/cxx-scratch"
inc="$here/../include"
crt="$root/components/totala/crt/include"
mkdir -p "$out"

common=(-std=gnu++14 -fms-extensions -fms-compatibility
        -fms-compatibility-version=11.00 -fsigned-char -fshort-wchar
        -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks
        -fno-exceptions -fno-rtti -ffp-contract=off -nostdinc -nostdinc++
        -isystem "$inc" -isystem "$crt" -w "${OPT:--O2}")
x86=(--target=i686-pc-windows-msvc-elf -mno-sse -mrtd)
rv=(--target=riscv32-unknown-windows-msvc-elf -march=rv32imafc -mabi=ilp32f
    -D_MSC_VER=1100)

objs=()
for t in test test_rename test_xutil; do
    clang++ "${x86[@]}" "${common[@]}" -c "$here/$t.cpp" -o "$out/$t.o"
    clang++ "${rv[@]}" "${common[@]}" -c "$here/$t.cpp" -o "$out/$t.rv32.o"
    llvm-nm --no-sort --format=just-symbols "$out/$t.o" | grep '@' | sort -u |
        awk '{ new = $0; gsub("@", ".", new); print $0, new }' > "$out/$t.names"
    llvm-objcopy --redefine-syms="$out/$t.names" "$out/$t.o" "$out/$t.link.o"
    objs+=("$out/$t.link.o")
done
gcc -m32 -O2 -mstackrealign -c "$here/main.c" -o "$out/main.o"
gcc -m32 "$out/main.o" "${objs[@]}" -o "$out/test"
"$out/test"
