#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""Checks that a finished program keeps all of its memory inside the window 0x10000000 .. 0x10FFFFFF.

    imagelimit.py build/linux32/kyujo            # prints the image's first and last address and the room left

Why this matters. The program's own memory (code, the data the decomp does not place at a console address, the threads' stacks) is native memory, and
its addresses sometimes get into the game's data: a pointer handed to the hardware (osVirtualToPhysical returns it unchanged), a pointer in a display
list. The game's other kinds of address must never be mistaken for those:
  - a ROM offset or physical RAM address (0 .. 0x00FFFFFF; the game also keeps ROM offsets in pointer-typed variables, and the translation between
    pointers and console addresses (src/platform/host_be.c) passes such values through unchanged);
  - a SEGMENTED display list address, whose bits 24..27 are a segment number 1..15 (src/memmap.c).
Everything in 0x10000000 .. 0x10FFFFFF has bits 24..27 equal to 0 (a plain address for the display list interpreter) and lies above every ROM offset, so a
native address is never taken for either. The console's RAM itself is one native block inside the window (gMainImage). The link places the image at the
bottom of the window (targets.py, IMAGE_BASE) and this check fails the build if its end ever leaves it. It reads the file's headers only; ELF32 and PE32
are understood.
"""
import struct
import sys

BASE = 0x10000000
LIMIT = 0x11000000
MIN_ROOM = 0x001C0000       # require 1.75 MiB of room: the game threads' stacks are inside the image (host_mips.c), so this is only a margin for growth


def image_extent(path):
    """(first address, one past the last address) of the memory image described by the file's headers."""
    d = open(path, "rb").read()
    if d[:4] == b"\x7fELF":
        if d[4] != 1:
            raise SystemExit("%s: not a 32-bit ELF file" % path)
        e_phoff, = struct.unpack_from("<I", d, 0x1C)
        e_phentsize, e_phnum = struct.unpack_from("<HH", d, 0x2A)
        lo, hi = None, 0
        for i in range(e_phnum):
            p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from("<8I", d, e_phoff + i * e_phentsize)
            if p_type == 1:                                  # PT_LOAD
                lo = p_vaddr if lo is None else min(lo, p_vaddr)
                hi = max(hi, p_vaddr + p_memsz)
        return lo, hi
    if d[:2] == b"MZ":
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        opt = pe + 24
        image_base, = struct.unpack_from("<I", d, opt + 28)
        size_of_image, = struct.unpack_from("<I", d, opt + 56)
        return image_base, image_base + size_of_image
    raise SystemExit("%s: neither an ELF nor a PE file" % path)


def main(argv):
    if len(argv) != 1:
        print(__doc__)
        return 2
    lo, hi = image_extent(argv[0])
    room = LIMIT - hi
    print("image 0x%08X .. 0x%08X (%.2f MiB); room below 0x%08X: %.2f MiB" % (lo, hi, (hi - lo) / 1048576.0, LIMIT, room / 1048576.0))
    if lo < BASE:
        print("FAIL: the image starts below 0x%08X (ROM offsets and physical RAM addresses live there)." % BASE)
        return 1
    if room < MIN_ROOM:
        print("FAIL: less than %.1f MiB of room left. Addresses at or above 0x%08X would be taken for segment numbers." % (MIN_ROOM / 1048576.0, LIMIT))
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
