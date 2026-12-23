#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep the angles 0 to 32768 of bx_sincos_table: halve_sincos.py <in.c> <out.c>

The table has the sine and cosine of all 65536 angles as 80-bit numbers, 20
bytes each. sin(-a) = -sin(a) and cos(-a) = cos(a) hold bit for bit in it;
this script checks that for every angle before it drops the second half. The
reader's side of this is an edit of fixed_trig.c in tools/host/overlay.py.
"""
import re
import sys

START = "const bx_u32 bx_sincos_table[65536 * 5] = {\n"
text = open(sys.argv[1]).read()
at = text.index(START)
words = [int(x, 16) for x in re.findall(r"0x([0-9a-f]+)u", text[at:])]
assert len(words) == 65536 * 5
rows = [words[i:i + 5] for i in range(0, len(words), 5)]
for i in range(32769, 65536):
    a, b = rows[i], rows[65536 - i]
    assert a[:4] == b[:4] and a[4] == b[4] ^ 0x80000000, i
with open(sys.argv[2], "w") as out:
    out.write(text[:at] + "const bx_u32 bx_sincos_table[32769 * 5] = {\n")
    for row in rows[:32769]:
        out.write(", ".join(f"0x{w:08x}u" for w in row) + ",\n")
    out.write("};\n")
