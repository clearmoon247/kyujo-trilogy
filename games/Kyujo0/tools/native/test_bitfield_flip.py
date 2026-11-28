#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""Self-test of bitfield_flip.py: the rewrite on small inputs, and (when clang is installed) its claim checked against clang's own layouts,
including a negative control (the unflipped copy must be reported as different)."""
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bitfield_flip as bf  # noqa: E402

fails = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails.append(what)


def flipped(text):
    lines = text.split("\n")
    for first, last in list(bf.runs_in(lines)):
        why = bf.flip_run(lines, first, last)
        if why:
            return why
    return "\n".join(lines)


# one unit: reversed, comments and offsets stay where they are
out = flipped("    /* 0x00 */ u32 a : 4; // x\n    u32 b : 2;\n    u32 c : 26;")
check(out == "    /* 0x00 */ u32 c : 26;\n    u32 b : 2;\n    u32 a : 4; // x", "one 32-bit unit is reversed; the offset comment stays on the first line, a trailing comment travels with its field")
# units that are exactly filled continue the same run: clang reads such a run through ONE merged access unit, so the whole run is reversed
# (the verification below is the judge of that, not this model)
out = flipped("u8 a : 3;\nu8 b : 5;\nu8 c : 8;")
check(out == "u8 c : 8;\nu8 b : 5;\nu8 a : 3;", "exactly filled units are reversed as one access unit")
# a field that does not fit starts a new unit: the two units are reversed separately
out = flipped("u8 a : 3;\nu8 b : 4;\nu8 c : 5;\nu8 d : 3;")
check(out == "u8 b : 4;\nu8 a : 3;\nu8 d : 3;\nu8 c : 5;", "a field that does not fit starts a new unit; units are reversed separately")
# qualifiers
out = flipped("volatile u8 a : 1;\nu8 b : 7;")
check(out == "u8 b : 7;\nvolatile u8 a : 1;", "a `volatile` field takes part")
# unnamed padding
out = flipped("u32 : 1;\nu32 x : 3;\nu32 : 4;")
check(out == "u32 : 4;\nu32 x : 3;\nu32 : 1;", "unnamed padding fields are reordered too")
# a narrower declared type inside a run of wider ones takes the run's type (verify then decides whether that was right)
out = flipped("u32 a : 4;\nu16 b : 9;\nu32 c : 19;")
check(out == "u32 c : 19;\nu32 b : 9;\nu32 a : 4;", "a u16 field among u32 fields is declared with the run's type")

if shutil.which("clang"):
    with tempfile.TemporaryDirectory() as d:
        orig, flip = os.path.join(d, "o"), os.path.join(d, "f")
        for t in (orig, flip):
            os.makedirs(os.path.join(t, "src"))
        src = "typedef unsigned int u32; typedef unsigned char u8;\nstruct S {\n    u32 a : 4;\n    u32 b : 2;\n    u32 : 2;\n    u32 c : 24;\n    u8 d;\n} g;\nstruct T {\n    u8 x : 1;\n    u8 y : 7;\n    u8 z : 8;\n    u8 w;\n} h;\nint f(void) { return g.a + g.b + g.c + h.x + h.y + h.z; }\n"
        for t in (orig, flip):
            open(os.path.join(t, "src", "t.c"), "w").write(src)
        bf.flip_file(os.path.join(flip, "src", "t.c"))

        class A:  # noqa: D401
            pass
        a = A()
        a.orig, a.tree, a.files, a.jobs = orig, flip, ["src/t.c"], 1
        check(bf.verify_file(a, "src/t.c") == [], "verify: the flipped file has clang's console layout")
        a.tree = orig
        bf.COMPARED[:] = [0, 0]
        check(len(bf.verify_file(a, "src/t.c")) == 2 and bf.COMPARED[0] >= 7, "verify: the UNflipped file is reported (negative control) and fields were really compared")
else:
    print("skip clang checks (clang not installed)")

print("%d failure(s)" % len(fails))
sys.exit(1 if fails else 0)
