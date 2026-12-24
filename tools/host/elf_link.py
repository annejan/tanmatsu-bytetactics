#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare the game's ELF objects for the link.

The fork's source does not link by name alone: a function or global is often
declared under another spelling or type than its definition has, some globals
are named inside other globals, and only some C++ static initialisers may
run. The fork's own build repairs this after compilation with
tools/aliases.py, which works on COFF objects and knows each name's address in
the original program. This tool does the same for the port's ELF objects. It
loads the fork's tool as a module, gives it ELF objects through an adapter
(elfobj.py), takes its decisions, and writes them with llvm-objcopy:

  statics      file statics that other files reach are made global
  entries      inner entry points of the assembly file get symbols
  pieces       of several globals at one address one is kept
  duplicates   of several strong definitions of one name the first is kept
  aliases      each undefined spelling is renamed to the definition it means
  interior     a name inside another global becomes a symbol in that global
  adapters     RISC-V only: where a caller's declaration passes or takes a
               value in another way than the definition, a few instructions
               between them (abi.txt); what they cannot do ends the link
  initialisers only the original's static initialisers stay, in a table that
               the port's start-up code runs

Usage:
  elf_link.py extra-data --fork DIR --objects LIST --out FILE.cpp
  elf_link.py prep --fork DIR --objects LIST --natives FILE --out DIR [--exe TotalA.exe]
  elf_link.py library --objects RSP --natives FILE --gcc GCC --out FILE.a OBJECT...

library is for the badge: it joins the objects that prep listed and the given
ones to one relocatable object without dead code, names its zeroed data
.ext_ram.bss* (ESP-IDF puts that in PSRAM), aligns its data to 4 bytes at
least and packs it as a static library.

LIST: one object per line in link order, "<object path><TAB><source path
relative to the fork, or empty for generated code>".
natives FILE: one name per line that the native side of the port defines.
Output of prep in DIR: the objects (objects.rsp lists them in order),
ta_link_gen.S (initialiser table, absolute names, adapters), aliases.txt,
unresolved.txt, convention.txt, abi.txt.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from elfobj import (EM_RISCV, SHF_MERGE, SHN_ABS, SHT_NOBITS, SHT_SYMTAB, STB_LOCAL, STB_WEAK, STT_FUNC, STT_NOTYPE, STT_OBJECT, STT_SECTION,  # noqa: E402
                    Adapter, ElfObject, coff_name, elf_name)

INIT_SECTIONS = (".init_array", ".ctors", ".CRT$XC")
DATA_SECTIONS = (".data", ".rodata", ".bss")


def load_fork(fork: Path):
    sys.path.insert(0, str(fork / "tools"))
    import aliases
    import objread
    import sources
    adapter = Adapter(objread)
    aliases.read_object = adapter.read_object
    aliases.parse = adapter.parse
    return aliases, sources, adapter


def read_list(path: Path) -> list[tuple[Path, str]]:
    out = []
    for line in path.read_text().splitlines():
        if line.strip():
            obj, _, src = line.partition("\t")
            out.append((Path(obj), src.strip()))
    return out


def plain(name: str) -> str:
    """The name as the linker sees it. ELF linkers read `@` in a symbol name
    as the start of a version, and then merge different overloads without a
    word. Microsoft names hold no `.`, so `@` becomes `.`."""
    return name.replace("@", ".")


def plain_strings(path: Path) -> None:
    """Apply plain() to every symbol of an object, in its string table."""
    elf = ElfObject.read(path)
    symtab = next(s for s in elf.sections if s.type == SHT_SYMTAB)
    strings = elf.sections[symtab.link]
    lo, hi = strings.offset, strings.offset + strings.size
    elf.data[lo:hi] = elf.data[lo:hi].replace(b"@", b".")
    path.write_bytes(elf.data)


def say(text: str) -> None:
    print(f"elf_link: {text}", file=sys.stderr)


def cmd_extra_data(args) -> None:
    fork, sources, _ = load_fork(args.fork)
    if args.exe:
        sources.Original.__init__.__defaults__ = (Path(args.exe),)
    objects = [p for p, _ in read_list(args.objects)]
    symbols, _, _ = fork.load_known()
    fork.alias_names(symbols)
    extra = fork.extra_globals(objects, symbols)
    fork.write_extra_data(extra, args.out)
    say(f"{len(extra)} globals defined in {args.out}")


def promote_statics(fork, sources, adapter, objects, symbols) -> int:
    statics = fork.static_names(symbols)
    for leaf, addr in statics.items():
        symbols.setdefault(leaf, addr)
    found = defaultdict(list)
    for path in objects:
        for sym in adapter.elf(path).symbols[1:]:
            if sym.bind != STB_LOCAL or not sym.defined or sym.shndx >= SHN_ABS:
                continue
            if sym.type not in (STT_OBJECT, STT_NOTYPE) or not sym.name or sym.name.startswith("."):
                continue
            leaf = sources.base_name(coff_name(sym.name))
            if leaf in statics:
                adapter.overlay(path).globalize.add(sym.name)
                found[leaf].append(path)
    for leaf, paths in found.items():
        if len(paths) > 1:
            say(f"static {leaf} is defined in {len(paths)} files")
    return len(found)


def add_entries(fork, adapter, objects, source, symbols, exe: Path | None) -> int:
    """Symbols for the `// ENTRY:` labels inside hand-written assembly: at the
    instruction that the original program has at that address."""
    added = 0
    pe = None
    for path in objects:
        src = source[path]
        if not src.startswith("src/"):
            continue
        entries = fork.entry_points(fork.ROOT / src)
        if not entries:
            continue
        if exe is None:
            raise SystemExit(f"elf_link: {src} has inner entry points; --exe is needed to place them")
        if pe is None:
            import pefile
            pe = pefile.PE(str(exe))
        base = pe.OPTIONAL_HEADER.ImageBase
        elf = adapter.elf(path)
        functions = []
        for sym in elf.symbols[1:]:
            if sym.is_global and sym.defined and sym.type == STT_FUNC:
                addr = fork.address_of(coff_name(sym.name), symbols)
                if addr is not None:
                    functions.append((addr, sym))
        for address, name in entries:
            holders = [f for f in functions if f[0] <= address]
            if not holders:
                say(f"entry {address:#x} of {src} has no function before it")
                continue
            start, sym = max(holders, key=lambda f: f[0])
            compiled = elf.body(elf.sections[sym.shndx])[sym.value:]
            theirs = pe.get_data(start - base, max(address - start, 1) + 4096)
            offset = fork.entry_offset(theirs[:address - start + 64], compiled, address - start)
            if offset is None:
                say(f"entry {address:#x} is not on an instruction both builds share in the function at {start:#x}")
                continue
            adapter.overlay(path).add.append((elf_name(name), sym.shndx, sym.value + offset, True))
            added += 1
    return added


def plan_initialisers(fork, adapter, objects, source):
    """Which static initialisers run, and in which order. Returns the table
    (symbol names in order), per-object renames of local initialiser
    functions, per-object sections to remove, and the files that lose theirs."""
    wanted = fork.wanted_initialisers()
    table = []          # (sort key, ELF symbol name)
    renames = defaultdict(dict)
    remove = defaultdict(set)
    dropped = []
    for n, path in enumerate(objects):
        src = source[path]
        elf = adapter.elf(path)
        keep_own = any(s.startswith("_$E") for s in wanted.get(src, ()))
        for i, symbol in enumerate(s for s in wanted.get(src, ()) if not s.startswith("_$E")):
            table.append(((1, n, 0, i), elf_name(symbol)))
        count = 0
        for sec in elf.sections:
            if not sec.name.startswith(INIT_SECTIONS) or not sec.size:
                continue
            remove[path].add(sec.name)
            # #pragma init_seg(lib): a numbered .init_array section in ELF.
            early = sec.name.startswith(".init_array.") or (
                sec.name.startswith(".CRT$XC") and sec.name != ".CRT$XCU")
            if not early and not keep_own:
                dropped.append((src, sec.name))
                continue
            for reloc in sorted(elf.relocs.get(sec.index, []), key=lambda r: r.offset):
                sym = elf.symbols[reloc.sym]
                if sym.type == STT_SECTION or sym.name.startswith(".L"):
                    inside = [s for s in elf.symbols[1:] if s.shndx == sym.shndx and s.value == reloc.addend + (0 if sym.type == STT_SECTION else sym.value)
                              and s.type in (STT_FUNC, STT_NOTYPE) and s.name and not s.name.startswith(".")]
                    funcs = [s for s in inside if s.type == STT_FUNC] or inside
                    if not funcs:
                        raise SystemExit(f"elf_link: {path}: no function at {sec.name} entry {reloc.offset:#x}")
                    sym = funcs[0]
                name = sym.name
                if sym.bind == STB_LOCAL:
                    name = f"ta_init_{n:04d}_{count}"
                    adapter.overlay(path).globalize.add(sym.name)
                    renames[path][sym.name] = name
                key = (0, sec.name, n, count) if early else (1, n, 1, count)
                table.append((key, name))
                count += 1
    table.sort(key=lambda t: t[0])
    return [name for _, name in table], renames, remove, dropped


def choose_pieces(fork, adapter, objects, source, symbols) -> int:
    """Where several objects define a global at one address, keep one: a
    compiler's virtual table, else the tree's source, else generated data;
    the earlier object on a tie. The others become undefined."""
    candidates = defaultdict(list)
    for n, path in enumerate(objects):
        elf = adapter.elf(path)
        owners = defaultdict(int)
        for sym in elf.symbols[1:]:
            if sym.defined and sym.shndx < SHN_ABS and sym.type != STT_SECTION and sym.name \
                    and not sym.name.startswith(".L"):
                owners[sym.shndx] += 1
        for sym in elf.symbols[1:]:
            if not (sym.is_global and sym.defined and sym.shndx < SHN_ABS) or sym.value or owners[sym.shndx] != 1:
                continue
            sec = elf.sections[sym.shndx]
            if sec.flags & 4 or not sec.name.startswith(DATA_SECTIONS):
                continue
            addr = fork.address_of(coff_name(sym.name), symbols)
            if addr is not None and fork.GLOBAL_LO <= addr < fork.GLOBAL_HI:
                if sym.name.startswith("??_7"):
                    priority = 3
                else:
                    priority = 2 if source[path].startswith("src/") else 1
                candidates[addr].append((priority, n, sym.name))
    dropped = 0
    for addr, options in candidates.items():
        chosen = max(options, key=lambda o: (o[0], -o[1]))
        for option in options:
            if option != chosen:
                adapter.overlay(objects[option[1]]).undefine.add(option[2])
                dropped += 1
    return dropped


def drop_duplicates(adapter, objects) -> int:
    """Of several strong definitions of one name keep the first, as the
    fork's link does. A weak or grouped copy yields to a strong one in the
    linker itself."""
    strong = defaultdict(list)
    for n, path in enumerate(objects):
        elf, over = adapter.elf(path), adapter.overlay(path)
        for sym in elf.symbols[1:]:
            if not (sym.is_global and sym.defined) or sym.name in over.undefine or sym.shndx >= SHN_ABS:
                continue
            if sym.bind == STB_WEAK or elf.sections[sym.shndx].in_group:
                continue
            strong[sym.name].append(n)
    dropped = 0
    for name, where in strong.items():
        for n in where[1:]:
            adapter.overlay(objects[n]).undefine.add(name)
            dropped += 1
    return dropped


def native_names(path: Path | None):
    """COFF spelling -> the name the native side really defines. A C runtime
    function tacrt_X also answers to the plain name X."""
    actual = {}
    if path is None:
        return actual
    names = [line.strip() for line in path.read_text().splitlines() if line.strip()]
    for name in names:
        actual[coff_name(name)] = name
    for name in names:
        if name.startswith("tacrt_"):
            actual.setdefault("_" + name[len("tacrt_"):], name)
    return actual


def stdcall_bytes(name: str) -> int | None:
    """Argument bytes that a caller of this name expects the callee to pop."""
    m = re.search(r"@(\d+)$", name)
    if m and not name.startswith("?"):
        return int(m.group(1))
    return None


# Names the game gives to members of the C++ library's tree class, which are
# one variable or function with it in the original. The fork's tables hold no
# address for the library's spelling, so they are matched here: the game's
# spelling, and what the library's mangled name starts with and contains.
LIBRARY_MEMBERS = (
    ("?g_unitSyncMapNil@@3PAUUnitSyncNode@@A", "?_Nil@?$_Tree@I", "UUnitSyncEntry@@"),
    ("?g_unitSyncMapNilRefs@@3HA", "?_Nilrefs@?$_Tree@I", "UUnitSyncEntry@@"),
    ("?DAT_00528a54@@3PAXA", "?_Nil@?$_Tree@I", "VFreeBlockPoolAllocator@@"),
    ("?insert@?$_Tree@IU?$pair@$$CBIUUnitSyncEntry@@@std@@UUnitSyncMapKeyFn@@", "?insert@?$_Tree@I",
     "U_Kfn@?$map@IUUnitSyncEntry@@"),
)


def bind_library_members(adapter, objects, aliases) -> int:
    names, refs = set(), set()
    for path in objects:
        info = adapter.read_object(str(path))
        names.update(info.defs)
        refs.update(info.refs)
    bound = 0
    for game, start, part in LIBRARY_MEMBERS:
        users = [n for n in refs if n.startswith(game)]
        found = sorted(n for n in names if n.startswith(start) and part in n)
        if game.startswith("?insert"):
            found = [n for n in found if "?AU?$pair@Viterator" in n]
        if users and len(found) != 1:
            say(f"library member {game}: {len(found)} candidates {found[:3]}")
            continue
        for user in users:
            aliases[user] = found[0]
            bound += 1
    return bound


CONVENTION = re.compile(r"\b__(?:cdecl|stdcall|thiscall|fastcall|vectorcall) ?")


def without_convention(names: list[str], undname: str = "llvm-undname") -> dict[str, str]:
    """Mangled C++ name -> its declaration without calling conventions."""
    names = sorted({n for n in names if n.startswith("?")})
    text = subprocess.run([undname], input="".join(f"{n}\n" for n in names), capture_output=True, text=True).stdout
    out = {}
    for block in text.split("\n\n"):
        lines = block.strip().split("\n")
        if len(lines) >= 2 and not lines[1].startswith("error"):
            out[lines[0]] = CONVENTION.sub("", lines[1])
    return out


# Two declarations of one function, on RISC-V.
#
# On x86 every argument is on the stack, so a declaration with another type of
# the same size works, and the callee reads as many bytes as it wants. On
# RISC-V (ilp32f) a float is in a register of its own, a structure of more than
# 8 bytes is passed by its address, and a char or short is trusted to be
# extended to 32 bits already. So the callers that see another type need help.

# How to make 32 bits of a type: shift left, then right.
NARROW = {"char": (24, "srai"), "signed char": (24, "srai"), "unsigned char": (24, "srli"), "bool": (24, "srli"),
          "short": (16, "srai"), "unsigned short": (16, "srli"), "wchar_t": (16, "srli")}
# Structures of one register, which the callers or definitions see as an int,
# and two names of one structure of 16 bytes.
ONE_WORD = {"class MissionType", "struct TileOutlineSize", "union Fixed", "class FreeBlockIter", "class FreeBlockEraseIter"}
SAME = {("struct V4i", "struct JoinGuidView")}


def signature(text: str):
    """(result, arguments, is a method) of a declaration by llvm-undname, or
    None. A structure that a method returns is an argument: its place."""
    text = re.sub(r"^(?:public|private|protected): ", "", text)
    end = text.rfind(")")
    if end < 0 or text[end + 1:].strip() not in ("", "const"):
        return None
    depth, start = 0, end
    while True:
        depth += {")": 1, "(": -1}.get(text[start], 0)
        if depth == 0:
            break
        start -= 1
    args, part, depth = [], "", 0
    for ch in text[start + 1:end] + ",":
        depth += {"(": 1, "<": 1, ")": -1, ">": -1}.get(ch, 0)
        if ch == "," and depth == 0:
            if part.strip() not in ("", "void"):
                args.append(part.strip())
            part = ""
        else:
            part += ch
    static = text.startswith("static ")
    head = re.sub(r"^(?:static|virtual) ", "", text[:start])
    depth, cut = 0, 0       # the last space outside <>: between the result and the name
    for i, ch in enumerate(head):
        depth += {"<": 1, ">": -1}.get(ch, 0)
        if ch == " " and depth == 0:
            cut = i
    result, name = head[:cut], head[cut:].strip()
    return result, args, "::" in name and not static


def passed_as(text: str) -> str:
    """A narrow type, float, double, __int64, a structure's name, or word."""
    text = re.sub(r"\bconst\b", "", text).strip()
    if text in NARROW or text in ("float", "double", "void"):
        return text
    if text in ("__int64", "unsigned __int64"):
        return "__int64"
    if text.endswith(("*", "&")) or "*)" in text or not text.startswith(("class ", "struct ", "union ")):
        return "word"
    return text


def adapt(caller: str, callee: str | None):
    """What must happen between a caller with one declaration and a function
    with the other: [(register number, narrow type)] for the arguments, and
    the narrow type of the result or None. Text: why it cannot be done.
    callee None: a C function. Its own header says int for what is narrow."""
    ours = signature(caller)
    if ours is None:
        return [], None
    result = passed_as(ours[0])
    if callee is None:
        return [], result if result in NARROW else None
    theirs = signature(callee)
    if theirs is None:
        return [], None
    if not ours[1] and theirs[1] and result == "void":
        return [], None     # only its address is used, in a virtual table or as a callback
    lists = []
    for kind, args, method in (ours, theirs):
        here = [passed_as(a) for a in args]
        if method:
            here = ["word"] * (1 + (passed_as(kind).startswith(("class ", "struct ", "union ")))) + here
        lists.append(here)
    mine, other = lists
    if len(mine) < len(other):
        return f"{len(other)} arguments, not {len(mine)}"
    register, work = 0, []
    for a, b in zip(mine, other):
        a, b = ("word" if t in ONE_WORD else t for t in (a, b))
        if b in NARROW and (a in NARROW or a == "word"):
            if a != b:
                work.append((register, b))
        elif a != b and not (b == "word" and a in NARROW) and (a, b) not in SAME:
            return f"{a} for {b}"
        register += {"float": 0, "double": 2, "__int64": 2}.get(b, 1)
    given = passed_as(theirs[0])
    if given in ("float", "double") or result in ("float", "double"):
        if given != result and result != "void":
            return f"a result of {given} for {result}"
    elif given.startswith(("class ", "struct ", "union ")) and result == "word":
        return f"a result of {given} for a pointer"
    return work, result if result in NARROW and given != result else None


def adapters(aliases, target_of):
    """alias -> the name of its adapter, their code, and lines for abi.txt."""
    text_of = without_convention(list(aliases) + [target_of(a) for a in aliases])
    chosen, code, lines, done, wrong = {}, [], [], {}, []
    for alias in sorted(aliases):
        target = target_of(alias)
        caller, callee = text_of.get(alias), text_of.get(target)
        if caller is None or target.startswith("?") and callee is None:
            continue
        plan = adapt(caller, callee)
        if isinstance(plan, str):
            wrong.append(f"{caller} is {callee}: {plan}")
            continue
        args, result = plan
        if not args and result is None:
            continue
        if result is not None and any(r >= 8 for r, _ in args):
            wrong.append(f"{caller} is {callee}: a narrow result and arguments on the stack")
            continue
        key = (target, tuple(args), result)
        if key not in done:
            leaf = re.match(r"\??\??(\w+)", target)
            name = f"ta_abi.{leaf.group(1) if leaf else 'x'}"
            while name in done.values():
                name += "_"
            done[key] = name
            code += [f".section \".text.{name}\",\"ax\"", f".globl \"{name}\"", ".balign 2",
                     f".type \"{name}\", @function", f"\"{name}\":"]
            # What `call` and `tail` become: two instructions of 4 bytes. They do not take a name in quotes.
            def jump(link):
                return [".option push", ".option norvc", f"    .reloc ., R_RISCV_CALL_PLT, \"{plain(target)}\"",
                        "    auipc t1, 0", f"    jalr {link}, 0(t1)", ".option pop"]
            for register, kind in args:
                shift, right = NARROW[kind]
                reg = f"a{register}" if register < 8 else "t0"
                if register >= 8:
                    code.append(f"    lw t0, {4 * (register - 8)}(sp)")
                code += [f"    slli {reg}, {reg}, {shift}", f"    {right} {reg}, {reg}, {shift}"]
                if register >= 8:
                    code.append(f"    sw t0, {4 * (register - 8)}(sp)")
            if result is None:
                code += jump("zero")
            else:
                shift, right = NARROW[result]
                code += ["    addi sp, sp, -16", "    sw ra, 12(sp)", *jump("ra"),
                         f"    slli a0, a0, {shift}", f"    {right} a0, a0, {shift}",
                         "    lw ra, 12(sp)", "    addi sp, sp, 16", "    ret"]
        chosen[alias] = done[key]
        lines.append(f"{done[key]}\t{caller}\t{callee or target}\t"
                     + ", ".join([f"argument {r}: {k}" for r, k in args] + ([f"result: {result}"] if result else [])))
    if wrong:
        raise SystemExit("elf_link: declarations that do not fit their definition on RISC-V; correct them in overlay.py:\n  "
                         + "\n  ".join(wrong))
    return chosen, code, lines


def one_convention(fork, adapter, objects, annotated):
    """RISC-V has one calling convention, so clang writes __cdecl (`A`) into
    every mangled name, where the fork's tables have x86's __stdcall (`G`)
    and __thiscall (`E`). Give the fork's tool those tables with the names
    that the objects have. Two names that differ in nothing else become one."""
    here = defaultdict(set)
    names = {name for path in objects for name in adapter.read_object(str(path)).defs}
    for name, text in without_convention(sorted(names)).items():
        here[text].add(name)
    wanted = fork.wanted_initialisers()
    tables = [n for _, n in annotated.values()] + [n for names in wanted.values() for n in names]
    text_of = without_convention(tables)

    def ours(name: str) -> str:
        found = here.get(text_of.get(name, ""), ())
        return next(iter(found)) if len(found) == 1 else name

    changed = {src: [ours(n) for n in names] for src, names in wanted.items()}
    fork.wanted_initialisers = lambda: changed
    # Overloads are told apart by the bytes the callee pops. A method's name
    # reads as __thiscall for that, a static one's as __stdcall.
    popped = fork.stub_cleanup_bytes

    def bytes_of(name: str):
        x86 = re.sub(r"@@([ABEFIJMNQRUV])([A-D])A", r"@@\1\2E", name, count=1)
        if x86 == name:
            x86 = re.sub(r"@@([CDKLST])A", r"@@\1G", name, count=1)
        return popped(x86)
    fork.stub_cleanup_bytes = bytes_of
    return {addr: (file, ours(name)) for addr, (file, name) in annotated.items()}


def cmd_library(args) -> None:
    objects = args.objects.read_text().split() + args.object
    out = args.out
    work = out.with_suffix(".o")
    joined = out.with_suffix(".joined.o")
    response = out.with_suffix(".rsp")
    response.write_text("\n".join(objects) + "\n")
    # GNU ld for the join: it resolves the COMDAT groups and drops what the
    # two entry points do not reach, and it is the linker ESP-IDF uses.
    subprocess.run([args.gcc, "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f", "-nostdlib", "-r",
                    "-Wl,--gc-sections", "-Wl,-u,ta_game_entry", "-Wl,-u,ta_game_init_table",
                    "-Wl,-e,ta_game_entry", "-Wl,--force-group-allocation", f"-Wl,-Map={out}.map",
                    f"@{response}", "-o", str(joined)], check=True)
    elf = ElfObject.read(joined)
    options = []
    for name in sorted({s.name for s in elf.sections if s.type == SHT_NOBITS and s.size}):
        if name.startswith((".bss", ".sbss")):
            options.append(f"--rename-section={name}=.ext_ram.bss{name[name.index('bss') + 3:]}")
        else:
            raise SystemExit(f"elf_link: zeroed section {name} has no place on the badge")
    options_file = out.with_suffix(".objcopy")
    options_file.write_text("\n".join(options + [str(joined), str(work)]) + "\n")
    subprocess.run([args.objcopy, f"@{options_file}"], check=True)
    joined.unlink()

    elf = ElfObject.read(work)
    # A packed structure has an alignment of 1. The original program had its
    # globals on addresses that are a multiple of 4; so has the badge.
    raised = [s for s in elf.sections
              if s.flags & 2 and not s.flags & (4 | SHF_MERGE) and s.size >= 4 and elf.align_at_least(s, 4)]
    work.write_bytes(elf.data)
    sizes = defaultdict(int)
    for sec in elf.sections:
        if not sec.flags & 2:
            continue
        kind = "code" if sec.flags & 4 else "constants" if not sec.flags & 1 else sec.name.split(".")[1]
        if kind == "ext_ram" and sec.type != SHT_NOBITS:
            raise SystemExit(f"elf_link: {sec.name} is no longer zeroed data")
        sizes[kind] += sec.size
    # A name that only dropped code asked for stays in the symbol table.
    used = {r.sym for sec in elf.sections if sec.flags & 2 for r in elf.relocs.get(sec.index, ())}
    needs = sorted({s.name for s in elf.symbols[1:] if not s.defined and s.name and s.index in used})
    have = set(args.natives.read_text().split())
    (out.parent / "needs.txt").write_text("".join(f"{n}\n" for n in needs))
    missing = [n for n in needs if n not in have]
    if missing:
        raise SystemExit("elf_link: names that neither the native side, the C library nor libgcc has: "
                         + " ".join(missing))
    out.unlink(missing_ok=True)
    subprocess.run(["llvm-ar", "rcs", str(out), str(work)], check=True)
    say(f"{out.name}: " + ", ".join(f"{kind} {size:,}" for kind, size in sorted(sizes.items()))
        + f" bytes; {len(raised)} data sections aligned to 4; needs {len(needs)} outside names (needs.txt)")


def cmd_prep(args) -> None:
    fork, sources, adapter = load_fork(args.fork)
    exe = Path(args.exe) if args.exe else None
    if exe is not None:
        fork.EXE = exe
        sources.Original.__init__.__defaults__ = (exe,)
    else:
        fork.have_original = lambda: False
    listing = read_list(args.objects)
    objects = [p for p, _ in listing]
    source = dict(listing)
    out = args.out
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    symbols, _, annotated = fork.load_known()
    fork.alias_names(symbols)
    if adapter.elf(objects[0]).machine == EM_RISCV:
        annotated = one_convention(fork, adapter, objects, annotated)

    statics = promote_statics(fork, sources, adapter, objects, symbols)
    extents = fork.data_extents(objects, symbols)
    interior = fork.interior_references(objects, symbols, extents)
    entries = add_entries(fork, adapter, objects, source, symbols, exe)
    table, init_renames, init_remove, init_dropped = plan_initialisers(fork, adapter, objects, source)
    pieces = choose_pieces(fork, adapter, objects, source, symbols)
    duplicates = drop_duplicates(adapter, objects)

    actual = native_names(args.natives)
    libs = {name: "native" for name in actual}
    data_addr = {a: n for a, _, n in fork.data_extents(objects, symbols)}
    data_addr.update({a: n for a, n in fork.vtable_addresses(symbols).items() if a not in data_addr})
    aliases, absolute = fork.resolve_aliases(
        objects, symbols, data_addr, libs, extra={}, winmain_addr=None, data_fallback=True,
        strip_underscore=True, thunks={}, placeholder_methods=True, annotated=annotated,
        overloads=fork.overloaded_names(symbols))

    bound = bind_library_members(adapter, objects, aliases)

    # A reference by a plain C name that the native side defines under another name.
    infos = {path: adapter.read_object(str(path)) for path in objects}
    defined_names = {name for info in infos.values() for name in info.defs}
    for info in infos.values():
        for name in info.refs:
            if name in actual and actual[name] != elf_name(name):
                aliases.setdefault(name, name)
            # The fork's test for data ("@@2", "@@3") also matches a repeated
            # argument type: it leaves out ?BlitRectBlended@@Y..Rect@@2HPAE@Z.
            m = re.match(r"\?(\w+)@@Y", name)
            if m and name not in defined_names and name not in aliases and "_" + m.group(1) in actual:
                aliases[name] = "_" + m.group(1)

    def target_of(name: str) -> str:
        seen = set()
        while name in aliases and aliases[name] != name and name not in seen:
            seen.add(name)
            name = aliases[name]
        return actual.get(name, elf_name(name))

    defined = {name for info in infos.values() for name in info.defs}

    # Interior names: a symbol inside the kept definition of the container.
    interior_done = 0
    interior_names = set()
    for name, (container, offset) in interior.items():
        holder = next((p for p in objects if container in infos[p].defs), None)
        if holder is None:
            say(f"interior {name}: container {container} is defined nowhere")
            continue
        sym = next(s for s in adapter.elf(holder).symbols[1:]
                   if coff_name(s.name) == container and s.defined
                   and (s.is_global or s.name in adapter.overlay(holder).globalize))
        adapter.overlay(holder).add.append((elf_name(name), sym.shndx, sym.value + offset, False))
        interior_names.add(name)
        interior_done += 1

    adapted, adapter_code, adapter_lines = {}, [], []
    if adapter.elf(objects[0]).machine == EM_RISCV:
        adapted, adapter_code, adapter_lines = adapters(aliases, target_of)

    convention = []
    unresolved = defaultdict(list)
    final = []
    for n, path in enumerate(objects):
        elf, over = adapter.elf(path), adapter.overlay(path)
        flat = re.sub(r"[^A-Za-z0-9_.]", "_", source[path] or path.name)
        target = out / f"{n:04d}_{flat}.o"
        for sym in elf.symbols[1:]:
            if sym.is_global and sym.defined and sym.name in over.undefine:
                elf.undefine(sym)
        staged = out / f"{n:04d}.in.o"
        staged.write_bytes(elf.data)
        renames = dict(init_renames.get(path, {}))
        for name in infos[path].refs:
            if name in defined or name in interior_names:
                continue
            new = target_of(name)
            if new != elf_name(name):
                renames[elf_name(name)] = adapted.get(name, new)
                popped = stdcall_bytes(name)
                if popped and coff_name(new) in actual:
                    convention.append(f"{source[path]}: {name} -> {new}: caller expects {popped} bytes popped")
            elif name not in actual and name not in absolute:
                unresolved[name].append(source[path] or path.name)
        options = [f"--globalize-symbol={name}" for name in sorted(over.globalize)]
        options += [f"--remove-section={name}" for name in sorted(init_remove.get(path, ()))]
        for name, section, value, is_func in over.add:
            secname = elf.sections[section].name
            if sum(1 for s in elf.sections if s.name == secname) != 1:
                raise SystemExit(f"elf_link: {path}: section name {secname} is not unique; cannot add {name}")
            options.append(f"--add-symbol={name}={secname}:{value:#x},global,{'function' if is_func else 'object'}")
        if renames:
            table_file = out / f"{n:04d}.renames"
            table_file.write_text("".join(f"{old} {new}\n" for old, new in sorted(renames.items())))
            options.append(f"--redefine-syms={table_file}")
        response = out / f"{n:04d}.rsp"
        response.write_text("\n".join(options + [str(staged), str(target)]) + "\n")
        result = subprocess.run([args.objcopy, f"@{response}"], capture_output=True, text=True)
        if result.returncode:
            raise SystemExit(f"elf_link: objcopy failed for {path}:\n{result.stderr}")
        plain_strings(target)
        staged.unlink()
        final.append(target)

    lines = ["# Generated by tools/host/elf_link.py. Do not edit.", ".section .rodata.ta_game_init_table,\"a\"",
             ".globl ta_game_init_table", ".balign 4", "ta_game_init_table:"]
    lines += [f"    .4byte \"{plain(name)}\"" for name in table]
    lines += ["    .4byte 0", ""]
    for name in sorted(absolute):
        lines += [f".globl \"{plain(elf_name(name))}\"", f".set \"{plain(elf_name(name))}\", {absolute[name]}"]
    lines += adapter_code
    (out / "ta_link_gen.S").write_text("\n".join(lines) + "\n")
    (out / "objects.rsp").write_text("".join(f"{p}\n" for p in final))
    (out / "aliases.txt").write_text("".join(f"{a}\t{target_of(a)}\n" for a in sorted(aliases)))
    (out / "unresolved.txt").write_text(
        "".join(f"{name}\t{len(files)}\t{' '.join(sorted(set(files))[:4])}\n" for name, files in sorted(unresolved.items())))
    (out / "convention.txt").write_text("".join(line + "\n" for line in sorted(set(convention))))
    (out / "abi.txt").write_text("".join(line + "\n" for line in adapter_lines))
    (out / "initialisers.txt").write_text(
        "".join(f"run\t{name}\n" for name in table) + "".join(f"dropped\t{src}\t{sec}\n" for src, sec in init_dropped))

    say(f"{len(objects)} objects; {statics} statics made global; {entries} entry symbols; "
        f"{pieces} duplicate globals at one address and {duplicates} duplicate names dropped")
    say(f"{len(aliases)} aliases; {interior_done} of {len(interior)} interior names placed; {len(absolute)} absolute; {bound} library members bound")
    say(f"initialisers: {len(table)} run, dropped from {len({s for s, _ in init_dropped})} files")
    say(f"{len(unresolved)} names defined by no game object and no native name (see unresolved.txt); "
        f"{len(set(convention))} convention warnings; {len(adapter_lines)} spellings through an adapter (abi.txt)")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    for name, func in (("extra-data", cmd_extra_data), ("prep", cmd_prep)):
        p = sub.add_parser(name)
        p.add_argument("--fork", type=Path, required=True)
        p.add_argument("--objects", type=Path, required=True)
        p.add_argument("--out", type=Path, required=True)
        p.add_argument("--exe", default=None)
        p.add_argument("--natives", type=Path, default=None)
        p.add_argument("--objcopy", default="llvm-objcopy")
        p.set_defaults(func=func)
    p = sub.add_parser("library")
    p.add_argument("object", nargs="*")
    p.add_argument("--objects", type=Path, required=True)
    p.add_argument("--natives", type=Path, required=True)
    p.add_argument("--gcc", required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--objcopy", default="llvm-objcopy")
    p.set_defaults(func=cmd_library)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
