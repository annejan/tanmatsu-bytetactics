#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Instructions by function: profile.py <image.elf> <profile> [lines]"""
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
total = collections.Counter()
for line in open(sys.argv[2]):
    address, count = line.split()
    total[symbols[bisect.bisect_right(starts, int(address, 16)) - 1][1]] += int(count)
everything = sum(total.values())
for name, count in total.most_common(int(sys.argv[3]) if len(sys.argv) > 3 else 30):
    print(f"{100 * count / everything:5.1f}%  {count * 1024 / 1e6:8.1f} M  {name}")
