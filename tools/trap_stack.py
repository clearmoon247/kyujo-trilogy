#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Turns the stack of a trapped game thread (the log line "core: trap: stack (offsets in the program): ...", Windows) into function names.

    trap_stack.py <unstripped KyujoTrilogy.exe> <kyujo|kyujo0> "<offsets from the log line>"

The exe must be the very build the log came from (build/trilogy-windows/KyujoTrilogy.exe; the packaged one has no symbols). The
game's WebAssembly functions are named w2c_kyujo_f<n> in the program; <n> is looked up in the game's function map (build/desktop-fnmap.txt).
"""
import bisect
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NM = os.path.join(ROOT, ".work/games/kyujo2/.work/sysroot/usr/bin/x86_64-w64-mingw32-nm")


def main():
    if len(sys.argv) != 4 or sys.argv[2] not in ("kyujo", "kyujo0"):
        sys.exit(__doc__)
    exe, game, offsets = sys.argv[1], sys.argv[2], [int(x, 16) for x in sys.argv[3].split()]
    data = open(exe, "rb").read(4096)
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    base = struct.unpack_from("<Q", data, pe + 24 + 24)[0]               # ImageBase (PE32+ optional header)
    syms = []
    for line in subprocess.run([NM, "-n", exe], capture_output=True, text=True).stdout.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "Tt":
            syms.append((int(parts[0], 16), parts[2]))
    addrs = [a for a, _ in syms]
    fnmap = {}
    suf = os.environ.get("TRILOGY_KYUJO_SUFFIX", "") if game == "kyujo" else ""
    path = os.path.join(ROOT, ".work/games", "Kyujo0" if game == "kyujo0" else "Kyujo", "build/desktop%s-fnmap.txt" % suf)
    if not os.path.exists(path):
        path = os.path.join(ROOT, ".work/games", "Kyujo0" if game == "kyujo0" else "Kyujo", "build/desktop-fnmap.txt")
    if os.path.exists(path):
        for line in open(path):
            k, _, v = line.strip().partition(":")
            if k.isdigit():
                fnmap[int(k)] = v
    for off in offsets:
        i = bisect.bisect_right(addrs, base + off) - 1
        name = syms[i][1] if i >= 0 else "?"
        shown = name
        tag = "w2c_kyujo_f"
        if tag in name:
            n = name.split(tag)[1].split("_")[0]
            if n.isdigit():
                shown = "%s  (game: %s)" % (name, fnmap.get(int(n), "f%s" % n))
        print("%10x  %s+0x%x" % (off, shown, base + off - (syms[i][0] if i >= 0 else 0)))


if __name__ == "__main__":
    main()
