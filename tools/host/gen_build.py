#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write the build.ninja of the PC build, or of the game library for the badge.

  tools/host/gen_build.py && ninja -C host/build/pc
  TA_TARGET=badge tools/host/gen_build.py && ninja -C build/ta_game

The build has two sides (components/totala/port/ta_port.h). The game side
(the fork's sources, its bit-exact maths library, the port's game-side
start-up files) is compiled by clang for a Microsoft C++ ABI target into ELF
objects. The native side (C runtime, host layer, start-up) is compiled by
gcc. Between compiling and linking, tools/host/elf_link.py repairs the game
objects' names as the fork's own link does.

Targets: totala (default, the program), game (all game objects only). On the
badge: libta_game.a (default), one relocatable object with the whole game
side. Its only entry points are ta_game_entry and ta_game_init_table; what
neither of them reaches is left out. It needs the native side (host_*,
tacrt_*, ta_*), the C library and libgcc: needs.txt lists the names.
Environment: TA_TARGET, "pc" (default) or "badge".
TA_BADGE, "1" gives the PC build the badge's memory sizes too (overlay.py), and
the two sizes of the picture that the badge offers.
TA_HARNESS, "0" builds without the fork's test harness (src/harness), "1"
with it. Default: 1 on the PC, 0 on the badge, where it does not fit.
TA_NO_IRAM=1 leaves the functions of internal_code.txt in flash.
TA_OPT, the badge's optimisation outside the folders in HOT (default -O2).
TA_EXE, the original TotalA.exe 3.1c (default: the Steam install). Optional:
with it the link step checks the fork's list of static initialisers against
the original's. Nothing of it goes into the program.
RISCV_GCC, the badge's C compiler (default: the newest under
~/.espressif/tools/riscv32-esp-elf). It links the object; clang compiles it.
TA_CHECK_WALK, "1": a walk over the units that leaves one out ends the program
(port/rt/ta_walk.h), and so does a square of a pass map that differs from the
original's (port/rt/game/ta_pass_cells.cpp).
TA_CHECK_POSE, "1": the same for where a weapon aims (ta_sweet_spot.cpp).
TA_SSE, "1": a PC build that counts with floats of 32 bits as the badge does.
The normal one uses the x87 as the original does, which keeps more bits in the
middle of a sum. tools/host/badge_sim_test.sh compares the badge with it.
TA_OUT, another build folder (then: ninja -C that folder).

Run the generator again when a source file is added or removed, or when an
edit in tools/host/overlay.py changes.
"""

from __future__ import annotations

import csv
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TA = ROOT / "components/totala"
FORK = TA / "btm"
BADGE = os.environ.get("TA_TARGET", "pc") == "badge"
HARNESS = os.environ.get("TA_HARNESS", "0" if BADGE else "1") != "0"
OUT = Path(os.environ.get("TA_OUT", ROOT / ("build/ta_game" if BADGE else "host/build/pc"))).resolve()
# The sources that are compiled: the fork's with the port's edits (overlay.py).
SRC = OUT / "fork"
PYTHON = ROOT / "host/build/venv/bin/python"
EXE = os.environ.get("TA_EXE", str(Path.home() / ".local/share/Steam/steamapps/common/Total Annihilation/TotalA.exe"))

TARGET = "--target=i686-pc-windows-msvc-elf"
GAME_COMMON = (
    "-O2 -fomit-frame-pointer -fms-extensions -fms-compatibility -fms-compatibility-version=11.00 "
    "-fsigned-char -fshort-wchar -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks "
    "-ffp-contract=off -fno-stack-protector -ffunction-sections -fdata-sections -nostdinc -nostdinc++ "
    f"-isystem {TA}/libcxx5/include -isystem {TA}/crt/include "
    f"-isystem {SRC}/lib/wasmloader -isystem {SRC}/third_party/wasmtime/include "
    f"-I{TA}/port/rt -I{SRC}/include -I{SRC}/link -I{SRC}/src -I{SRC}/lib/bitexact -I{SRC} -w")
# -mrtd: __stdcall is the default calling convention, as with the fork's /Gz.
GAME_CC = ("-msse2 -mfpmath=sse" if os.environ.get("TA_SSE") == "1" else "-mno-sse") + " -mrtd"
# The fork compiles its bit-exact library for SSE2 and with the C convention.
BITEXACT_CC = "-msse2 -mfpmath=sse"
# -fcheck-new: the game's pools answer 0 from operator new when they are full
# (1,000 effects), and its code tests for that. Without the flag clang drops the
# test and builds the object at address 0. A big battle fills the pool.
# TA_NO_HARNESS: overlay.py leaves out the calls that record and replay a match.
DEFINES = ("" if HARNESS else "-DTA_NO_HARNESS ") + ("-DTA_CHECK_WALK " if os.environ.get("TA_CHECK_WALK") == "1" else "")
CXX = f"{DEFINES}-std=gnu++14 -fno-rtti -fno-exceptions -fno-sized-deallocation -fcheck-new -Xclang -fno-assume-sane-operator-new -include {TA}/port/rt/ta_prefix.h"
NATIVE = (
    "-m32 -std=gnu11 -O2 -g -fno-pie -mstackrealign -Wall -Wextra -D_GNU_SOURCE -D_REENTRANT "
    f"-I{TA}/port -I{TA}/port/host_common -I{TA}/port/host_audio -I{TA}/port/host_sdl -I{TA}/crt/src "
    f"-iquote {SRC}/interfaces -iquote {SRC} -I/usr/include/SDL2")
if os.environ.get("TA_BADGE") == "1":
    NATIVE += " -DTA_PANEL_SIZES"
LIBS = "-l:libSDL2-2.0.so.0 -lz -lm -lpthread -ldl"

# The badge. The CPU loads and stores misaligned words and floats in hardware:
# ESP-IDF compiles its own C code for the ESP32-P4 that way (-mtune=esp-base,
# components/soc/project_include.cmake), and tanmatsu-dosbox measured it. The
# game's packed structures need it. Small data goes to the ordinary sections:
# ESP-IDF puts the small ones in internal memory.
RV_TARGET = "--target=riscv32-unknown-windows-msvc-elf"
RV_CC = ("-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-strict-align -msmall-data-limit=0 -D_MSC_VER=1100 "
         "-fno-pic -fno-addrsig -mllvm -enable-global-merge=false")
OPT = os.environ.get("TA_OPT", "-O2")
INTERNAL = ROOT / "tools/host/internal_code.txt"
HOT = ("src/graphics/", "src/movement/", "src/ai/", "src/map/", "src/weapons/", "src/units/", "src/scripts/",
       "src/orders/", "src/state/")

BITEXACT = ["sqrt", "ftol", "ext", "dd", "rand", "hypot", "acos", "strtof", "qsort", "shuffle", "fixed_trig",
            "explosions"]
ROUTED = re.compile(r"^0x[0-9a-f]+,[^,]+,(fsqrt|rand|srand|_hypot|_CIacos|sscanf|atof),[a-z]+,([^,]+),game,")


def esc(path) -> str:
    return str(path).replace("$", "$$").replace(":", "$:").replace(" ", "$ ")


def riscv_gcc() -> str:
    given = os.environ.get("RISCV_GCC")
    if given:
        return given
    found = sorted(Path.home().glob(".espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc"))
    if not found:
        raise SystemExit("gen_build: no riscv32-esp-elf-gcc under ~/.espressif/tools; set RISCV_GCC")
    return str(found[-1])


def routed_sources() -> set[str]:
    """The sources whose C runtime calls the fork routes to its bit-exact
    library (CMakeLists.txt, ROUTED_SOURCES)."""
    out = set()
    for line in (FORK / "data/crt_calls.csv").read_text().splitlines():
        m = ROUTED.match(line)
        if m:
            out.add(m.group(2))
    return out


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    # The badge always gets the sizes for its memory (LOW_MEMORY_EDITS). With the
    # harness it plays the matches of sim_test.sh, which need the full sizes.
    subprocess.check_call([sys.executable, "-I", str(ROOT / "tools/host/overlay.py"), str(SRC)],
                          env=dict(os.environ, TA_BADGE="1") if BADGE and not HARNESS else None)
    sources = subprocess.check_output([str(ROOT / "tools/host/sources.sh")], text=True,
                                      env=dict(os.environ, TA_HARNESS="1" if HARNESS else "0")).split()
    routed = routed_sources()
    missing = routed - set(sources)
    if missing:
        raise SystemExit(f"gen_build: routed sources not in the build: {sorted(missing)}")

    names_files = f"{ROOT}/tools/host/libc_names.txt" + (f" {ROOT}/tools/host/riscv_names.txt" if BADGE else "")
    n = ["# Generated by tools/host/gen_build.py. Do not edit.", "ninja_required_version = 1.10", "",
         f"target = {RV_TARGET if BADGE else TARGET}", f"game = {GAME_COMMON}",
         f"gamecc = {RV_CC if BADGE else GAME_CC}", f"bxcc = {RV_CC if BADGE else BITEXACT_CC}",
         f"cxx = {CXX}", f"native = {NATIVE}", f"libs = {LIBS}", f"python = {PYTHON}",
         f"fork = {FORK}", "exe = " + (f'--exe "{EXE}"' if Path(EXE).is_file() else ""), "",
         "rule gamecxx",
         "  command = clang++ $target $gamecc $game $cxx $extra -MD -MF $out.d -c $in -o $out",
         "  depfile = $out.d", "  deps = gcc", "  description = game $in", "",
         "rule gamec",
         "  command = clang $target $bxcc $game -MD -MF $out.d -c $in -o $out",
         "  depfile = $out.d", "  deps = gcc", "  description = bitexact $in", "",
         "rule gameas",
         f"  command = clang $target {RV_CC if BADGE else ''} -c $in -o $out", "  description = as $in", "",
         "rule natcc",
         "  command = gcc $native -MD -MF $out.d -c $in -o $out",
         "  depfile = $out.d", "  deps = gcc", "  description = native $in", "",
         "rule tables",
         "  command = python3 -I $fork/tools/bitexact_tables.py $out.full && "
         f"python3 -I {ROOT}/tools/host/halve_sincos.py $out.full $out", "  description = bitexact tables", "",
         "rule extra",
         f"  command = $python {ROOT}/tools/host/elf_link.py extra-data --fork $fork --objects $list "
         "$exe --out $out",
         "  description = globals that no source defines", "",
         "rule names",
         f"  command = llvm-nm --defined-only --extern-only --format=just-symbols $in | grep -v ':$$' | "
         f"sort -u > $out && cat {names_files} >> $out",
         "  description = native names", "",
         "rule prep",
         f"  command = $python {ROOT}/tools/host/elf_link.py prep --fork $fork --objects $list "
         "--natives $natives $exe --out $dir",
         "  description = repair names for the link", "",
         "rule link",
         "  command = gcc -m32 -no-pie -o $out $in @$rsp -Wl,--gc-sections -Wl,-Map=$out.map $libs",
         "  description = link $out", "",
         "rule badgelib",
         f"  command = $python {ROOT}/tools/host/elf_link.py library --objects $rsp --natives $natives --gcc $gcc "
         f"--out $out $in && llvm-objcopy @{OUT}/internal.objcopy $out",
         "  description = library $out", ""]

    game_objs = []
    for src in sources:
        obj = f"obj/{src}.o"
        game_objs.append((obj, src))
        n.append(f"build {esc(obj)}: gamecxx {esc(SRC / src)}")
        extra = [f"-include {SRC}/cmake/bitexact/route.h"] if src in routed else []
        if BADGE and not src.startswith(HOT):
            extra.append(OPT)
        if extra:
            n.append(f"  extra = {' '.join(extra)}")
    n.append("")

    bx_objs = []
    for name in BITEXACT:
        bx_objs.append(f"bx/{name}.o")
        n.append(f"build bx/{name}.o: gamec {esc(SRC / 'lib/bitexact' / (name + '.c'))}")
    for name in ("trig", "sscanf"):
        bx_objs.append(f"bx/shim_{name}.o")
        n.append(f"build bx/shim_{name}.o: gamec {esc(SRC / 'cmake/bitexact' / (name + '.c'))}")
    n.append(f"build gen/bx_tables.c: tables | {ROOT}/tools/host/halve_sincos.py")
    n.append("build bx/tables.o: gamec gen/bx_tables.c")
    bx_objs.append("bx/tables.o")
    n.append("")

    rt_game = []
    own = sorted((TA / "port/rt/game").glob("*.cpp"))
    if not HARNESS:
        own += sorted((TA / "port/rt/game_badge").glob("*.cpp"))
    elif BADGE:     # for tools/host/rvrun, which then plays the matches of sim_test.sh; not for a badge
        own.append(TA / "port/rt/game_badge/ta_novtable.cpp")
    for src in own:
        rt_game.append(f"rt/{src.stem}.o")
        n.append(f"build rt/{src.stem}.o: gamecxx {esc(src)}")
    n.append("")

    native_objs = []
    for folder in ("crt/src", "port/host_common", "port/host_audio", "port/host_sdl", "port/render", "port/rt"):
        for src in sorted(list((TA / folder).glob("*.c")) + list((TA / folder).glob("*_i386.S"))):
            obj = f"native/{folder.replace('/', '_')}_{src.stem}.o"
            native_objs.append(obj)
            n.append(f"build {obj}: natcc {esc(src)}")
    n.append("")

    (OUT / "objs.list").write_text("".join(f"{OUT / o}\t{s}\n" for o, s in game_objs))
    (OUT / "alias.list").write_text("".join(f"{OUT / o}\t{s}\n" for o, s in game_objs) + f"{OUT}/obj/extra_data.o\t\n"
                                   + "".join(f"{OUT / o}\t\n" for o in rt_game))
    all_game = " ".join(esc(o) for o, _ in game_objs)
    libs_side = " ".join(native_objs + bx_objs)
    n += [f"build gen/extra_data.cpp: extra {all_game} | {ROOT}/tools/host/elf_link.py {ROOT}/tools/host/elfobj.py",
          f"  list = {OUT}/objs.list",
          "build obj/extra_data.o: gamecxx gen/extra_data.cpp",
          f"build natives.txt: names {libs_side} | {names_files}",
          f"build link/objects.rsp link/ta_link_gen.S: prep {all_game} obj/extra_data.o {' '.join(rt_game)} | natives.txt "
          f"{ROOT}/tools/host/elf_link.py {ROOT}/tools/host/elfobj.py",
          f"  list = {OUT}/alias.list", "  natives = natives.txt", "  dir = link",
          "build link/ta_link_gen.o: gameas link/ta_link_gen.S",
          f"build game: phony {all_game}"]
    if BADGE:
        # ESP-IDF puts sections named .iram1.* in internal RAM.
        names = [] if os.environ.get("TA_NO_IRAM") else INTERNAL.read_text().splitlines()
        text = "".join(f"--rename-section=.text.{x}=.iram1.{x}\n" for x in names if x and x[0] != "#")
        if not (OUT / "internal.objcopy").exists() or (OUT / "internal.objcopy").read_text() != text:
            (OUT / "internal.objcopy").write_text(text)
        # The native objects are the PC's: they only say which names the
        # native side defines, and the interface is the same on both.
        n += [f"build libta_game.a: badgelib link/ta_link_gen.o {' '.join(bx_objs)} | link/objects.rsp natives.txt "
              f"{ROOT}/tools/host/elf_link.py {ROOT}/tools/host/elfobj.py {OUT}/internal.objcopy",
              "  rsp = link/objects.rsp", "  natives = natives.txt", f"  gcc = {riscv_gcc()}",
              "default libta_game.a", ""]
    else:
        n += [f"build totala: link {libs_side} link/ta_link_gen.o | link/objects.rsp",
              "  rsp = link/objects.rsp", "default totala", ""]
    (OUT / "build.ninja").write_text("\n".join(n))
    print(f"gen_build: {OUT}/build.ninja: {len(game_objs)} game sources ({len(routed)} routed), "
          f"{len(bx_objs)} bitexact, {len(rt_game)} game-side start-up, {len(native_objs)} native")


if __name__ == "__main__":
    main()
