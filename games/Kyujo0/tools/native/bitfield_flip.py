#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""Makes C bit-fields mean the same bits on a little-endian PC as they do on the console (MIPS, big-endian), for a whole source tree.

    bitfield_flip.py flip   --tree TREE                      # rewrites the tree in place (a copy of the decomp, never the decomp itself)
    bitfield_flip.py verify --orig TREE0 --tree TREE [--jobs N] [files...]   # compares clang's own layouts of the two trees

The problem. MIPS (big-endian) fills a storage unit from its MOST significant bit: the first declared bit-field is the top one. x86 fills it
from the LEAST significant bit. So `u32 codec : 4; u32 medium : 2;` puts `codec` at bits 31..28 on the console and at bits 3..0 on a PC;
the same C code then reads other bits (this is what silenced the Game Boy sound in the earlier port, and what tools/native/be_memory.py
refuses to translate). clang reads a bit-field with ONE load of the whole storage unit (verified: `load i32` for a `u32` field), and be_memory.py
already byte-reverses such a load, so the unit's VALUE is the console's. Only the position of each field inside that value is wrong.

The fix. Within every storage unit the declaration order is REVERSED. A PC then places the last-declared field at bit 0 and the first-declared
at the top, which is exactly where the console put them. Nothing else changes: the unit boundaries are the same on both machines (a field
never straddles the boundary of its declared type's unit), sizes and the offsets of other members are unchanged, and the leading
`/* 0x04 */` comments stay where they are (only `type name : width;` and what follows it on the line move).

Why this is checked and not trusted. `verify` compiles every file of both trees with clang for the console's layout (mips-unknown-linux-gnu,
big-endian, o32) and for the PC, takes clang's own bit-field table (`CGBitFieldInfo`: Offset = shift of the field inside its unit, Size,
StorageSize, StorageOffset) and the record sizes/member offsets, and requires them to be equal field by field (matched by record
position and field name). A mismatch prints the record and the field. Cases the flip cannot handle (a run of bit-fields that does not start at a
unit boundary, mixed declared types in one unit, a unit with a hole followed by another member) show up there, and are then fixed by hand in a port patch.

What it does not do: bit-fields in files outside src/ and include/, and bit-fields written on one line with other members (`u8 a:1, b:1;`).
Standard library only; verify needs clang.
"""
import argparse
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

UNIT_BITS = {"u8": 8, "s8": 8, "char": 8, "u16": 16, "s16": 16, "short": 16, "u32": 32, "s32": 32, "int": 32, "unsigned": 32}
DECL = re.compile(r"^(?P<indent>\s*)(?P<lead>(?:/\*.*?\*/\s*)*)(?P<type>(?:(?:volatile|const)\s+)*(?:unsigned\s+|signed\s+)?(?:u8|s8|u16|s16|u32|s32|char|short|int|unsigned)(?:\s+(?:char|short|int))?)"
                  r"\s*(?P<name>[A-Za-z_]\w*)?\s*:\s*(?P<w>\d+)\s*;(?P<tail>.*)$")


def unit_bits(type_text):
    type_text = re.sub(r"\b(volatile|const)\b\s*", "", type_text)
    t = type_text.replace("unsigned", "").replace("signed", "").strip() or "int"
    if type_text.strip() in ("unsigned char", "signed char"):
        return 8
    if type_text.strip() in ("unsigned short", "signed short"):
        return 16
    return UNIT_BITS.get(t, 32)


def runs_in(lines):
    """Yields (first_index, last_index) of every maximal run of bit-field declaration lines (blank and comment-only lines may sit between)."""
    i, n = 0, len(lines)
    while i < n:
        if DECL.match(lines[i]):
            j = i
            k = i + 1
            while k < n:
                if DECL.match(lines[k]):
                    j = k
                elif lines[k].strip() == "" or lines[k].strip().startswith(("//", "/*")) and not DECL.match(lines[k]):
                    pass
                else:
                    break
                k += 1
            yield i, j
            i = j + 1
        else:
            i += 1


def flip_run(lines, first, last):
    """Reverses, in place, the order of the declarations inside each storage unit of the run lines[first..last]. Returns a problem text or None."""
    idx = [k for k in range(first, last + 1) if DECL.match(lines[k])]
    ms = [DECL.match(lines[k]) for k in idx]
    units = {unit_bits(m.group("type")) for m in ms}
    if len(units) != 1:
        # A narrower declared type inside a run of wider ones (the Game Boy sound registers have one `u16 shift4 : 4` among `u32` fields): the field
        # keeps its width, and (unsigned, narrower than either type) its value reads the same through either type, so it is declared with the run's
        # widest type; `verify` then proves the result equal to the console's layout (it is the judge, not this reasoning).
        widest = max(units)
        wide_type = next(m.group("type") for m in ms if unit_bits(m.group("type")) == widest)
        for k, m in zip(idx, ms):
            if unit_bits(m.group("type")) != widest:
                if int(m.group("w")) > min(units):
                    return "a %s bit-field of %s bits among %d-bit units: not handled" % (m.group("type"), m.group("w"), widest)
                lines[k] = lines[k].replace(m.group("type"), wide_type, 1)
        ms = [DECL.match(lines[k]) for k in idx]
    u = max(unit_bits(m.group("type")) for m in ms)
    # Grouping. A field that does not fit in what is left of its unit starts the next unit. A unit that is filled EXACTLY does not end the group:
    # clang reads a run of adjacent bit-fields through one merged access unit (StorageSize in its layout dump: 8, 16, 32 ... up to 192 bits for the Game Boy
    # register block), so such a run has to be reversed as a whole, and `verify` confirms that against clang's own table.
    pos, groups, cur = 0, [], []
    for k, m in zip(idx, ms):
        w = int(m.group("w"))
        if w == 0:                                   # `type : 0;` pads to the next unit
            if cur:
                groups.append(cur)
                cur = []
            pos = (pos + u - 1) // u * u
            continue
        if pos % u + w > u:
            groups.append(cur)
            cur = []
            pos = (pos + u - 1) // u * u
        cur.append(k)
        pos += w
    if cur:
        groups.append(cur)
    for g in groups:
        pieces = []
        for k in g:
            m = DECL.match(lines[k])
            pieces.append((m.group("type"), m.group("name") or "", m.group("w"), m.group("tail")))
        for k, (t, name, w, tail) in zip(g, reversed(pieces)):
            m = DECL.match(lines[k])
            decl = "%s %s : %s;%s" % (t, name, w, tail) if name else "%s : %s;%s" % (t, w, tail)
            lines[k] = m.group("indent") + m.group("lead") + decl
    return None


def flip_file(path):
    with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
        text = f.read()
    lines = text.split("\n")
    problems, changed = [], 0
    for first, last in list(runs_in(lines)):
        before = lines[first:last + 1]
        why = flip_run(lines, first, last)
        if why:
            problems.append("%s:%d: %s" % (path, first + 1, why))
        elif lines[first:last + 1] != before:
            changed += 1
    if changed:
        with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
            f.write("\n".join(lines))
    return changed, problems


def source_files(tree):
    out = []
    for top in ("src", "include"):
        for d, _, names in os.walk(os.path.join(tree, top)):
            out += [os.path.join(d, n) for n in names if n.endswith((".c", ".h", ".inc"))]
    return sorted(out)


MARKER = ".bitfields-flipped"       # present in a tree whose bit-fields were reversed: be_memory then accepts bit-field accesses in it


def flip_tree(tree):
    """Reverses the bit-field declarations of every file under tree/src and tree/include. Returns (runs changed, files changed, problems)."""
    files, runs, problems = 0, 0, []
    for p in source_files(tree):
        c, pr = flip_file(p)
        files += 1 if c or pr else 0
        runs += c
        problems += pr
    if problems:
        sys.exit("bit-fields that bitfield_flip.py cannot handle (fix them in a port patch):\n  " + "\n  ".join(problems))
    return runs, files, problems


def cmd_flip(a):
    runs, files, problems = flip_tree(a.tree)
    print("bit-fields flipped: %d runs changed in %d files" % (runs, files))
    return 0


# --------------------------------------------------------------------------------------------------------------------------- verify

BF_ENTRY = re.compile(r"CGBitFieldInfo Offset:(\d+) Size:(\d+) IsSigned:(\d) StorageSize:(\d+) StorageOffset:(\d+)")
AST_BF = re.compile(r"^\s*\d+:\d+-\d+ \| (\s*)(?:(?:unsigned |signed )?[\w:\s\*]+?)(\w+)$")   # `  0:4-5 |   u32 medium`
AST_ANY = re.compile(r"^\s*(\d+)(?::\d+-\d+)? \| (.*)$")


def layouts(clang_target, tree, rel, flags):
    """{record name: {"bf": {field: (Offset, Size, StorageSize, StorageOffset)}, "plain": sorted [(offset, text)] of the other members + sizeof}}
    for one source file. A record is listed when clang generated code for it (IRgen dump), so records unused by the file are checked in the files that use them."""
    cmd = ["clang", "--target=" + clang_target, "-O0", "-fno-builtin", "-funsigned-char", "-std=gnu89", "-nostdinc", "-w", "-S", "-emit-llvm", "-o", os.devnull,
           "-Wno-error=int-conversion", "-Wno-error=incompatible-function-pointer-types", "-Wno-error=incompatible-pointer-types", "-Wno-error=return-type",
           "-Xclang", "-fdump-record-layouts"] + flags + [os.path.join(tree, rel)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if "error:" in r.stderr:       # a file that does not compile has no IRgen dump: say so instead of "verifying" nothing
        raise RuntimeError("%s: %s" % (rel, [l for l in r.stderr.splitlines() if "error:" in l][0]))
    lines = r.stdout.split("\n")
    ast = {}                                              # record name -> (bit-field names in order, plain members)
    i = 0
    while i < len(lines):
        if lines[i].startswith("*** Dumping AST Record Layout"):
            j = i + 1
            block = []
            while j < len(lines) and not lines[j].startswith("***") and not lines[j].startswith("Record:") and not lines[j].startswith("Layout:"):
                block.append(lines[j])
                j += 1
            hdr = AST_ANY.match(block[0]) if block else None
            if hdr:
                name = re.sub(r"^(struct|union|class) ", "", hdr.group(2).strip())
                names, plain = [], []
                for l in block[1:]:
                    m = AST_ANY.match(l)
                    if m and re.match(r"^\s*\d+:\d+-\d+ \|", l) and len(m.group(2)) - len(m.group(2).lstrip()) == 2:
                        w = m.group(2).split()
                        # an unnamed padding field prints as just its type: give it a position-based name so that two of them do not collide
                        names.append(w[-1] if len(w) > 1 and not w[-1].startswith("(") and w[-1] not in ("char", "short", "int", "long") and not (len(w) == 2 and w[0] in ("unsigned", "signed")) and w[-1] not in ("u8", "u16", "u32", "s8", "s16", "s32") else "<pad%d>" % len(names))
                    elif m:
                        plain.append((m.group(1), re.sub(r"\(unnamed at [^:)]*/", "(unnamed at ", m.group(2))))
                    elif "sizeof" in l:
                        plain.append(("size", l.strip()))
                ast[name] = (names, sorted(plain))
            i = j
        else:
            i += 1
    anon = {}                                             # (file basename, line, col) of an unnamed record -> AST name
    for name in ast:
        m = re.search(r"\((?:unnamed|anonymous) at [^)]*?([^/:)]+):(\d+):(\d+)\)$", name)
        if m:
            anon[(m.group(1), int(m.group(2)), int(m.group(3)))] = name
    res = {}
    rec_loc = None
    for i, l in enumerate(lines):
        rl = re.match(r"Record: \w+ 0x[0-9a-f]+ <([^,>]*?):(\d+):(\d+)", l)
        if rl:
            rec_loc = (os.path.basename(rl.group(1)), int(rl.group(2)), int(rl.group(3)))
        t = re.match(r"\s*LLVMType:%(?:struct|union)\.(\S+) = ", l)
        if not t:
            continue
        ents, j = [], i
        while j < len(lines) and not lines[j].startswith("]>"):
            e = BF_ENTRY.search(lines[j])
            if e:
                ents.append(tuple(int(x) for x in (e.group(1), e.group(2), e.group(4), e.group(5))))
            j += 1
        if not ents:
            continue
        key = t.group(1)
        if re.match(r"anon(\.\d+)?$", key) and rec_loc in anon:
            names, plain = ast[anon[rec_loc]]
            key = "%s@%s:%d:%d" % ((anon[rec_loc].split("::")[0],) + rec_loc)
        else:
            names, plain = ast.get(key, ([], []))
        if len(names) != len(ents):
            raise RuntimeError("%s: record %s: %d bit-field names but %d layout entries" % (rel, t.group(1), len(names), len(ents)))
        bf = {n: e for n, e in zip(names, ents) if not n.startswith("<pad")}
        bf["<unnamed>"] = sorted(e for n, e in zip(names, ents) if n.startswith("<pad"))     # unnamed fields cannot be matched by name: compared as a set
        res[key] = {"bf": bf, "plain": plain}
    return res


# Records of lib/ultralib/include that are NOT flipped (the tool only rewrites src/ and include/): the graphics and audio command overlays of
# gbi.h and abi.h. Game and library code builds these commands with the word macros (`_g->words.w0 = ...`), never through the members;
# `verify` still reports them as long as they differ, and this list says which differences were looked at and accepted.
ACCEPTED_UNFLIPPED = re.compile(r"^(G(dma|tri|line3D|popmtx|segment|setothermode[HL]|perspnorm|setimg|setcombine|setcolor|fillrect|settile|loadtile)|"
                                r"A(adpcm|polef|clearbuff|dmemmove|envelope|envmixer|interleave|loadadpcm|loadbuff|mixer|resample|reverb|savebuff|segment|setbuff|setloop|setvol))$")
COMPARED = [0, 0]      # bit-fields and records compared (a verification that compares nothing must not say "OK")


def verify_file(a, rel):
    flags = ["-D" + d for d in ["_MIPS_SZLONG=32", "NDEBUG", "_FINALROM", "N_MICRO", "F3DEX_GBI_2", "BUILD_VERSION=VERSION_I_P", "LANGUAGE_C", "_LANGUAGE_C",
                                 "VERSION_JP=1", "MIPSEB", "_MIPS_FPSET=16", "_MIPS_ISA=2", "_ABIO32=1", "_MIPS_SIM=_ABIO32", "_MIPS_SZINT=32", "_MIPS_SZPTR=32"]]
    inc = ["include", "src", ".", "lib/ultralib/include", "lib/ultralib/include/PR", "lib/ultralib/include/ido"]
    f0 = flags + ["-I" + os.path.join(a.orig, i) for i in inc] + ["-I" + os.path.join(a.orig, os.path.dirname(rel))]
    f1 = flags + ["-I" + os.path.join(a.tree, i) for i in inc] + ["-I" + os.path.join(a.tree, os.path.dirname(rel))] + ["-malign-double"]
    L0 = layouts("mips-unknown-linux-gnu", a.orig, rel, f0)
    L1 = layouts("i386-linux-musl", a.tree, rel, f1)
    bad = []
    for key, v0 in L0.items():
        if not v0["bf"]:
            continue
        COMPARED[0] += sum(len(v) if isinstance(v, list) else 1 for v in v0["bf"].values())
        COMPARED[1] += 1
        v1 = L1.get(key)
        if v1 is None:
            bad.append("%s %s: record missing in the PC build" % (rel, key))
        elif v0["bf"] != v1["bf"]:
            diff = {n: (v0["bf"].get(n), v1["bf"].get(n)) for n in set(v0["bf"]) | set(v1["bf"]) if v0["bf"].get(n) != v1["bf"].get(n)}
            bad.append("%s %s: bit-field tables differ (console vs PC): %s" % (rel, key, diff))
        elif v0["plain"] != v1["plain"]:
            bad.append("%s %s: record size or member offsets differ" % (rel, key))
    return bad


def cmd_verify(a):
    files = a.files or sorted(os.path.relpath(p, a.tree) for p in source_files(a.tree) if p.endswith(".c") and os.sep + "fragments" + os.sep + "model_data" + os.sep not in p)
    def one(f):
        try:
            return verify_file(a, f)
        except RuntimeError as e:
            return ["%s COULD NOT BE CHECKED: %s" % (f, e)]
    with ThreadPoolExecutor(a.jobs) as ex:
        results = list(ex.map(one, files))
    bad = [b for r in results for b in r]
    bad = [b for b in bad if not (": bit-field tables differ" in b and ACCEPTED_UNFLIPPED.match(b.split(" ")[2].rstrip(":")))]
    global COMPARED
    print("bit-fields compared: %d in %d records" % (COMPARED[0], COMPARED[1]))
    if COMPARED[0] == 0:
        print("NOTHING WAS COMPARED: the check is not valid")
        return 2
    seen = set()
    for b in bad:
        k = b.split(" ", 1)[1]
        if k not in seen:
            seen.add(k)
            print("MISMATCH " + b)
    print("verified %d files: %s" % (len(files), "OK (every bit-field has the console's position)" if not bad else "%d mismatching records" % len(seen)))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    f = sub.add_parser("flip")
    f.add_argument("--tree", required=True)
    v = sub.add_parser("verify")
    v.add_argument("--orig", required=True)
    v.add_argument("--tree", required=True)
    v.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    v.add_argument("files", nargs="*")
    a = ap.parse_args()
    return cmd_flip(a) if a.cmd == "flip" else cmd_verify(a)


if __name__ == "__main__":
    sys.exit(main())
