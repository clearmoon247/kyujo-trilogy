#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Turns one game's compiled code into one module of the trilogy's program: a single object file whose only visible name is the game's entry
point (trilogy_<game>_main), plus the few names the system itself must find (JNI functions on Android).

The three games are separate projects with thousands of names in common (Pokemon Stadium 0 and Pokemon Stadium come from the same kind of
decompilation; all three carry the same platform layer). Linked side by side they would clash. So each game is first linked on its own into one
relocatable object (`ld -r`, which also pulls in the members of its own static libraries that it uses), and then every name defined in that object
is made local except the entry point, which is renamed from main/SDL_main. What the game needs from outside (the C and C++ libraries, SDL, the
graphics library, the system) stays an open reference and is satisfied once, by the final link of the program.

    make_module.py --game kyujo --ld LD --objcopy OBJCOPY --out module.o [--keep SYM ...] [--keep-prefix P ...] [--ld-arg ARG ...] inputs...
inputs are object files and static libraries (.a).
"""
import argparse
import os
import subprocess
import sys


def run(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("make_module: %s failed:\n  %s\n%s" % (what, " ".join(cmd)[:600], (r.stderr or r.stdout)[-4000:]))
    return r.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True)
    ap.add_argument("--ld", required=True)
    ap.add_argument("--objcopy", required=True)
    ap.add_argument("--nm", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--keep", action="append", default=[], help="a defined name that stays visible")
    ap.add_argument("--keep-prefix", action="append", default=[], help="defined names with this prefix stay visible (e.g. Java_org_kyujo_)")
    ap.add_argument("--redefine", action="append", default=[], metavar="OLD=NEW", help="rename a defined symbol and keep it visible")
    ap.add_argument("--ld-arg", action="append", default=[], help="an extra option for the partial link (e.g. --wrap=NAME)")
    ap.add_argument("--entry", action="append", default=["SDL_main", "main"], help="names the game's entry point may have, in order of preference")
    ap.add_argument("--symbol-prefix", default="", help="the target's prefix of C names in objects ('_' on 32-bit Windows; none elsewhere)")
    ap.add_argument("--keep-std-weak", action="store_true",
                    help="C++ games: the weak copies of the C++ standard library's templates (std::, __gnu_cxx::) stay visible; the library itself may rely on them")
    ap.add_argument("inputs", nargs="+")
    a = ap.parse_args()

    raw = a.out + ".raw.o"
    objs = [i for i in a.inputs if not i.endswith(".a")]
    libs = [i for i in a.inputs if i.endswith(".a")]
    cmd = [a.ld, "-r", "-o", raw] + a.ld_arg + objs
    if libs:
        cmd += ["--start-group"] + libs + ["--end-group"]
    run(cmd, "partial link of %s" % a.game)

    defined = {}
    for line in run([a.nm, "--defined-only", "-g", raw], "nm").splitlines():
        parts = line.split()
        if len(parts) >= 3:
            defined[parts[-1]] = parts[-2]
    p = a.symbol_prefix
    entry = next((p + e for e in a.entry if p + e in defined and defined[p + e] in "TtW"), None)
    if not entry:
        sys.exit("make_module: %s has no entry point (looked for %s)" % (a.game, ", ".join(a.entry)))
    new_entry = "%strilogy_%s_main" % (p, a.game)
    keep = {entry, new_entry} | set(a.keep)      # both names: LLVM's objcopy matches the old name, GNU objcopy the new one
    std_prefixes = ("_ZNSt", "_ZNKSt", "_ZSt", "_ZNSa", "_ZNKSa", "_ZNSs", "_ZNKSs", "_ZNSi", "_ZNSo", "_ZN9__gnu_cxx", "_ZNK9__gnu_cxx",
                    "_ZTISt", "_ZTSSt", "_ZTVSt", "_ZTTSt", "_ZGVZNSt", "_ZGVZNKSt", "_ZZNSt", "_ZZNKSt")
    for name, kind in defined.items():
        if any(name.startswith(p + k) for k in a.keep_prefix):
            keep.add(name)
        elif a.keep_std_weak and kind in "WVu" and name[len(p):].startswith(std_prefixes):
            keep.add(name)
    redefs = ["--redefine-sym", "%s=%s" % (entry, new_entry)]
    for spec in a.redefine:
        old, new = spec.split("=", 1)
        if p + old in defined:
            keep.add(p + old)
            keep.add(p + new)
            redefs += ["--redefine-sym", "%s=%s" % (p + old, p + new)]
    keep_file = a.out + ".keep.txt"                 # a file: a C++ game can keep hundreds of names (no command-line length limit)
    with open(keep_file, "w") as f:
        f.write("\n".join(sorted(keep)) + "\n")
    run([a.objcopy, "--keep-global-symbols=" + keep_file] + redefs + [raw, a.out], "objcopy of %s" % a.game)
    os.remove(raw)
    os.remove(keep_file)
    visible = [l.split()[-1] for l in run([a.nm, "--defined-only", "-g", a.out], "nm").splitlines() if l.strip()]
    print("module %s: %s, %d visible name(s): %s" % (a.game, a.out, len(visible), ", ".join(visible[:6]) + (" ..." if len(visible) > 6 else "")))


if __name__ == "__main__":
    main()
