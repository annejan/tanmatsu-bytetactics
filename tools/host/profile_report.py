#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Shows where the game's thread spent its time, from /sd/totala/profile.bin.

    tools/host/profile_report.py profile.bin build/tanmatsu/application.elf
    tools/host/profile_report.py profile.bin application.elf --from 120 --to 200

The seconds are those of the log. The names come from the ELF file's symbol
table: the game's functions, compiled by clang, have no other names there.
components/totala/port/host_tanmatsu/tan_profile.c writes the file.
"""
import argparse
import bisect
import collections
import glob
import hashlib
import os
import shutil
import struct
import subprocess
import sys

HEAD = struct.Struct("<8sIII20s")
SAMPLE = struct.Struct("<8I")
BLOCKED = (2, 3)  # eBlocked, eSuspended


def tool(name):
    found = sorted(glob.glob(os.path.expanduser(
        "~/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-" + name)))
    if found:
        return found[-1]
    return shutil.which("llvm-" + name) or sys.exit("no riscv32-esp-elf-%s and no llvm-%s" % (name, name))


class Symbols:
    """Address to function, by the symbol table."""

    def __init__(self, elf):
        rows = []
        out = subprocess.run([tool("nm"), "--defined-only", "-S", elf], capture_output=True, text=True, check=True)
        for line in out.stdout.splitlines():
            part = line.split(None, 3)
            size = 0
            if len(part) == 4 and len(part[2]) == 1:
                size = int(part[1], 16)
                kind, name = part[2], part[3]
            else:
                part = line.split(None, 2)
                kind, name = part[1], part[2]
            if kind in "tTwW" and not name.startswith((".L", "$")):
                rows.append((int(part[0], 16), size, name))
        # Of several names at one address, the last one counts: the one with a size.
        rows.sort()
        self.rows = rows
        self.starts = [r[0] for r in rows]
        self.nice = {}

    def name(self, address):
        i = bisect.bisect_right(self.starts, address) - 1
        if i < 0:
            return "?"
        start, size, name = self.rows[i]
        if size and address >= start + size or address - start > 0x20000:
            return "? near " + name
        return name

    def inside(self, address):
        """Whether the address lies in a function. A caller that does not is a pointer to data."""
        i = bisect.bisect_right(self.starts, address) - 1
        return i >= 0 and address < self.rows[i][0] + self.rows[i][1]

    def demangle(self, names):
        """elf_link.py writes Microsoft's names with a dot for each @."""
        ours = sorted(n for n in names if n.startswith("?") and not n.startswith("? near"))
        undname = shutil.which("llvm-undname")
        if ours and undname:
            text = "".join(n.replace(".", "@") + "\n" for n in ours)
            out = subprocess.run([undname, "--no-access-specifier", "--no-calling-convention", "--no-return-type"],
                                 input=text, capture_output=True, text=True).stdout
            groups = [g.splitlines() for g in out.split("\n\n") if g.strip()]
            if len(groups) == len(ours):
                self.nice.update((n, g[-1].strip()) for n, g in zip(ours, groups) if len(g) == 2)

    def show(self, name):
        return self.nice.get(name, name)


def short(name):
    return name if len(name) <= 60 else name[:57] + "..."


def read(path):
    data = open(path, "rb").read()
    if len(data) < HEAD.size:
        sys.exit("%s: too short" % path)
    magic, count, size, period, elf = HEAD.unpack_from(data)
    if magic.rstrip(b"\0") != b"TAPROF1" or size != SAMPLE.size:
        sys.exit("%s: not a profile of this version" % path)
    have = (len(data) - HEAD.size) // SAMPLE.size
    if have < count:
        print("The file is cut off: %d of %d samples." % (have, count))
        count = have
    samples = [SAMPLE.unpack_from(data, HEAD.size + i * SAMPLE.size) for i in range(count)]
    return samples, period, elf.split(b"\0")[0].decode("ascii", "replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("profile")
    parser.add_argument("elf")
    parser.add_argument("--from", dest="start", type=float, default=0, help="seconds since the start of the badge")
    parser.add_argument("--to", dest="end", type=float, default=1e9)
    parser.add_argument("--lines", type=int, default=40)
    args = parser.parse_args()

    samples, period, elf = read(args.profile)
    have = hashlib.sha256(open(args.elf, "rb").read()).hexdigest()
    if not elf or not have.startswith(elf):
        print("WARNING: the profile is of ELF %s, this file is %s: the names are wrong.\n" % (elf, have[:len(elf) or 9]))
    samples = [s for s in samples if args.start * 1000 <= s[0] < args.end * 1000]
    if not samples:
        sys.exit("no samples in that time")
    symbols = Symbols(args.elf)
    total = len(samples)
    busy = [s for s in samples if s[3] not in BLOCKED]
    waits = [s for s in samples if s[3] in BLOCKED]
    print("%d samples from %.1f to %.1f s, one in about %d ms" % (total, samples[0][0] / 1e3, samples[-1][0] / 1e3, period))
    print("working %.1f%%, waiting %.1f%%" % (100.0 * len(busy) / total, 100.0 * len(waits) / total))

    def table(title, rows, key):
        counts = collections.Counter(key(s) for s in rows)
        counts.pop(None, None)
        symbols.demangle(n for k in counts for n in (k if isinstance(k, tuple) else (k,)))
        print("\n%s (%% of all samples)" % title)
        for k, n in counts.most_common(args.lines):
            text = " < ".join(short(symbols.show(x)) for x in k) if isinstance(k, tuple) else symbols.show(k)
            print("%6d %5.1f%%  %s" % (n, 100.0 * n / total, text))

    def chain(s):
        """The function and those that called it: a rough backtrace, old addresses on the stack are in it too."""
        names = []
        for address in (s[1], s[2]) + tuple(a for a in s[4:] if symbols.inside(a)):
            if address:
                name = symbols.name(address)
                if name not in names:
                    names.append(name)
        return tuple(names[:4])

    table("Working, by function", busy, lambda s: symbols.name(s[1]))
    table("Working, by function and likely callers", busy, chain)
    table("Waiting, by likely callers", waits, chain)


if __name__ == "__main__":
    main()
