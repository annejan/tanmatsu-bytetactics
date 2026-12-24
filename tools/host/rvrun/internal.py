#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Choose the game code for internal RAM: internal.py <image.elf> <library.a> <bytes> <profile>...

The profiles come from rvrun with TA_RV_CACHE=1. Functions of the library are
taken by the cycles waited for their code per byte, until the size is used up.
Writes the list for tools/host/internal_code.txt on the standard output.
"""
import bisect
import collections
import subprocess
import sys

image, library, room, profiles = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4:]


def names(path):
    for line in subprocess.check_output(["llvm-nm", "-S", "-n", "--defined-only", path], text=True).splitlines():
        part = line.split(None, 3)
        if len(part) == 4 and part[2] in "tTwW":
            yield int(part[0], 16), int(part[1], 16), part[3]


symbols = list(names(image))
starts = [s[0] for s in symbols]
sections = {line.split()[1] for line in
            subprocess.check_output(["llvm-objdump", "-h", library], text=True).splitlines() if len(line.split()) > 2}
size = {}
gain = collections.Counter()
for path in profiles:
    waited = collections.Counter()
    for line in open(path):
        value = line.split()
        waited[symbols[bisect.bisect_right(starts, int(value[0], 16)) - 1]] += int(value[4])
    everything = sum(waited.values())
    for symbol, cycles in waited.items():
        if ".text." + symbol[2] in sections or ".iram1." + symbol[2] in sections:
            size[symbol[2]] = symbol[1]
            gain[symbol[2]] += cycles / everything / len(profiles)
used, won, chosen = 0, 0.0, []
for name, share in sorted(gain.items(), key=lambda x: (-x[1] / max(size[x[0]], 32), x[0])):
    if share > 0.0008 and used + size[name] <= room:
        used += size[name]
        won += share
        chosen.append(name)
print("# Functions of the game that the badge keeps in internal RAM, best first.")
print(f"# Made by tools/host/rvrun/internal.py: {len(chosen)} functions, {used} bytes, {100 * won:.0f}% of the")
print("# cycles that the cache model waits for code. The names are sections of the library.")
print("\n".join(chosen))
