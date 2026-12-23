# SPDX-License-Identifier: MIT
"""Read 32-bit little-endian ELF relocatable objects, and present them to the
fork's link tools (tools/aliases.py, tools/objread.py) in the shape those tools
expect of a COFF object.

The fork repairs names at link time by the address each name has in the
original program. Its tools read COFF objects. The port compiles the same
source to ELF objects with the same (Microsoft) name mangling, so the same
logic applies once an object looks alike: this module is that adapter, plus an
overlay of changes that the port has decided on and not yet written to disk
(symbols made global, made undefined, or added).
"""

from __future__ import annotations

import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_REL, SHT_GROUP = 2, 4, 8, 9, 17
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR, SHF_MERGE = 1, 2, 4, 0x10
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2
STT_NOTYPE, STT_OBJECT, STT_FUNC, STT_SECTION, STT_FILE = 0, 1, 2, 3, 4

# COFF values the fork's tools test for.
COFF_CODE, COFF_UNINIT, COFF_COMDAT, COFF_WRITE = 0x20, 0x80, 0x1000, 0x80000000
COFF_DIR32, COFF_REL32 = 0x06, 0x14
EM_386, EM_RISCV = 3, 243
R_386_32, R_386_PC32, R_386_PLT32 = 1, 2, 4
R_RISCV_32, R_RISCV_JAL, R_RISCV_CALL, R_RISCV_CALL_PLT = 1, 17, 18, 19
R_RISCV_PCREL_HI20, R_RISCV_HI20 = 23, 26
# What a relocation does with its symbol, in COFF's terms. The low half of a
# RISC-V address pair (LO12) names the same symbol as its high half, or a
# local label at it, and carries nothing new.
KINDS = {
    EM_386: {R_386_32: COFF_DIR32, R_386_PC32: COFF_REL32, R_386_PLT32: COFF_REL32},
    EM_RISCV: {R_RISCV_32: COFF_DIR32, R_RISCV_HI20: COFF_DIR32, R_RISCV_PCREL_HI20: COFF_REL32,
               R_RISCV_JAL: COFF_REL32, R_RISCV_CALL: COFF_REL32, R_RISCV_CALL_PLT: COFF_REL32},
}

_DECORATED = re.compile(r"^[_@].*@\d+$")
_VERBATIM = ("?", ".", "__real@", "__xmm@", "$")


def coff_name(name: str) -> str:
    """The name a COFF object for 32-bit x86 would hold for an ELF symbol of
    the Microsoft-ABI ELF target. C++ names and __stdcall names (_name@N) are
    equal in both. A __cdecl C name has a leading underscore in COFF only."""
    if not name or name.startswith(_VERBATIM) or _DECORATED.match(name):
        return name
    return "_" + name


def elf_name(name: str) -> str:
    """The inverse of coff_name()."""
    if not name or name.startswith(_VERBATIM) or _DECORATED.match(name):
        return name
    return name[1:] if name.startswith("_") else name


@dataclass
class Section:
    index: int
    name: str
    type: int
    flags: int
    offset: int
    size: int
    link: int
    info: int
    in_group: bool = False


@dataclass
class Symbol:
    index: int
    name: str
    value: int
    size: int
    bind: int
    type: int
    shndx: int

    @property
    def defined(self) -> bool:
        return self.shndx not in (SHN_UNDEF, SHN_COMMON)

    @property
    def is_global(self) -> bool:
        return self.bind in (STB_GLOBAL, STB_WEAK)


@dataclass
class Reloc:
    offset: int
    sym: int
    type: int
    addend: int


@dataclass
class ElfObject:
    path: Path
    data: bytearray
    sections: list[Section] = field(default_factory=list)
    symbols: list[Symbol] = field(default_factory=list)
    relocs: dict[int, list[Reloc]] = field(default_factory=dict)
    symtab_offset: int = 0
    machine: int = EM_386

    @classmethod
    def read(cls, path: Path) -> "ElfObject":
        data = bytearray(Path(path).read_bytes())
        if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
            raise SystemExit(f"{path}: not a 32-bit little-endian ELF file")
        shoff, = struct.unpack_from("<I", data, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x2E)
        if shnum == 0 or shstrndx == 0xFFFF:
            raise SystemExit(f"{path}: more sections than this reader handles")
        raw = [struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
        names = raw[shstrndx]

        def cstr(table_offset: int, at: int) -> str:
            end = data.index(b"\0", table_offset + at)
            return data[table_offset + at:end].decode("latin-1")

        obj = cls(Path(path), data)
        obj.machine, = struct.unpack_from("<H", data, 0x12)
        if obj.machine not in KINDS:
            raise SystemExit(f"{path}: machine {obj.machine} is neither x86 nor RISC-V")
        for i, (name, typ, flags, _, offset, size, link, info, _, _) in enumerate(raw):
            obj.sections.append(Section(i, cstr(names[4], name), typ, flags, offset, size, link, info))
        for sec in obj.sections:
            if sec.type == SHT_GROUP:
                members = struct.unpack_from(f"<{sec.size // 4}I", data, sec.offset)
                for member in members[1:]:
                    obj.sections[member].in_group = True
        symtab = next((s for s in obj.sections if s.type == SHT_SYMTAB), None)
        if symtab is not None:
            obj.symtab_offset = symtab.offset
            strings = obj.sections[symtab.link].offset
            for i in range(symtab.size // 16):
                name, value, size, info, _, shndx = struct.unpack_from("<IIIBBH", data, symtab.offset + i * 16)
                sym = Symbol(i, cstr(strings, name), value, size, info >> 4, info & 0xF, shndx)
                if sym.type == STT_SECTION and not sym.name and shndx < len(obj.sections):
                    sym.name = obj.sections[shndx].name
                obj.symbols.append(sym)
        for sec in obj.sections:
            if sec.type not in (SHT_REL, SHT_RELA):
                continue
            step = 8 if sec.type == SHT_REL else 12
            target = obj.sections[sec.info]
            out = obj.relocs.setdefault(sec.info, [])
            for i in range(sec.size // step):
                if sec.type == SHT_REL:
                    off, info = struct.unpack_from("<II", data, sec.offset + i * step)
                    addend = 0
                    if target.type != SHT_NOBITS and off + 4 <= target.size:
                        addend, = struct.unpack_from("<i", data, target.offset + off)
                else:
                    off, info, addend = struct.unpack_from("<IIi", data, sec.offset + i * step)
                out.append(Reloc(off, info >> 8, info & 0xFF, addend))
        return obj

    def body(self, sec: Section) -> bytes:
        if sec.type == SHT_NOBITS:
            return bytes(sec.size)
        return bytes(self.data[sec.offset:sec.offset + sec.size])

    def align_at_least(self, sec: Section, align: int) -> bool:
        """Raise a section's alignment in place. False when it was high enough."""
        at = struct.unpack_from("<I", self.data, 0x20)[0] + sec.index * 40 + 32
        if struct.unpack_from("<I", self.data, at)[0] >= align:
            return False
        struct.pack_into("<I", self.data, at, align)
        return True

    def undefine(self, sym: Symbol) -> None:
        """Make a defined global symbol an undefined reference, in place."""
        at = self.symtab_offset + sym.index * 16
        name, = struct.unpack_from("<I", self.data, at)
        struct.pack_into("<IIIBBH", self.data, at, name, 0, 0, (STB_GLOBAL << 4) | STT_NOTYPE, 0, SHN_UNDEF)

    def global_symbol(self, name: str) -> Symbol | None:
        for sym in self.symbols:
            if sym.name == name and sym.is_global and sym.defined:
                return sym
        return None


@dataclass
class Overlay:
    """Changes to one object that are decided and not yet written."""
    globalize: set[str] = field(default_factory=set)        # local names made global
    undefine: set[str] = field(default_factory=set)         # defined global names made undefined
    add: list[tuple[str, int, int, bool]] = field(default_factory=list)  # name, section, value, is function


class Adapter:
    """ELF objects as the fork's objread.Obj and objread.ObjectInfo, names in
    COFF spelling, with each object's overlay applied."""

    def __init__(self, objread):
        self.objread = objread
        self.cache: dict[Path, ElfObject] = {}
        self.overlays: dict[Path, Overlay] = {}

    def elf(self, path: Path) -> ElfObject:
        path = Path(path)
        if path not in self.cache:
            self.cache[path] = ElfObject.read(path)
        return self.cache[path]

    def overlay(self, path: Path) -> Overlay:
        return self.overlays.setdefault(Path(path), Overlay())

    def view(self, path: Path) -> list[tuple[str, int, int, bool, bool]]:
        """(COFF name, section or 0, value, is global, is function) of every
        symbol that is not a section or file symbol, with the overlay applied."""
        elf, over = self.elf(path), self.overlay(path)
        out = []
        for sym in elf.symbols[1:]:
            if sym.type in (STT_SECTION, STT_FILE) or not sym.name or sym.name.startswith(".L"):
                continue
            is_global = sym.is_global or (sym.name in over.globalize and sym.defined)
            section = sym.shndx if sym.defined and sym.shndx < SHN_ABS else (-1 if sym.shndx == SHN_ABS else 0)
            value = sym.value
            if sym.is_global and sym.defined and sym.name in over.undefine:
                section, value = 0, 0
            out.append((coff_name(sym.name), section, value, is_global, sym.type == STT_FUNC))
        out += [(coff_name(name), section, value, True, is_func) for name, section, value, is_func in over.add]
        return out

    def _chars(self, sec: Section) -> int:
        chars = 0
        if sec.flags & SHF_EXECINSTR:
            chars |= COFF_CODE
        if sec.type == SHT_NOBITS:
            chars |= COFF_UNINIT
        if sec.flags & SHF_WRITE:
            chars |= COFF_WRITE
        if sec.in_group:
            chars |= COFF_COMDAT
        return chars

    def parse(self, path: Path, data: bytes | None = None, library: bool = False):
        """objread.parse() for an ELF object."""
        o = self.objread
        elf = self.elf(path)
        kinds = KINDS[elf.machine]
        secs = []
        for sec in elf.sections[1:]:
            relocs = [(r.offset, r.sym, kinds.get(r.type, 0x100 + r.type)) for r in elf.relocs.get(sec.index, [])]
            secs.append(o.Sec(sec.index, sec.name, self._chars(sec), elf.body(sec), relocs))
        obj = o.Obj(Path(path), secs, {}, bytes(elf.data), library)
        for i, (name, section, value, is_global, is_func) in enumerate(self.view(path)):
            sym = o.Sym(i, name, value, section, 2 if is_global else 3, is_func)
            obj.syms[i] = sym
            if section > 0:
                obj.secs[section - 1].starts.append(value)
                if is_global:
                    obj.externals[name] = sym
            elif is_global and section == -1:
                obj.absolutes[name] = value
        for sec in secs:
            sec.starts = sorted(set(sec.starts))
        return obj

    def read_object(self, src: str, data: bytes | None = None):
        """objread.read_object() for an ELF object."""
        o = self.objread
        elf = self.elf(Path(src))
        info = o.ObjectInfo(str(src))
        for name, section, value, is_global, is_func in self.view(Path(src)):
            if not is_global:
                continue
            if section > 0:
                sec = elf.sections[section]
                weak = any(s.name == elf_name(name) and s.bind == STB_WEAK for s in elf.symbols)
                info.defs[name] = o.Definition(name, bool(sec.flags & SHF_EXECINSTR), sec.name,
                                               2 if (sec.in_group or weak) else 0, sec.size, "")
            elif section == 0:
                # An undefined ELF symbol carries no type, as with clang-cl's COFF.
                info.refs[name] = False
        return info
