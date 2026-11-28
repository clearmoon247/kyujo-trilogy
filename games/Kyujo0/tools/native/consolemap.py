# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""The console's address map for the Japanese original, as far as the native build needs it. Standard library only.

Why this exists. The decomp registers (and therefore compiles) only part of the game's data; the rest exists only in the ROM, and even the part
that is compiled is laid out by IDO, not by clang (a byte comparison of the registered .data/.rodata against the ROM matched 0 of 13 sections).
So the native program does not use its own copy of the game's variables. It keeps the console's RAM, as one native block (`gMainImage`, the size of
the console's 4 MB without Expansion Pak), and every variable the decomp names by its console address (`D_80071234`, a documented symbol, a
function-local static `f.D_81154C50`) IS that place in the block. The resident program is loaded into it from the ROM at start-up; the memory pool, the
stacks, the code overlays ("fragments", loaded and relocated by the game's own loader) are all inside it, exactly as on the console.

Inside the program an address that points into the RAM is kept in its CONSOLE form (0x80xxxxxx) wherever it is data (in game memory, in an integer, in
a display list), and is converted to the native pointer when it is turned into a pointer to be dereferenced (be_memory.py: HostI2P / HostP2I, in
src/platform/host_be.c). A symbol the console linked into a code overlay (0x81000000 and up) is a LINK address; where a pointer to it is dereferenced
the host looks up where the game's loader put that overlay (the game's own table gFragments) and uses that place.
"""
import csv
import glob
import json
import os
import re

RAM_BASE = 0x80000000             # console RAM: the OS variables at 0x80000300.. are part of it
RAM_BYTES = 0x400000              # 4 MB: the console without Expansion Pak (osMemSize; the game sizes its pool by it, include/variables.h)
ROM_LOAD_BASE = 0x80000400        # where the ROM's bytes [rom_start, rom_end) are loaded

_D_NAME = re.compile(r"D_(?:FLT_|DBL_)?([0-9A-Fa-f]{8})(?:_\d+)?$")


def name_address(name):
    """The address an address-style name spells (`D_80071234`, `D_FLT_81136178`, `D_0017ED00_2`), or None."""
    m = _D_NAME.fullmatch(name)
    return int(m.group(1), 16) if m else None


class ConsoleMap:
    def __init__(self, tree):
        d = json.load(open(os.path.join(tree, "docs", "mappings", "resident-fragments.json")))
        res = d["resident"]
        self.bss_end = int(res["bss_end"], 16)
        self.rom_start = int(res["rom_start"], 16)            # ROM offset of the byte at ROM_LOAD_BASE
        self.rom_end = int(res["rom_end"], 16)
        self.fragments = d["fragments"]
        self._ranges = None
        self._dir_slots = None
        # documented symbols (name -> address)
        self.symbols = {}
        for p in sorted(glob.glob(os.path.join(tree, "linker_scripts", "jp", "symbol_addrs*.txt"))):
            for line in open(p):
                m = re.match(r"^(\w+)\s*=\s*(0x[0-9A-Fa-f]+);", line.strip())
                if m:
                    self.symbols.setdefault(m.group(1), int(m.group(2), 16))
        # code: console address -> C name (docs/function-matches.csv); owner `func_XXXXXXXX` is the name the decomp's code uses
        self.functions = {}
        path = os.path.join(tree, "docs", "function-matches.csv")
        if os.path.exists(path):
            for r in csv.DictReader(open(path)):
                if r["build"] == "c" and r["c_name"]:
                    self.functions[r["owner"]] = (int(r["vram"], 16), r["c_name"], r["source"])

    # -- the memory ------------------------------------------------------------------------------------------------------------------
    @staticmethod
    def locate(addr):
        """Offset in the RAM block for a console RAM address, or None."""
        if RAM_BASE <= addr < RAM_BASE + RAM_BYTES:
            return addr - RAM_BASE
        return None

    @staticmethod
    def is_link(addr):
        """True for an address in code-overlay space (0x81000000 .. 0x8FFFFFFF): where the console linked an overlay, not where it runs."""
        return 0x81000000 <= addr < 0x90000000

    def own_slots(self, source):
        """The link slots (address & 0xFFF00000) of the code overlay that the source file `source` (path relative to the decomp) belongs to: the slots of
        the functions the decomp lists for the same directory under src/fragments. A reference an overlay makes to an address in one of ITS OWN slots is
        relocated by the game's loader; a reference to another overlay's address is not (the relocation tables only point into the fragment itself)."""
        parts = source.replace("\\", "/").split("/")
        if not (len(parts) >= 4 and parts[0] == "src" and parts[1] == "fragments"):
            return set()
        if self._dir_slots is None:
            self._dir_slots = {}
            for vram, _, src in self.functions.values():
                sp = src.replace("\\", "/").split("/")
                if vram >= 0x81000000 and len(sp) >= 4 and sp[0] == "src" and sp[1] == "fragments":
                    self._dir_slots.setdefault(sp[2], set()).add(vram & 0xFFF00000)
        return self._dir_slots.get(parts[2], set())

    def in_overlay(self, addr):
        """True when `addr` lies in the memory of an overlay (link_base .. link_base + ram_size, its bss included). A decomp name such as D_84390300
        for a variable in the battle overlay is only a NAME: nothing is linked there, so such a variable is an ordinary C variable."""
        if self._ranges is None:
            self._ranges = sorted((int(f["link_base"], 16), int(f["link_base"], 16) + int(f["ram_size"], 16)) for f in self.fragments)
        return any(lo <= addr < hi for lo, hi in self._ranges)

    # -- names ---------------------------------------------------------------------------------------------------------------------
    def address_of(self, name):
        """Console address of a data symbol, from its name or the decomp's documentation; None when unknown. `name` may be a function-local
        static (`osGbSetNextBuffer.hdwr_bug_flag`, `GbEmu_RunFrame.D_81154C50`)."""
        base = name.rsplit(".", 1)[-1]
        if "." not in name:
            a = name_address(base)
            if a is not None:
                return a
        # A function-local static named `D_xxxxxxxx` is NOT at that address: the decomp took such names from another game's build (verified for
        # PokeIcon_InitPreviewScene.D_8006F3E0, whose data the original loads from 0x800607C0, and for Color_InterpolateFromGray / LabItem_*, which
        # use other addresses than their statics' names). Only a documented symbol places one; otherwise it is the function's own private variable.
        if name in self.symbols:
            return self.symbols[name]
        return self.symbols.get(base)

    def fingerprint(self):
        """A short text that changes when anything this map decides changes (part of the object cache key)."""
        import hashlib
        h = hashlib.sha256()
        h.update(repr((RAM_BASE, RAM_BYTES, self.bss_end, sorted(self.symbols.items()))).encode())
        return h.hexdigest()[:16]
