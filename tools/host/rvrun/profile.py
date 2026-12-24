#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Instructions and waits by function: profile.py <image.elf> <profile> [lines] [per]

Sorted by instructions plus the cycles waited for memory (TA_RV_CACHE=1, 0
without it). per: a part of a function's name; all numbers are then for one
call of it, such as DrawBattleFrame (a picture) or SchedProjectilesPhase (a
tick of the game). Two runs never play the same number of ticks.
"""
import bisect
import collections
import subprocess
import sys

symbols = []
for line in subprocess.check_output(["llvm-nm", "-n", "--defined-only", sys.argv[1]], text=True).splitlines():
    address, kind, name = line.split(None, 2)
    if kind in "tTwW" and not name.startswith((".L", "$")):
        symbols.append((int(address, 16), name))
starts = [a for a, _ in symbols]
work, wait, calls, code = (collections.Counter() for _ in range(4))
for line in open(sys.argv[2]):
    address, *numbers = line.split()
    count, stall, entered, fetch = (int(n) for n in (numbers + ["0", "0", "0"])[:4])
    name = symbols[bisect.bisect_right(starts, int(address, 16)) - 1][1]
    work[name] += count * 1024
    wait[name] += stall
    calls[name] += entered
    code[name] += fetch
lines = int(sys.argv[3]) if len(sys.argv) > 3 else 30
per = 1e6
if len(sys.argv) > 4:
    per = 1e3 * sum(n for name, n in calls.items() if sys.argv[4] in name)
both = work + wait
everything = sum(both.values())
unit = "thousands for a call of " + sys.argv[4] if len(sys.argv) > 4 else "millions"
print(f"all: {sum(work.values()) / per:.1f} instructions, {sum(wait.values()) / per:.1f} cycles waited, {sum(code.values()) / per:.1f} of them for code ({unit})")
print("  share       work       wait   for code     calls  function")
for name, count in both.most_common(lines):
    print(f"{100 * count / everything:6.1f}% {work[name] / per:10.1f} {wait[name] / per:10.1f} {code[name] / per:10.1f} {calls[name] / per * 1e3 if len(sys.argv) > 4 else calls[name]:9.1f}  {name}")
