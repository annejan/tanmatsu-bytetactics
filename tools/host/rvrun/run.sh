#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build the program that runs the badge's game library on the PC (rvrun.c).
#
#   TA_TARGET=badge tools/host/gen_build.py && ninja -C build/ta_game
#   tools/host/gen_build.py && ninja -C host/build/pc
#   tools/host/rvrun/run.sh <out folder>
#   TA_RV_IMAGE=<out>/image.elf TA_BIN=<out>/rvrun tools/host/run_headless.sh ...
#
# LIB: another library folder. PC: another PC build, for its native objects.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"; root="$(cd "$here/../../.." && pwd)"
lib="${LIB:-$root/build/ta_game}"; pc="${PC:-$root/host/build/pc}"; out="$1"
gcc="${RISCV_GCC:-$(ls -d ~/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc | tail -1)}"
mkdir -p "$out"
python3 - "$lib/needs.txt" "$root/tools/host/riscv_names.txt" "$out" <<'PY'
import sys
helpers = set(open(sys.argv[2]).read().split())
names = [n for n in open(sys.argv[1]).read().split() if n not in helpers]
KIND = {"tacrt_floor": "d", "tacrt_pow": "d", "tacrt_fabs": "d", "host_sound_buffer_place": "p",
        "host_thread_start": "t", "tacrt_qsort": "q", "tacrt_atexit": "x", "host_crash_set_cleanup": "0",
        "host_net_get_games": "0", "tacrt_vsnprintf": "l"}
FIXED = {"tacrt_fprintf": 2, "tacrt_printf": 1, "tacrt_sprintf": 2, "tacrt_snprintf": 3, "wsprintfA": 2}
with open(sys.argv[3] + "/stubs.S", "w") as s, open(sys.argv[3] + "/natives.c", "w") as c:
    c.write('#include "rvrun.h"\n')
    for i, n in enumerate(names):
        s.write(f".section .text.{n},\"ax\"\n.globl {n}\n{n}:\n    li t0, {i}\n    ecall\n    ret\n")
        c.write(f"extern char ta_n{i}[] __asm__(\"{n}\");\n")
    c.write("const struct native natives[] = {\n")
    for i, n in enumerate(names):
        c.write(f'    {{ "{n}", ta_n{i}, \'{"v" if n in FIXED else KIND.get(n, "i")}\', {FIXED.get(n, 0)} }},\n')
    c.write("};\n")
PY
march="-march=rv32imafc_zicsr_zifencei -mabi=ilp32f"
"$gcc" $march -nostdlib -static -Wl,-Ttext-segment=0x60000000 -Wl,-z,separate-code -Wl,-e,ta_game_entry -Wl,-u,ta_game_init_table \
    -Wl,--gc-sections -Wl,-Map="$out/image.map" "$out/stubs.S" "$lib/libta_game.a" -lgcc -o "$out/image.elf"
natives=("$pc"/native/*.o)
gcc -m32 -O2 -g -no-pie -msse2 -mfpmath=sse -fno-strict-aliasing -fwrapv -Wall -Wno-builtin-declaration-mismatch -Wno-int-to-pointer-cast \
    -mstackrealign -I"$here" "$here/rvrun.c" "$out/natives.c" "${natives[@]}" -Wl,--wrap=_exit \
    -l:libSDL2-2.0.so.0 -lz -lm -lpthread -ldl -o "$out/rvrun"
echo "$out/rvrun, $out/image.elf"
