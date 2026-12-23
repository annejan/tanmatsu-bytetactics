#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Syntax-check every Byte Tactics source file with the host compiler and the
# port's shim headers. The number of files that pass is the progress of
# stage A before anything links.
#
# Usage: tools/host/syntax_probe.sh [-j N] [file.cpp ...]
#   CXX=clang++ tools/host/syntax_probe.sh     # another compiler
# Output: host/build/probe/{pass.txt,fail.txt,err/<file>.txt} and a summary.

set -u
root="$(cd "$(dirname "$0")/../.." && pwd)"
bt="$root/components/totala/byte-tactics"
shim="$root/components/totala/shim"
out="$root/host/build/probe"
jobs=8
if [ "${1:-}" = "-j" ]; then jobs="$2"; shift 2; fi

CXX="${CXX:-g++}"
FLAGS=(-m32 -std=gnu++98 -fsyntax-only -fpermissive -fms-extensions
       -fsigned-char -fno-strict-aliasing -w -fmax-errors=30
       -D__stdcall= -D__cdecl= -D__fastcall= "-D__int64=long long"
       "-D__declspec(x)=" -D__forceinline=inline
       -I"$shim" -I"$bt/include" -I"$bt/link" -I"$bt/src")
[ -f "$shim/ta_prefix.h" ] && FLAGS+=(-include "$shim/ta_prefix.h")

rm -rf "$out"; mkdir -p "$out/err"
cd "$bt" || exit 1
if [ $# -gt 0 ]; then printf '%s\n' "$@" > "$out/files.txt"
else find src -name '*.cpp' | sort > "$out/files.txt"; fi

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
echo "pass $(wc -l < "$out/pass.txt") of $total ($CXX)"
echo "top errors:"
cat "$out"/err/*.txt 2>/dev/null | grep -E 'error:' |
    sed -E 's/^[^:]+:[0-9]+:[0-9]+: //; s/‘[^’]*’/‘X’/g' |
    sort | uniq -c | sort -rn | head -"${TOP:-15}"
