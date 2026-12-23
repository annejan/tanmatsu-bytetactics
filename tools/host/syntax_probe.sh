#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Syntax-check every Byte Tactics source file with a host compiler and the
# port's shim headers. The number of files that pass is the progress of
# stage A before anything links.
#
# Usage: tools/host/syntax_probe.sh [-j N] [file.cpp ...]
#   With no file: the port's source list (tools/host/sources.sh).
#   CXX=g++ tools/host/syntax_probe.sh         # GCC in place of clang
#   TARGET=riscv32 tools/host/syntax_probe.sh  # clang for the badge's CPU
#   BT_DIR=<checkout> STD=gnu++20 TOP=30 EXTRA="-DX=1" ...
# Output: host/build/probe/{pass.txt,fail.txt,err/<file>.txt} and a summary.

set -u
root="$(cd "$(dirname "$0")/../.." && pwd)"
bt="${BT_DIR:-$root/components/totala/btm}"
prefix="$root/components/totala/port/rt/ta_prefix.h"
out="${PROBE_OUT:-$root/host/build/probe}"
jobs=8
if [ "${1:-}" = "-j" ]; then jobs="$2"; shift 2; fi

CXX="${CXX:-clang++}"
FLAGS=("-std=${STD:-gnu++14}" -fsyntax-only -fms-extensions -fsigned-char
       -fno-strict-aliasing -fwrapv -fshort-wchar -w
       -I"$bt/include" -I"$bt/link" -I"$bt/src" -I"$bt/lib/bitexact" -I"$bt")
case "$("$CXX" --version | head -1)" in
*clang*)
    # The fork's own build uses clang in Microsoft mode (CMakeLists.txt,
    # GAME_COMPILE_OPTIONS). Here: the Microsoft C++ ABI (layouts, virtual
    # tables, bit-fields, mangled names) in ELF objects, with no system
    # headers but the port's own (SYSINC, a colon-separated list).
    FLAGS+=(-fms-compatibility -fms-compatibility-version=11.00
            -fno-delete-null-pointer-checks -fno-rtti -fno-exceptions
            -ffp-contract=off -ferror-limit=30 -nostdinc -nostdinc++)
    sysinc="${SYSINC:-$root/components/totala/libcxx5/include:$root/components/totala/crt/include}"
    IFS=: read -ra dirs <<< "$sysinc"
    for d in "${dirs[@]}"; do FLAGS+=(-isystem "$d"); done
    # Two game files include the module loader's header, which includes
    # wasmtime's C API headers. Only their types are used.
    FLAGS+=(-isystem "$bt/lib/wasmloader" -isystem "$bt/third_party/wasmtime/include")
    if [ "${TARGET:-i386}" = riscv32 ]; then
        FLAGS+=(--target=riscv32-unknown-windows-msvc-elf -march=rv32imafc
                -mabi=ilp32f -D_MSC_VER=1100)
    else
        # -mrtd: __stdcall is the default convention, as with the fork's /Gz.
        FLAGS+=(--target=i686-pc-windows-msvc-elf -mno-sse -mrtd)
    fi ;;
*)
    FLAGS+=(-m32 -fpermissive -fmax-errors=30 -D__stdcall= -D__cdecl=
            -D__fastcall= "-D__int64=long long" "-D__declspec(x)="
            -D__forceinline=inline) ;;
esac
[ -f "$prefix" ] && FLAGS+=(-include "$prefix")
# shellcheck disable=SC2206
[ -n "${EXTRA:-}" ] && FLAGS+=(${EXTRA})

rm -rf "$out"; mkdir -p "$out/err"
cd "$bt" || exit 1
if [ $# -gt 0 ]; then printf '%s\n' "$@" > "$out/files.txt"
else "$root/tools/host/sources.sh" > "$out/files.txt"; fi

export out CXX
# Pass the flag array through the environment, one flag per line.
FLAGS_NL="$(printf '%s\n' "${FLAGS[@]}")"; export FLAGS_NL
xargs -a "$out/files.txt" -P "$jobs" -I{} bash -c '
    mapfile -t FLAGS <<< "$FLAGS_NL"; f="{}"
    e="$out/err/$(echo "$f" | tr "/" "_").txt"
    if "$CXX" "${FLAGS[@]}" "$f" > "$e" 2>&1; then
        echo "$f" >> "$out/pass.txt"; rm -f "$e"
    else echo "$f" >> "$out/fail.txt"; fi'

touch "$out/pass.txt" "$out/fail.txt"
total=$(wc -l < "$out/files.txt")
echo "pass $(wc -l < "$out/pass.txt") of $total ($CXX ${TARGET:-i386})"
echo "top errors:"
cat "$out"/err/*.txt 2>/dev/null | grep -E 'error:' |
    sed -E "s/^[^:]+:[0-9]+:[0-9]+: //; s/‘[^’]*’/‘X’/g; s/'[^']*'/'X'/g" |
    sort | uniq -c | sort -rn | head -"${TOP:-15}"
