# SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
"""Make the original drawing routines callable from the test.

Input: the fork's blit.cpp and its clang object. The object has one symbol for
each naked function; the other entry points are private labels. This finds them
(each starts with push ebp / mov ebp, esp), names them in the order
of the "// ENTRY:" comments, and writes two renamed copies of the object: asm_*
(the reference) and mut_* (changed at run time by the mutation check). It also
writes mutants.h, the list of single-instruction changes.
"""
import re
import struct
import subprocess
import sys

WANTED = """BlitCompressed BlitCompressedBlended BlitCompressedLit
BlitCompressedShadow BlitLine BlitLineRemapped BlitRect BlitRectBlended
BlitRectKeyed BlitRectRemapDest BlitRectShadow BlitSpan128 BlitSpan16
BlitSpan32 BlitSpan64 BlitSurface BlitSurfaceKeyed BlitText BlitTile32x32
FillSolidRect RemapRect XorRect IsLineVisible""".split()


def entries(source):
    """Return {naked function: [entry names]} in file order."""
    out, current = {}, None
    for line in open(source, encoding="latin-1"):
        m = re.search(r"__declspec\(naked\).*?__cdecl (\w+)\(", line)
        if m:
            current = m.group(1)
            out[current] = [current]
        m = re.search(r"// ENTRY: 0x([0-9a-f]+)(?: _(\w+))?", line)
        if m:
            out[current].append(m.group(2) or "dead_" + m.group(1))
    return out


def sections(path):
    data = open(path, "rb").read()
    shoff, = struct.unpack_from("<I", data, 0x20)
    size, count, strndx = struct.unpack_from("<HHH", data, 0x2e)
    heads = [struct.unpack_from("<10I", data, shoff + i * size) for i in range(count)]
    names = heads[strndx][4]
    out = {}
    for h in heads:
        end = data.index(b"\0", names + h[0])
        out[data[names + h[0]:end].decode()] = data[h[4]:h[4] + h[5]]
    return out


def find_starts(code):
    """Offsets of the frame set-ups. main() checks their number, and the order
    of the entry comments names them."""
    return [m.start() for m in re.finditer(rb"\x55(?:\x89\xe5|\x8b\xec)", code)]


JCC = {0xC: 0xE, 0xE: 0xC, 0xD: 0xF, 0xF: 0xD, 4: 5, 5: 4, 2: 6, 3: 7, 8: 9, 9: 8}
CC = "o no b ae e ne be a s ns p np l ge le g".split()


def mutants(obj, where):
    """Yield (routine, offset, new byte, text) for jumps, inc and dec."""
    text = subprocess.run(["llvm-objdump", "-d", "--x86-asm-syntax=intel", obj],
                          check=True, capture_output=True, text=True).stdout
    section, base = None, {}
    for line in text.splitlines():
        m = re.match(r"Disassembly of section \.text\.(\w+):", line)
        if m:
            section = m.group(1)
            base = sorted((o, n) for n, (s, o) in where.items() if s == section)
            continue
        m = re.match(r"\s*([0-9a-f]+): ((?:[0-9a-f]{2} )+)\s*(\S+)\s*(.*)", line)
        if not m or not section:
            continue
        at, raw = int(m.group(1), 16), bytes.fromhex(m.group(2))
        owner, start = "", 0
        for o, n in base:
            if o <= at:
                owner, start = n, o
        if owner not in WANTED:
            continue
        says = f"{m.group(3)} {m.group(4)}".split("<")[0].strip()
        off = at - start
        if raw[0] & 0xF0 == 0x70 and raw[0] & 15 in JCC:
            new = JCC[raw[0] & 15]
            yield owner, off, 0x70 | new, f"{says} -> j{CC[new]}"
        elif raw[0] == 0x0F and raw[1] & 0xF0 == 0x80 and raw[1] & 15 in JCC:
            new = JCC[raw[1] & 15]
            yield owner, off + 1, 0x80 | new, f"{says} -> j{CC[new]}"
        elif len(raw) == 1 and 0x40 <= raw[0] <= 0x4F:
            yield owner, off, 0x90, f"{says} -> nop"


def main():
    source, obj, out = sys.argv[1:4]
    code, where = sections(obj), {}
    for naked, names in entries(source).items():
        starts = find_starts(code[".text." + naked])
        if len(starts) != len(names):
            sys.exit(f"{naked}: {len(names)} entry comments, {len(starts)} starts")
        for name, off in zip(names, starts):
            where[name] = (naked, off)
    missing = [n for n in WANTED if n not in where]
    if missing:
        sys.exit(f"no entry for {missing}")
    for prefix in "asm", "mut":
        args = ["llvm-objcopy"]
        for name, (naked, off) in where.items():
            if name == naked:
                args.append(f"--redefine-sym={name}={prefix}_{name}")
            else:
                args.append(f"--add-symbol={prefix}_{name}=.text.{naked}:{off:#x},function,global")
        subprocess.run(args + [obj, f"{out}/{prefix}.o"], check=True)
    with open(f"{out}/mutants.h", "w") as f:
        for owner, off, new, says in mutants(obj, where):
            f.write(f'MUTANT({owner}, {off:#x}, {new:#x}, "{says}")\n')
    with open(f"{out}/entries.txt", "w") as f:
        for name, (naked, off) in sorted(where.items()):
            f.write(f"{name} {naked} {off:#x}\n")


main()
