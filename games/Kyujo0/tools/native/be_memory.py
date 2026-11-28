#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""be_memory.py - makes compiled game code see memory the way the Nintendo 64 did: big-endian.

WHY THIS EXISTS
  The decompiled game was written for a big-endian CPU (MIPS). Its data comes straight from the cartridge as big-endian bytes, and
  the code reads that data through ordinary C types: `*(u32 *)p`, `((u16 *)p)[i]`, unions of a float and four bytes, display lists
  made of 32-bit words, and so on. A little-endian PC reads all of those wrongly. Converting every kind of data by hand would
  need the layout of every asset format, and a missed case would be a silent error.

  This tool removes the whole problem at the source: it rewrites the compiler's intermediate code (LLVM IR) so that EVERY memory
  load or store of a 16, 32 or 64-bit integer, a float, a double or a pointer is byte-reversed. The program then keeps all its
  data in memory in big-endian byte order - exactly the byte image the MIPS program had - while values held in CPU registers
  stay in the PC's normal form. Consequences:
    * data read from the ROM is copied byte-for-byte and is correct as it is, whatever its type;
    * byte accesses (`u8 *`) and mixed accesses (unions, casts) behave as on the console;
    * code that interprets memory by hand (the renderer reading display lists, the audio code reading command lists) reads it
      with an explicit big-endian read, as every N64 emulator does.

WHAT IT DOES, IN FOUR RULES  (the input is clang's UNOPTIMISED IR: `-Xclang -disable-llvm-passes -fno-discard-value-names`)
  1. load/store of i16, i32, i64, float, double, ptr (pointers are 32 bits: i386)  ->  the same access of an integer of that size,
     with `llvm.bswap` applied to the value. Constants being stored are reversed here, at build time.
     i8 and i1 accesses are not touched. Anything else that touches memory by value (long double, vectors, aggregates, atomics,
     unknown `llvm.*` intrinsics, inline assembly) is REFUSED with an error rather than guessed at.
     Copies by `llvm.memcpy`/`memmove`/`memset` move bytes and need no change.
  2. Initialised global data is written by the compiler in little-endian form. It cannot be reversed at build time because
     pointers inside it are only known to the linker. So each object file gets a small function that reverses every multi-byte
     scalar of its initialised globals ONCE when the program starts (host_swap_game_data() in src/platform/host_be.c runs
     them). Globals that are constant are made writable for this reason; all-zero globals are left alone (they stay in .bss).
  3. Variable-argument functions: the arguments are pushed by the CALLER in the machine's own form and are read by `va_arg`
     through the pointer clang names `argp.cur`. That one kind of load must stay native. Everything else about `va_list` is
     consistent as it is, except that the cursor written by `va_start` is reversed once after the call so that the ordinary
     (reversed) cursor loads and stores that follow agree with it.
  4. C bit-fields are laid out from the LEAST significant bit on a PC but from the MOST significant bit on MIPS, so a reversed
     load cannot make them agree. Any bit-field access (`%bf.*` values in the IR) is REFUSED unless the source file is listed
     as a known case; such files then print a warning. In a tree whose bit-field declarations were reversed per storage unit
     (tools/native/bitfield_flip.py, proven against clang's console layout by its `verify`) the allow set is {"*"}: the unit's
     value is the console's (the load is reversed) and the fields sit at the console's bit positions, so the access is correct.

  5. (only when asked for with preempt=True, which compile_decomp.py does for the decomp's own sources, never for this port's
     hardware model) Scheduling points: before every branch that goes BACK to an earlier block of the same function (the end of
     each loop iteration) the code checks a flag that is set while a device event is waiting (`host_preempt_flag`, set by
     host_event_post) and, if set, calls HostPreemptPoll() (src/ultra/os_sched.c), which delivers the event as the console's
     interrupt would be delivered. Without this, a loop that waits for another thread to change a variable and never calls into the
     operating system (the game has such loops, e.g. Audio_WaitForIdle) would run forever, because the console's timer and audio
     interrupts could never reach the other threads. The check is a volatile read of a host-order int plus a branch, so it is cheap.

  6. (always) Missing `return`: the decomp has non-void functions that run off their end ("non-void function does not return a value",
     35 places, clang tag -Wreturn-type). On the console the caller then simply sees whatever the function last left in register v0,
     so some of them are used that way. In clang's C output the result of such a path is an undefined value, which the optimiser
     may turn into anything. Every non-void function therefore starts with a store of zero into its return slot (`%retval`), so a
     path without a `return` yields 0, the same on every run. A function that always returns explicitly is not changed (the
     optimiser drops the dead store). Functions whose callers rely on a better value than 0 are fixed by a port patch instead.

  7. (always) Stack slots of small character arrays are rounded up to a whole 4 bytes. The console's compiler gave every local array a
     whole number of 4-byte words, so code that writes one byte more than the declared length (the usual case is a text buffer
     declared `s8 buf[2]` that receives "10" and its terminating zero) stayed inside the array's own slot. clang places a
     `[2 x i8]` in exactly 2 bytes, and the third byte lands on the neighbouring variable. In this port that neighbour was a pointer
     stored in big-endian order, so the zero byte cleared its most significant byte: the stat-box level text of the battle screen
     ran off into random memory and drew garbage ("10 ~~~ OK"). The rounding gives the array back the room it had on the console.
     It changes nothing for code that stays inside the declared length, and `sizeof` is not affected (clang has already folded it).

  8. (only with a console map, see consolemap.py: the Japanese original) The console's memory. The program keeps the console's RAM as one native block
     (`gMainImage`, 4 MB); a variable the decomp names by its console address is replaced by its place in it (`getelementptr (i8, ptr @gMainImage,
     i32 offset)`) and its C definition is dropped (the ROM's bytes are the initial value; an IDO layout is not reproducible with clang). Wherever an
     address is DATA (in game memory, in an integer, in a display list) it stays in console form; the conversions integer->pointer and
     pointer->integer, including the one in a pointer load and a pointer store, call HostI2P / HostP2I (src/platform/host_be.c), which translate
     to and from the native address in the block, and pass every other value through unchanged. A symbol in code-overlay space (0x81000000 and up:
     where the console LINKED an overlay) becomes `inttoptr (i32 link to ptr)`, which HostI2P resolves through the game's own table of loaded overlays.
     `ptrtoint` / `inttoptr` constant expressions inside an instruction are hoisted into such calls; in a global initialiser they cannot be (counted in
     stats["unhoisted_casts"]).

WHAT IS NOT COVERED (stated so nobody assumes otherwise)
  * Only 32-bit-pointer targets (i386). A 64-bit build needs a pointer-compression design first; this tool refuses it.
  * Memory touched by the C library or the host (printf's output buffer, file I/O) is not reversed; host code must receive plain
    byte buffers, or use explicit big-endian reads for game structures. See platform.h.
  * The debugger shows reversed values for multi-byte variables (the bytes in memory are big-endian).

Standard library only. Called from compile_decomp.py; can also be run by hand:   be_memory.py in.ll -o out.ll
"""
import argparse
import os
import re
import struct
import sys


class BeError(Exception):
    """The input contains something this tool refuses to translate (the message says what and where)."""


# --------------------------------------------------------------------------------------------------------------------------------
# Small text helpers
# --------------------------------------------------------------------------------------------------------------------------------

_OPEN, _CLOSE = "([{<", ")]}>"


def split_top(s, sep=","):
    """Splits `s` at `sep` characters that are not inside (), [], {}, <> or double quotes. LLVM IR operands can contain commas
    inside constant expressions such as `getelementptr inbounds ([8 x i32], ptr @t, i32 0, i32 1)`."""
    parts, depth, start, i, in_q = [], 0, 0, 0, False
    while i < len(s):
        c = s[i]
        if in_q:
            if c == "\\":
                i += 1
            elif c == '"':
                in_q = False
        elif c == '"':
            in_q = True
        elif c in _OPEN:
            depth += 1
        elif c in _CLOSE:
            depth -= 1
        elif c == sep and depth == 0:
            parts.append(s[start:i])
            start = i + 1
        i += 1
    parts.append(s[start:])
    return parts


def to_signed(v, bits):
    """LLVM prints integer constants as signed decimals; mask first, then fold into the signed range."""
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def bswap_int(v, bits):
    return int.from_bytes((v & ((1 << bits) - 1)).to_bytes(bits // 8, "big"), "little")


def float_bits(token, kind):
    """Bit pattern (unsigned) of an LLVM float/double constant written as `token`.
       LLVM writes a constant either in decimal (`1.500000e+00`, only when that reads back exactly) or as the 16 hex digits of
       the value widened to double (`0x3FF8000000000000`), also for `float`."""
    tok = token.strip()
    if tok.startswith("0x"):
        if tok[2:3] in "HKLM" or len(tok) != 18:
            raise BeError("unsupported floating constant form %r (half/x87/fp128?)" % token)
        d_bits = int(tok[2:], 16)
        if kind == "double":
            return d_bits
        sign, exp, mant = d_bits >> 63, (d_bits >> 52) & 0x7FF, d_bits & ((1 << 52) - 1)
        if exp == 0x7FF:                                  # infinity / NaN: keep the top payload bits
            return (sign << 31) | (0xFF << 23) | (mant >> 29)
        (v,) = struct.unpack("<d", d_bits.to_bytes(8, "little"))
        return int.from_bytes(struct.pack("<f", v), "little")
    try:
        v = float(tok)
    except ValueError:
        raise BeError("cannot read floating constant %r" % token)
    return int.from_bytes(struct.pack("<d" if kind == "double" else "<f", v), "little")


# --------------------------------------------------------------------------------------------------------------------------------
# Types (needed only to find the multi-byte scalars inside initialised globals)
# --------------------------------------------------------------------------------------------------------------------------------
# A type is a tuple: ("int", bits) ("float",) ("double",) ("ptr",) ("other", text) ("named", name)
#                    ("array", count, elem) ("struct", [elems])      (every tuple also carries its source text as last item)

_NAME = r'(?:%[\w.$-]+|%"[^"]*")'


def parse_type(s, i=0):
    """Parses one LLVM type starting at s[i]; returns (type, next index)."""
    while s[i] == " ":
        i += 1
    start = i
    c = s[i]
    if c == "[":                                           # [N x T]
        m = re.compile(r"\[\s*(\d+)\s+x\s+").match(s, i)
        if not m:
            raise BeError("cannot parse array type at %r" % s[i:i + 40])
        elem, j = parse_type(s, m.end())
        while s[j] == " ":
            j += 1
        if s[j] != "]":
            raise BeError("cannot parse array type at %r" % s[i:i + 40])
        return ("array", int(m.group(1)), elem, s[start:j + 1]), j + 1
    if c == "{" or s.startswith("<{", i):                  # { T, T }   or packed   <{ T, T }>
        packed = c == "<"
        j = i + (2 if packed else 1)
        elems = []
        while True:
            while s[j] == " ":
                j += 1
            if s[j] == "}":
                j += 1
                break
            t, j = parse_type(s, j)
            elems.append(t)
            while s[j] == " ":
                j += 1
            if s[j] == ",":
                j += 1
        if packed:
            if s[j] != ">":
                raise BeError("cannot parse packed struct at %r" % s[i:i + 40])
            j += 1
        return ("struct", elems, s[start:j]), j
    if c == "<":                                           # vector <N x T>
        m = re.compile(r"<[^>]*>").match(s, i)
        return ("other", m.group(0), m.group(0)), m.end()
    m = re.compile(_NAME).match(s, i)
    if m:
        return ("named", m.group(0), m.group(0)), m.end()
    m = re.compile(r"i(\d+)|float|double|ptr|half|bfloat|fp128|x86_fp80|ppc_fp128|void|label|metadata|opaque").match(s, i)
    if not m:
        raise BeError("cannot parse type at %r" % s[i:i + 40])
    w = m.group(0)
    if w.startswith("i"):
        return ("int", int(w[1:]), w), m.end()
    if w in ("float", "double", "ptr"):
        return (w, w), m.end()
    return ("other", w, w), m.end()


def type_text(t):
    return t[-1]


class Types:
    """The module's `%name = type ...` definitions, so `%struct.S` can be looked into."""

    def __init__(self, lines):
        self.defs = {}
        rx = re.compile(r"^(" + _NAME + r") = type (.*)$")
        for ln in lines:
            m = rx.match(ln)
            if m and m.group(2).strip() != "opaque":
                self.defs[m.group(1)], _ = parse_type(m.group(2))
        self._memo = {}

    def resolve(self, t):
        while t[0] == "named":
            if t[1] not in self.defs:
                return ("other", "opaque", "opaque")
            t = self.defs[t[1]]
        return t

    def leaf_bits(self, t):
        """Size in bits of a scalar that has to be reversed (16/32/64), 0 for single bytes, None for aggregates."""
        t = self.resolve(t)
        if t[0] == "int":
            if t[1] in (1, 8):
                return 0
            if t[1] in (16, 32, 64):
                return t[1]
            raise BeError("integer type %s in initialised data is not supported" % t[2])
        if t[0] == "float":
            return 32
        if t[0] in ("double",):
            return 64
        if t[0] == "ptr":
            return 32
        if t[0] == "other":
            raise BeError("type %s in initialised data is not supported" % t[1])
        return None

    def has_leaves(self, t):
        key = type_text(t)              # not id(t): ids of short-lived tuples are reused
        if key in self._memo:
            return self._memo[key]
        self._memo[key] = False                     # recursion guard (types cannot contain themselves by value anyway)
        r = self.resolve(t)
        b = self.leaf_bits(r)
        if b is not None:
            res = b > 0
        elif r[0] == "array":
            res = r[1] > 0 and self.has_leaves(r[2])
        else:
            res = any(self.has_leaves(e) for e in r[1])
        self._memo[key] = res
        return res


# --------------------------------------------------------------------------------------------------------------------------------
# Start-up function that reverses initialised data (rule 2)
# --------------------------------------------------------------------------------------------------------------------------------

class FixEmitter:
    """Writes the body of `@__be_fix`: for every swappable global, loops over its arrays and reverses each multi-byte scalar in place."""

    UNROLL = 4                                       # arrays up to this many elements are written out, longer ones become loops

    def __init__(self, types):
        self.types = types
        self.lines = []
        self.n = 0
        self.block = "entry"

    def name(self, hint):
        self.n += 1
        return "%%fix.%s.%d" % (hint, self.n)

    def label(self, hint):
        self.n += 1
        return "fix.%s.%d" % (hint, self.n)

    def start(self, label):
        self.lines.append(label + ":")
        self.block = label

    def swap_at(self, ptr, bits):
        a, b = self.name("v"), self.name("s")
        self.lines.append("  %s = load i%d, ptr %s, align 1" % (a, bits, ptr))
        self.lines.append("  %s = call i%d @llvm.bswap.i%d(i%d %s)" % (b, bits, bits, bits, a))
        self.lines.append("  store i%d %s, ptr %s, align 1" % (bits, b, ptr))

    def walk(self, t, ptr):
        """Emits code that reverses all scalars of type `t` stored at `ptr`."""
        if not self.types.has_leaves(t):
            return
        r = self.types.resolve(t)
        bits = self.types.leaf_bits(r)
        if bits:
            self.swap_at(ptr, bits)
        elif r[0] == "struct":
            for idx, e in enumerate(r[1]):
                if self.types.has_leaves(e):
                    p = self.name("p")
                    self.lines.append("  %s = getelementptr inbounds %s, ptr %s, i32 0, i32 %d" % (p, type_text(t), ptr, idx))
                    self.walk(e, p)
        elif r[0] == "array":
            n, elem = r[1], r[2]
            if n <= self.UNROLL:
                for i in range(n):
                    p = self.name("p")
                    self.lines.append("  %s = getelementptr inbounds %s, ptr %s, i32 0, i32 %d" % (p, type_text(t), ptr, i))
                    self.walk(elem, p)
            else:
                head, body, done = self.label("head"), self.label("body"), self.label("done")
                before = self.block
                i, nxt, cond, p = self.name("i"), self.name("n"), self.name("c"), self.name("p")
                self.lines.append("  br label %%%s" % head)
                self.start(head)
                self.lines.append("  %s = phi i32 [ 0, %%%s ], [ %s, %%%s ]" % (i, before, nxt, "LATCH"))
                latch_phi_index = len(self.lines) - 1
                self.lines.append("  %s = icmp ult i32 %s, %d" % (cond, i, n))
                self.lines.append("  br i1 %s, label %%%s, label %%%s" % (cond, body, done))
                self.start(body)
                self.lines.append("  %s = getelementptr inbounds %s, ptr %s, i32 0, i32 %s" % (p, type_text(t), ptr, i))
                self.walk(elem, p)
                latch = self.block                     # the block the (possibly nested) body ended in
                self.lines.append("  %s = add nuw i32 %s, 1" % (nxt, i))
                self.lines.append("  br label %%%s" % head)
                self.lines[latch_phi_index] = self.lines[latch_phi_index].replace("%LATCH", "%" + latch)
                self.start(done)

    def finish(self):
        return ["define internal void @__be_fix() noinline nounwind {", "entry:"] + self.lines + ["  ret void", "}"]


_GLOBAL_RE = re.compile(r"^(@(?:[\w.$-]+|\"[^\"]*\")) = (?P<attrs>[^=]*?)\b(?P<kind>global|constant)\b (?P<rest>.*)$")
_ZERO_INIT = re.compile(r"^(zeroinitializer|undef|poison|null|false|0|-?0\.0+e\+00)$")


def process_global(line, types, fix):
    """If `line` defines an initialised global with multi-byte scalars: records its fix-up code and returns the line made writable.
       Otherwise returns it unchanged."""
    m = _GLOBAL_RE.match(line)
    if not m or "external " in m.group("attrs") or line.startswith("@llvm."):
        return line
    gtype, j = parse_type(m.group("rest"))
    tail = m.group("rest")[j:]
    init = split_top(tail)[0].strip()
    if _ZERO_INIT.match(init):
        return line                                           # all zero: nothing to reverse, and it can stay in .bss
    if not types.has_leaves(gtype):
        return line                                           # only bytes (strings, byte tables)
    if re.search(r"\b(weak|linkonce|linkonce_odr|weak_odr|common|extern_weak)\b", m.group("attrs")):
        raise BeError("initialised global with weak/common linkage cannot be reversed once: " + line[:100])
    if re.search(r'\bsection "', tail) or re.search(r'\bthread_local\b', m.group("attrs")):
        raise BeError("global with an explicit section or thread-local storage is not supported: " + line[:100])
    name = m.group(1)
    fix.walk(gtype, name)
    if m.group("kind") == "constant":                         # the start-up function writes to it, so it cannot live in read-only memory
        start = m.start("kind")
        line = line[:start] + "global" + line[m.end("kind"):]
    return line


def fragment_section_names(index, windows):
    """(data section, zero-filled section) of code overlay number `index` (see assign_fragment_section).
       ELF: one output section each, named like a C identifier so that the linker provides __start_<name>/__stop_<name>.
       COFF: the PE format allows only 96 sections, so all overlays share two output sections (`.fdat` and `.fzer`) and the part after
       `$` keeps one overlay's pieces together and in order: `<n>a` (begin marker, defined by the generated fragment_data.c), `<n>m`
       (the variables), `<n>z` (end marker). The linker sorts the part after `$` alphabetically (the same mechanism as `.befix`)."""
    if windows:
        return ".fdat$%02dm" % index, ".fzer$%02dm" % index
    return "fd%02d" % index, "fz%02d" % index


def assign_fragment_section(line, index, windows):
    """Puts a defined, writable global variable of a code overlay's source file into the overlay's own section, so that the program can
    restore the overlay's variables to their start-up state whenever the game loads the overlay again (host_fragment.c).
    Why: on the console every load of an overlay copies its data from the ROM and clears its zero-filled part, so the overlay starts from
    scratch each time. Natively the overlay is part of the program and its variables are ordinary statics; without this a second visit
    to a screen starts from the state the first visit left behind (found by backing out of the GB Tower and getting a black Area Select).
    Variables with initial values go to the first section (their start-up values are saved after the big-endian reversal has run),
    zero-initialised ones to the second (restored by clearing). Constants, declarations, thread-locals and variables that already have
    a section are left alone."""
    m = _GLOBAL_RE.match(line)
    if not m or line.startswith("@llvm.") or line.startswith("@__be_"):
        return line
    attrs = m.group("attrs")
    if "external " in attrs or "extern_weak" in attrs or m.group("kind") != "global" or re.search(r"\bthread_local\b", attrs):
        return line
    gtype, j = parse_type(m.group("rest"))
    tail = m.group("rest")[j:]
    parts = split_top(tail)
    if re.search(r'\bsection "', tail) or re.search(r"\b(weak|linkonce|linkonce_odr|weak_odr|common)\b", attrs):
        return line
    data_sec, zero_sec = fragment_section_names(index, windows)
    sec = zero_sec if _ZERO_INIT.match(parts[0].strip()) else data_sec
    new_tail = parts[0] + ', section "%s"' % sec + "".join("," + p for p in parts[1:])
    return line[:m.start("rest")] + m.group("rest")[:j] + new_tail


_CONSOLE_ADDR = re.compile(r'^@"?(?:[\w$-]*\.)?D_([0-9A-Fa-f]{8})\b')
_GLOBAL_NAME = re.compile(r'^@"?([^"\s=]+)"?\s*=')


def console_address(line, symbol_addresses=None):
    """The address the console linked a variable at, or None when it is not known.
    Known from the name when the decomp calls the variable `D_<address>` (or a function-local static `<function>.D_<address>`), and
    otherwise from `symbol_addresses` ({name: address}, the decomp's documented symbols), looked up by the whole name and by the part after
    the last dot (a function-local static `osGbSetNextBuffer.hdwrBugFlag` is documented as `hdwrBugFlag`)."""
    m = _CONSOLE_ADDR.match(line)
    if m:
        return int(m.group(1), 16)
    m = _GLOBAL_NAME.match(line)
    if m and symbol_addresses:
        name = m.group(1)
        for candidate in (name, name.rsplit(".", 1)[-1]):
            if candidate in symbol_addresses:
                return symbol_addresses[candidate]
    return None


def order_fragment_globals(out, indices, symbol_addresses=None):
    """Puts the variables of one code overlay in the order of their console addresses.
    Why: a DMA or a memcpy into a variable may legitimately run past the variable's declared size into the next one: the decomp declares
    `D_86B0EBE8[0xA60]` and `D_86B0F648[0x180]` one after the other, and the game loads 0xBC0 bytes (both) into the first. Clang emits file-level
    statics in the order of their FIRST USE, not of declaration, so natively the next variable in memory was an unrelated one and the load
    overwrote it (the pointer of the Completion scene's model tree: crash in Completion_InitCamera). With the console's order the overrun
    lands on the variable that the console had there.
    `indices` are the positions in `out` of the overlay's variable definitions that went into an overlay section. Each section keeps its own
    order. A variable whose address is not known (see console_address) takes the place of the nearest known variable before it in clang's
    order: it stays right behind that one. (Putting such variables first, as an earlier version did, moved the audio state of the Game Boy
    emulator away from its neighbours and corrupted it: the Game Boy Tower crashed in func_81209374.) The sort is stable."""
    by_section = {}
    for i in indices:
        m = re.search(r'section "([^"]+)"', out[i])
        by_section.setdefault(m.group(1) if m else "", []).append(i)
    for positions in by_section.values():
        keyed = []
        key = -1                                   # before everything, for unknown variables that come before the first known one
        for i in positions:
            addr = console_address(out[i], symbol_addresses)
            if addr is not None:
                key = addr
            keyed.append((key, out[i]))
        keyed.sort(key=lambda kv: kv[0])
        for i, (_, ln) in zip(positions, keyed):
            out[i] = ln


# --------------------------------------------------------------------------------------------------------------------------------
# Function bodies (rules 1, 3, 4)
# --------------------------------------------------------------------------------------------------------------------------------

# Intrinsics that are known not to read or write multi-byte values through memory in a way that matters.
_OK_INTRINSICS = ("lifetime.", "memcpy.", "memmove.", "memset.", "va_start", "va_end", "va_copy", "bswap.", "fabs.", "sqrt.",
                  "floor.", "ceil.", "trunc.", "round.", "rint.", "nearbyint.", "copysign.", "minnum.", "maxnum.", "fma.",
                  "fmuladd.", "ctlz.", "cttz.", "ctpop.", "abs.", "smax.", "smin.", "umax.", "umin.", "expect.", "assume",
                  "trap", "ubsantrap", "debugtrap", "objectsize.", "is.constant.", "stacksave", "stackrestore", "sadd.with.overflow.",
                  "uadd.with.overflow.", "ssub.with.overflow.", "usub.with.overflow.", "smul.with.overflow.",
                  "umul.with.overflow.", "donothing", "bitreverse.", "fshl.", "fshr.", "prefetch.", "ptrmask.")
_BAD_WORDS = re.compile(r"\b(atomicrmw|cmpxchg|va_arg|fence)\b|\bcall\b[^;]*\basm\b")
_INT_SCALARS = {"i16": 16, "i32": 32, "i64": 64}
# Indirect calls. The game calls code through pointers that, on the console, may point into an overlay ("fragment") loaded into the
# memory pool; natively that code is linked into the program and the pool holds only a dead copy. So the target of every indirect call
# goes through this function (defined on the game side, src/game_asm/fragment_native.c), which returns the pointer unchanged unless it
# points into a loaded fragment, in which case it returns the native function that stands for it.
CALL_HOOK = "HostResolveCallTarget"
# `call <return type> [<function type>] %callee(args)`: the callee is a local value directly followed by "(". Direct calls name a
# global (@f) and inline assembly was refused earlier, so any %name( in a call line is the callee (a type such as %struct.S is
# followed by a space or a comma, never directly by "(").
_INDIRECT_CALL = re.compile(r"\bcall\b[^@]*?\s(%[\w.$\-]+)\(")
_NATIVE_LOAD_PTR = re.compile(r"^%argp\.cur")               # clang's name for the pointer that va_arg reads an argument through


# --------------------------------------------------------------------------------------------------------------------------------
# Rule 8: the console's memory (needs a consolemap.ConsoleMap)
# --------------------------------------------------------------------------------------------------------------------------------

I2P_HOOK, P2I_HOOK = "HostI2P", "HostP2I"
_VAR_LINE = re.compile(r'^@(?:"([^"]+)"|([\w.$-]+)) = (.*)$')
IMAGE_SYMBOL = "gMainImage"


def _signed32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


def apply_console_map(lines, cmap, stats, link_runtime):
    """Rule 8, first half. Removes the definitions (and external declarations) of every global variable that has a console address, and replaces
    every use of it:
      * an address in the console's RAM (0x80000000 .. 0x803FFFFF): its place in the RAM block, `getelementptr (i8, ptr @gMainImage, i32 offset)`;
      * an address in code-overlay space (0x81000000 and up: where the console LINKED an overlay): as a pointer `inttoptr (i32 address to ptr)`, which the
        translation below turns into a lookup of where the game's loader put the overlay; as an integer the link address itself, except for an address in the
        overlay's OWN slots (`link_runtime`, a set of 0xFFF00000-masked bases), where the console had relocated the reference and the integer is the
        address the overlay runs at (a reference to ANOTHER overlay is not relocated: the loader's tables only point into the fragment itself).
      * any other address (a ROM offset, hardware): the constant itself, as an integer or as a pointer that the translation passes through.
    Returns the new list of lines."""
    subst = {}                                            # name -> address
    for ln in lines:
        if not ln.startswith("@") or ln.startswith("@llvm."):
            continue
        m = _VAR_LINE.match(ln)
        if not m:
            continue
        name, rest = m.group(1) or m.group(2), m.group(3)
        if re.match(r"(?:\w+ )*alias\b", rest) or " alias " in rest[:40]:
            continue
        addr = cmap.address_of(name)
        if addr is not None and not (cmap.is_link(addr) and not cmap.in_overlay(addr)):
            subst[name] = addr                            # RAM, an address inside an overlay, or any other absolute address (a ROM offset such as D_00B98000)
    if not subst:
        return lines
    names = sorted(subst, key=len, reverse=True)
    alt = "|".join(re.escape(n) for n in names)
    var_decl = re.compile(r'^@(?:"(%s)"|(%s)) = ' % (alt, alt))
    use_int = re.compile(r'ptrtoint \(ptr @(?:"(%s)"|(%s)) to i32\)' % (alt, alt))
    use_ptr = re.compile(r'@(?:"(%s)"|(%s))(?![\w.$-])' % (alt, alt))
    used_image = [False]

    def int_repl(m):
        addr = subst[m.group(1) or m.group(2)]
        if cmap.is_link(addr) and (addr & 0xFFF00000) in link_runtime:
            return "ptrtoint (ptr inttoptr (i32 %d to ptr) to i32)" % _signed32(addr)
        return str(_signed32(addr))

    def ptr_repl(m):
        addr = subst[m.group(1) or m.group(2)]
        off = cmap.locate(addr)
        if off is None:
            return "inttoptr (i32 %d to ptr)" % _signed32(addr)
        used_image[0] = True
        return "getelementptr (i8, ptr @%s, i32 %d)" % (IMAGE_SYMBOL, off)

    out = []
    dropped = 0
    for ln in lines:
        if ln.startswith("@") and var_decl.match(ln):
            dropped += 1
            continue
        if "@" in ln:
            ln = use_int.sub(int_repl, ln)
            ln = use_ptr.sub(ptr_repl, ln)
        out.append(ln)
    stats["window_symbols"] = stats.get("window_symbols", 0) + len(subst)
    stats["window_definitions_dropped"] = stats.get("window_definitions_dropped", 0) + dropped
    if used_image[0]:
        out.append("@%s = external global i8" % IMAGE_SYMBOL)
    return out


def _matching_paren(s, i):
    """Index of the ')' that closes the '(' at s[i]."""
    depth = 0
    in_q = False
    for j in range(i, len(s)):
        c = s[j]
        if in_q:
            if c == '"':
                in_q = False
            continue
        if c == '"':
            in_q = True
        elif c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return j
    return -1


_CONST_CAST = re.compile(r"\b(inttoptr|ptrtoint) \(")



# --------------------------------------------------------------------------------------------------------------------------------
# Rule 9 (with rule 8): a function that is declared in one file with other parameter or return types than it is defined with
# --------------------------------------------------------------------------------------------------------------------------------
# The decomp's machine-generated files declare functions as returning/taking `s32` (or leave the parameters out) where the definition has a pointer
# (`s32 func_8000234C(...)` for `void *MainPool_AllocWithFunc(...)`). The console's compiler did not care: a pointer is an integer. Here a pointer into
# the console RAM block is a native address while the same address held in game memory is in console form, so a native pointer that is received as an
# integer is not what the program expects (`record - gSaveBuffer` mixes a console address and a native one). A call is therefore made with the
# DEFINITION's types, and the value is converted at the call: HostI2P for an integer that becomes a pointer, HostP2I for a pointer that becomes an integer.

_SIG_TYPE = re.compile(r"^(?:ptr|void|float|double|i\d+)$")
_SIG_SKIP_ATTRS = ("byval", "sret", "inalloca", "byref", "preallocated")


def _first_type(text):
    for tok in text.split():
        if _SIG_TYPE.match(tok):
            return tok
        if tok.startswith(_SIG_SKIP_ATTRS):
            return "x"
    return "x"


def _filler(ty):
    """An instruction that gives a zero of type `ty` (what a caller reads when the definition returns nothing)."""
    if ty == "ptr":
        return "getelementptr i8, ptr null, i32 0"
    if ty in ("float", "double"):
        return "fadd %s 0.0, 0.0" % ty
    return "add %s 0, 0" % ty


def parse_header(line):
    """(name, return type, [parameter types], varargs) of a `define`/`declare` line; None when it has a form that is not understood. A parameter that
    is not a plain scalar (a structure passed by value) has the type "x" and is never converted."""
    m = re.match(r'^(?:define|declare)\s+(.*?)@("[^"]*"|[\w.$-]+)\(', line)
    if not m:
        return None
    ret = _first_type(m.group(1))
    op = m.end() - 1
    close = _matching_paren(line, op)
    if close < 0:
        return None
    inner = line[op + 1:close].strip()
    params, varargs = [], False
    if inner:
        for part in split_top(inner):
            part = part.strip()
            if part == "...":
                varargs = True
            else:
                params.append(_first_type(part))
    return m.group(2).strip('"'), ret, params, varargs


def define_params(line):
    """[(type, value)] of the parameters of a `define` line (value: the `%name` an instruction can use); [] when not understood."""
    m = re.match(r'^define\s+(.*?)@("[^"]*"|[\w.$-]+)\(', line)
    if not m:
        return []
    op = m.end() - 1
    close = _matching_paren(line, op)
    if close < 0 or not line[op + 1:close].strip():
        return []
    res = []
    for part in split_top(line[op + 1:close]):
        part = part.strip()
        mm = re.search(r'(%[^\s,]+)\s*$', part)
        res.append((_first_type(part), mm.group(1) if mm else None))
    return res


def collect_signatures(text):
    """{function name: [return type, [parameter types]]} of the externally visible functions DEFINED in a module of IR text."""
    sigs = {}
    for ln in text.split("\n"):
        if ln.startswith("define ") and " internal " not in ln[:40] and " private " not in ln[:40]:
            h = parse_header(ln)
            if h:                                                              # a variadic function: its fixed parameters, then "..." (never "filled in")
                sigs[h[0]] = [h[1], h[2] + (["..."] if h[3] else [])]
                sm = re.search(r"\(\s*ptr\b[^,)]*?\bsret\((%[\w.$-]+|\"[^\"]*\")\)", ln[ln.find("@"):])
                if sm:                                                         # returns a structure through a hidden first argument (i386: the callee pops it)
                    sigs[h[0]].append(sm.group(1))
    return sigs


_SCALARS = ("ptr", "i32", "i16", "i8", "i64", "float", "double")
_CALL_LINE = re.compile(r"^(?:(%[^\s=]+) = )?(?:tail |musttail |notail )?call\s+(.*?)@(\"[^\"]*\"|[\w.$-]+)\(")


class FuncRewriter:
    def __init__(self, fname, source_name, allow_bitfields, stats, windows=False, sigdb=None, defined=()):
        self.fname, self.source, self.allow_bf, self.stats = fname, source_name, allow_bitfields, stats
        self.sigdb, self.defined = sigdb or {}, defined          # rule 9: signatures of the functions defined elsewhere; the functions this module defines
        self.windows = windows                    # rule 8 active
        self.params = []                          # [(type, %value)] of the function being rewritten (rule 9: arguments the caller leaves out)
        self.n = 0

    def tmp(self):
        self.n += 1
        return "%%be.%d" % self.n

    def err(self, msg, line):
        raise BeError("%s: in function %s: %s\n    %s" % (self.source, self.fname, msg, line.strip()[:200]))

    # --- rule 5: scheduling points before backward branches ---------------------------------------------------------------------
    _LABEL = re.compile(r'^([\w.$-]+|"[^"]+"):')
    _BR = re.compile(r"^\s*br\s")
    _TARGET = re.compile(r"label %([\w.$-]+|\"[^\"]+\")")
    _PHI = re.compile(r"^\s*%[^\s=]+ = phi ")

    def process_function(self, lines, preempt):
        """`lines`: the body of one function (the lines after `define` up to, not including, the closing brace).
           Returns the rewritten lines (rules 1, 3, 4 per instruction, then rule 5 if `preempt`)."""
        out = []
        for ln in lines:
            if ln.startswith("  ") or ln.startswith("\t"):
                out.extend(self.rewrite(ln))
            else:
                out.append(ln)
        self.pad_char_arrays(out)                                # rule 7
        self.zero_return_slot(out)                               # rule 6
        if not preempt:
            return out
        order, cur = {}, "entry"
        for ln in out:                                           # block order as printed; the first block is clang's `entry`
            m = self._LABEL.match(ln)
            if m:
                order[m.group(1)] = len(order)
        order.setdefault("entry", -1)
        res, splits = [], {}                                     # splits: successor block -> [(old label, new label)]
        cur = "entry"
        for ln in out:
            m = self._LABEL.match(ln)
            if m:
                cur = m.group(1)
            elif self._BR.match(ln):
                targets = self._TARGET.findall(ln)
                if any(order.get(t, 1 << 30) <= order.get(cur, -1) for t in targets):
                    self.stats["preempt"] += 1
                    k = self.stats["preempt"]
                    new = "be.cont.%d" % k
                    res += ["  %%be.pf.%d = load volatile i32, ptr @host_preempt_flag, align 4" % k,
                            "  %%be.pc.%d = icmp ne i32 %%be.pf.%d, 0" % (k, k),
                            "  br i1 %%be.pc.%d, label %%be.poll.%d, label %%%s" % (k, k, new),
                            "be.poll.%d:" % k,
                            "  call void @HostPreemptPoll()",
                            "  br label %%%s" % new,
                            "%s:" % new]
                    for t in set(targets):
                        splits.setdefault(t, []).append((cur, new))
            res.append(ln)
        if splits:                                               # phi nodes name the predecessor block: it is now the new block
            cur = "entry"
            for i, ln in enumerate(res):
                m = self._LABEL.match(ln)
                if m:
                    cur = m.group(1)
                elif cur in splits and self._PHI.match(ln):
                    for old, new in splits[cur]:
                        ln = re.sub(r"(,\s*)%" + re.escape(old) + r"(\s*\])", r"\1%" + new + r"\2", ln)
                    res[i] = ln
        return res

    _SMALL_ARRAY = re.compile(r"^(\s*%[\w.]+ = alloca )\[(\d+) x i8\](.*)$")

    def pad_char_arrays(self, out):
        """Rule 7: rounds the size of each local `[N x i8]` stack slot up to a multiple of 4. Only the leading allocas are looked at
           (clang puts all of a function's allocas at its very start)."""
        for i, ln in enumerate(out):
            if self._LABEL.match(ln):                            # clang prints the `entry:` label before the allocas
                continue
            if not self._ALLOCA.match(ln):
                return
            m = self._SMALL_ARRAY.match(ln)
            if m:
                n = int(m.group(2))
                if n % 4:
                    out[i] = "%s[%d x i8]%s" % (m.group(1), (n + 3) // 4 * 4, m.group(3))
                    self.stats["padded_arrays"] += 1

    _RETVAL = re.compile(r"^\s*%retval = alloca (.+), align (\d+)\s*$")
    _ALLOCA = re.compile(r"^\s*%[\w.]+ = alloca ")

    def zero_return_slot(self, out):
        """Rule 6: puts `store <type> zeroinitializer, ptr %retval` after the leading allocas of a function that has a return slot.
           (Zero is the same bit pattern in either byte order, so it needs no reversal.) Only the first, `entry`, block is looked at:
           clang puts all of a function's allocas at its very start."""
        for i, ln in enumerate(out):
            if self._LABEL.match(ln):                            # clang prints the `entry:` label before the allocas
                continue
            m = self._RETVAL.match(ln)
            if m:
                j = i
                while j + 1 < len(out) and self._ALLOCA.match(out[j + 1]):
                    j += 1
                out.insert(j + 1, "  store %s zeroinitializer, ptr %%retval, align %s" % (m.group(1), m.group(2)))
                self.stats["retzero"] += 1
                return
            if not self._ALLOCA.match(ln):                       # past the leading allocas: this function has no return slot
                return

    # --- helpers that emit the instructions for one swapped access --------------------------------------------------------------
    def swap_value(self, out, ty, val):
        """Appends instructions that produce the byte-reversed integer form of `val` (of IR type `ty`); returns (name or literal, int type)."""
        if ty in _INT_SCALARS:
            bits = _INT_SCALARS[ty]
            if re.fullmatch(r"-?\d+", val):
                return str(to_signed(bswap_int(int(val), bits), bits)), ty
            if val in ("undef", "poison"):
                return val, ty
            r = self.tmp()
            out.append("  %s = call %s @llvm.bswap.%s(%s %s)" % (r, ty, ty, ty, val))
            return r, ty
        if ty in ("float", "double"):
            ity, bits = ("i32", 32) if ty == "float" else ("i64", 64)
            if val in ("undef", "poison"):
                return val, ity
            if re.fullmatch(r"-?\d+\.\d+e[+-]\d+|0x[0-9A-Fa-f]+", val):
                return str(to_signed(bswap_int(float_bits(val, ty), bits), bits)), ity
            c, r = self.tmp(), self.tmp()
            out.append("  %s = bitcast %s %s to %s" % (c, ty, val, ity))
            out.append("  %s = call %s @llvm.bswap.%s(%s %s)" % (r, ity, ity, ity, c))
            return r, ity
        if ty == "ptr":
            if val == "null":
                return "0", "i32"
            if val in ("undef", "poison"):
                return val, "i32"
            c, r = self.tmp(), self.tmp()
            if self.windows:
                out.append("  %s = call i32 @%s(ptr %s)" % (c, P2I_HOOK, val))
                self.stats["p2i"] = self.stats.get("p2i", 0) + 1
            else:
                out.append("  %s = ptrtoint ptr %s to i32" % (c, val))
            out.append("  %s = call i32 @llvm.bswap.i32(i32 %s)" % (r, c))
            return r, "i32"
        raise BeError("unreachable type " + ty)

    # --- bit-field storage units of unusual width (only reached by loads/stores of a flipped tree's bit-fields, see rule 4) -------------------------
    @staticmethod
    def wide_unit(ty):
        """The width in bits of an integer type clang uses for a run of bit-fields that is not one of the ordinary scalars: 24 (three bytes of one
        32-bit unit) or a multiple of 32 above 32 (several 32-bit units); None for anything else."""
        m = re.fullmatch(r"i(\d+)", ty)
        if not m or ty in _INT_SCALARS:
            return None
        n = int(m.group(1))
        return n if (n == 24 or (n > 32 and n % 32 == 0)) else None

    def wide_load(self, ind, res, vol, n, ptr):
        """Console value of a bit-field run: i24 = the top three bytes of a big-endian 32-bit unit, so the three bytes are reversed; iN (N a multiple
        of 32) = the whole run read as ONE big-endian integer (the first byte at the top: bitfield_flip.py reverses the declaration order of the whole
        run, so the first-declared field sits in the top bits), so word k (console offset 4k) goes to bits N-32-32k. (Until 2026-11-15 the words were
        placed little-endian, which put every field of a 192-bit run such as the Game Boy sound registers in the wrong word: no sound.)"""
        self.stats["loads"] += 1
        out = []
        if n == 24:
            raw, z, b, sh = self.tmp(), self.tmp(), self.tmp(), self.tmp()
            out += ["%s = load %si24, ptr %s, align 1" % (raw, vol, ptr), "%s = zext i24 %s to i32" % (z, raw),
                    "%s = call i32 @llvm.bswap.i32(i32 %s)" % (b, z), "%s = lshr i32 %s, 8" % (sh, b), "%s = trunc i32 %s to i24" % (res, sh)]
        else:
            acc = None
            for k in range(n // 32):
                p, raw, b, z, sh = self.tmp(), self.tmp(), self.tmp(), self.tmp(), self.tmp()
                out += ["%s = getelementptr i8, ptr %s, i32 %d" % (p, ptr, 4 * k), "%s = load %si32, ptr %s, align 1" % (raw, vol, p),
                        "%s = call i32 @llvm.bswap.i32(i32 %s)" % (b, raw), "%s = zext i32 %s to i%d" % (z, b, n),
                        "%s = shl i%d %s, %d" % (sh, n, z, n - 32 - 32 * k)]
                if acc is None:
                    acc = sh
                else:
                    o = res if k == n // 32 - 1 else self.tmp()
                    out.append("%s = or i%d %s, %s" % (o, n, acc, sh))
                    acc = o
        return [ind + o for o in out]

    def wide_store(self, ind, vol, n, val, ptr):
        self.stats["stores"] += 1
        out = []
        if n == 24:
            z, sh, b, t = self.tmp(), self.tmp(), self.tmp(), self.tmp()
            out += ["%s = zext i24 %s to i32" % (z, val), "%s = shl i32 %s, 8" % (sh, z), "%s = call i32 @llvm.bswap.i32(i32 %s)" % (b, sh),
                    "%s = trunc i32 %s to i24" % (t, b), "store %si24 %s, ptr %s, align 1" % (vol, t, ptr)]
        else:
            for k in range(n // 32):
                p, sh, t, b = self.tmp(), self.tmp(), self.tmp(), self.tmp()
                out += ["%s = getelementptr i8, ptr %s, i32 %d" % (p, ptr, 4 * k), "%s = lshr i%d %s, %d" % (sh, n, val, n - 32 - 32 * k),
                        "%s = trunc i%d %s to i32" % (t, n, sh), "%s = call i32 @llvm.bswap.i32(i32 %s)" % (b, t),
                        "store %si32 %s, ptr %s, align 1" % (vol, b, p)]
        return [ind + o for o in out]

    def hoist_casts(self, s, pre):
        """Replaces every `inttoptr (iN V to ptr)` / `ptrtoint (ptr P to iN)` constant expression of the instruction text `s` by the result of a call
        of the translation hook (widened or narrowed to iN), appended to `pre`, and every constant arithmetic expression that then contains such a
        result by the instructions that compute it. Returns the new text."""
        while True:
            m = _CONST_CAST.search(s)
            if not m:
                break
            op = s.index("(", m.start())
            close = _matching_paren(s, op)
            inner = self.hoist_casts_inner(s[op + 1:close], pre)
            t = self.tmp()
            if m.group(1) == "inttoptr":
                mm = re.match(r"^i(\d+) (.*) to ptr$", inner, re.S)
                if not mm:
                    self.err("inttoptr constant of a form this tool does not know", s)
                v = mm.group(2)
                if mm.group(1) != "32":
                    w = self.tmp()
                    pre.append("%s = %s i%s %s to i32" % (w, "trunc" if int(mm.group(1)) > 32 else "zext", mm.group(1), v))
                    v = w
                pre.append("%s = call ptr @%s(i32 %s)" % (t, I2P_HOOK, v))
                self.stats["i2p"] = self.stats.get("i2p", 0) + 1
            else:
                mm = re.match(r"^ptr (.*) to i(\d+)$", inner, re.S)
                if not mm:
                    self.err("ptrtoint constant of a form this tool does not know", s)
                bits = int(mm.group(2))
                if bits == 32:
                    pre.append("%s = call i32 @%s(ptr %s)" % (t, P2I_HOOK, mm.group(1)))
                else:
                    w = self.tmp()
                    pre.append("%s = call i32 @%s(ptr %s)" % (w, P2I_HOOK, mm.group(1)))
                    pre.append("%s = %s i32 %s to i%d" % (t, "zext" if bits > 32 else "trunc", w, bits))
                self.stats["p2i"] = self.stats.get("p2i", 0) + 1
            s = s[:m.start()] + t + s[close + 1:]
        return self.expand_arith(s, pre)

    def hoist_casts_inner(self, text, pre):
        return self.hoist_casts(text, pre) if _CONST_CAST.search(text) else text

    _ARITH = re.compile(r"\b(add|sub|mul|and|or|xor|shl|lshr|ashr|trunc|zext|sext|getelementptr)((?: nuw| nsw| exact| inbounds| nusw)*) \(")

    def expand_arith(self, s, pre):
        """A constant arithmetic expression that uses a function-local value (a hoisted result) is not a constant any more: it becomes instructions."""
        while True:
            found = None
            for m in self._ARITH.finditer(s):
                op = s.index("(", m.start())
                close = _matching_paren(s, op)
                inner = s[op + 1:close]
                if "%" in inner and not self._ARITH.search(inner):          # innermost expression that has a local operand
                    found = (m, op, close, inner)
                    break
            if not found:
                return s
            m, op, close, inner = found
            t = self.tmp()
            if m.group(1) in ("trunc", "zext", "sext"):
                pre.append("%s = %s %s" % (t, m.group(1), inner))
            elif m.group(1) == "getelementptr":                    # `getelementptr inbounds (T, ptr %local, i32 0, i32 3)` -> an instruction
                pre.append("%s = getelementptr%s %s" % (t, m.group(2), inner))
            else:
                a, b = split_top(inner)
                ty, _, av = a.strip().partition(" ")
                pre.append("%s = %s%s %s %s, %s" % (t, m.group(1), m.group(2), ty, av, b.strip().partition(" ")[2]))
            s = s[:m.start()] + t + s[close + 1:]

    def convert_variadic_call(self, line, m, head, arg_texts, def_ret, fixed, tail):
        """Rule 9 for a variadic definition (`s32 HAL_Printf(s16 x, s16 y, const char *fmt, ...)`) that a caller declares without parameters (`s32 HAL_Printf();`, the
        IR says `call i32 (...) @HAL_Printf(...)`). WebAssembly checks the function type of a direct call at link time and turns a call whose type differs from the
        definition's into a trap, so the call is made with the definition's own type: the fixed parameters with their types (an integer cut down to 16 or 8 bits, a pointer
        and an integer converted as above), the rest as variable arguments. Returns None when the call has fewer arguments than the definition has fixed parameters."""
        if len(arg_texts) < len(fixed) or any(t not in _SCALARS for t in fixed):
            return None
        res = m.group(1)
        site_ret = _first_type(head.split("(")[0])
        ind = line[:len(line) - len(line.lstrip())]
        pre, new_args = [], []
        for i, a in enumerate(arg_texts):
            mm = re.match(r"^(ptr|i\d+|float|double)\b((?:\s+(?:noundef|signext|zeroext|nonnull|nocapture|readonly|inreg))*)\s+(.*)$", a, re.S)
            if i >= len(fixed) or not mm:
                new_args.append(a)
                continue
            have, val, want = mm.group(1), mm.group(3).strip(), fixed[i]
            if have == want:
                new_args.append(("%s signext %s" % (want, val)) if want in ("i8", "i16") else a)
            elif have == "i32" and want in ("i8", "i16"):
                if re.fullmatch(r"-?\d+", val):
                    new_args.append("%s signext %s" % (want, val))
                else:
                    t = self.tmp()
                    pre.append("%s%s = trunc i32 %s to %s" % (ind, t, val, want))
                    new_args.append("%s signext %s" % (want, t))
            elif have == "i32" and want == "ptr":
                if val == "0":
                    new_args.append("ptr null")
                else:
                    t = self.tmp()
                    pre.append("%s%s = call ptr @%s(i32 %s)" % (ind, t, I2P_HOOK, val))
                    new_args.append("ptr %s" % t)
            elif have == "ptr" and want == "i32":
                t = self.tmp()
                pre.append("%s%s = call i32 @%s(ptr %s)" % (ind, t, P2I_HOOK, val))
                new_args.append("i32 %s" % t)
            else:
                return None
        fn_ty = "%s (%s) " % (def_ret, ", ".join(list(fixed) + ["..."]))
        callee = "@" + m.group(3)
        if def_ret == "void" and res:                                          # the caller reads a value the definition does not return
            filler = _filler(site_ret)
            return pre + ["%scall %s%s(%s)%s" % (ind, fn_ty, callee, ", ".join(new_args), tail), "%s%s = %s" % (ind, res, filler)]
        if site_ret == "void" and def_ret != "void":
            return pre + ["%s%%be.v%d = call %s%s(%s)%s" % (ind, self.tmp_n(), fn_ty, callee, ", ".join(new_args), tail)]
        if site_ret != def_ret and not (def_ret == "void" or site_ret == "void"):
            return None
        out = pre + ["%s%scall %s%s(%s)%s" % (ind, (res + " = ") if res else "", fn_ty, callee, ", ".join(new_args), tail)]
        return None if len(out) == 1 and out[0].strip() == line.strip() else out          # unchanged: the caller must not rewrite it again

    def tmp_n(self):
        self.n += 1
        return self.n

    def convert_call(self, line):
        """Rule 9. Returns the lines that replace a direct call whose types differ (pointer / integer) from the callee's definition, or None."""
        s = line.strip()
        m = _CALL_LINE.match(s)
        if not m:
            return None
        name = m.group(3).strip('"')
        sig = self.sigdb.get(name)
        if sig is None or name in self.defined or name.startswith("llvm."):
            return None
        res, head = m.group(1), m.group(2)
        site_ret = _first_type(head.split("(")[0] if "(" in head else head)
        op = m.end() - 1
        close = _matching_paren(s, op)
        if close < 0:
            return None
        arg_texts = [a.strip() for a in split_top(s[op + 1:close])] if s[op + 1:close].strip() else []
        def_ret, def_params = sig[0], sig[1]
        if def_params and def_params[-1] == "..." and (re.search(r"\.\.\.\s*\)\s*$", head) or "(" not in head):
            conv = self.convert_variadic_call(line, m, head, arg_texts, def_ret, def_params[:-1], s[close + 1:])
            if conv is not None:
                return conv
        sret = sig[2] if len(sig) > 2 else None
        if sret and arg_texts and re.match(r"^ptr\b", arg_texts[0]) and "sret(" not in arg_texts[0]:
            # The decomp's callers pass the address of the result as an ordinary first argument (`void f(Color*, ...)` for a function that returns
            # a structure): the same layout as the IDO convention, but the i386 ABI makes the CALLEE pop the hidden pointer, so a call that does not
            # say sret leaves the stack one word off. Declaring it on the call makes both sides agree.
            arg_texts[0] = re.sub(r"^ptr\b", "ptr sret(%s)" % sret, arg_texts[0], count=1)
            sret_fixed = True
        else:
            sret_fixed = False
        if len(arg_texts) < len(def_params) and os.environ.get("KYUJO_LOG_SHORT_CALLS"):
            with open(os.environ["KYUJO_LOG_SHORT_CALLS"], "a") as lf:
                lf.write("%s: %d of %d args\n" % (name, len(arg_texts), len(def_params)))
        ind = line[:len(line) - len(line.lstrip())]
        pre, new_args, changed = [], [], sret_fixed
        for i, a in enumerate(arg_texts):
            mm = re.match(r"^(ptr|i32)\b((?:\s+(?:noundef|signext|zeroext|nonnull|nocapture|readonly|inreg))*)\s+(.*)$", a, re.S)
            if mm and i < len(def_params) and def_params[i] in ("ptr", "i32") and def_params[i] != mm.group(1):
                have, want, attrs, val = mm.group(1), def_params[i], mm.group(2), mm.group(3).strip()
                if have == "i32":                                              # an integer where the definition has a pointer
                    if val == "0":
                        conv = "ptr null"
                    elif re.fullmatch(r"-?\d+", val):
                        conv = "ptr inttoptr (i32 %s to ptr)" % val
                    else:
                        t = self.tmp()
                        pre.append("%s%s = call ptr @%s(i32 %s)" % (ind, t, I2P_HOOK, val))
                        self.stats["i2p"] = self.stats.get("i2p", 0) + 1
                        conv = "ptr %s" % t
                else:                                                          # a pointer where the definition has an integer
                    t = self.tmp()
                    pre.append("%s%s = call i32 @%s(ptr %s)" % (ind, t, P2I_HOOK, val))
                    self.stats["p2i"] = self.stats.get("p2i", 0) + 1
                    conv = "i32 %s" % t
                new_args.append(conv)
                changed = True
            else:
                new_args.append(a)
        if changed and "(" in head:                                            # a call that states its function type (a variadic callee): keep it in step
            hm = re.match(r"^(.*?)\((.*)\)(\s*)$", head, re.S)
            if hm:
                tys = [t.strip() for t in split_top(hm.group(2))] if hm.group(2).strip() else []
                for i, t in enumerate(tys):
                    if t != "..." and i < len(new_args):
                        tys[i] = _first_type(new_args[i])
                head = "%s(%s)%s" % (hm.group(1), ", ".join(tys), hm.group(3))
        short = ((len(arg_texts) < len(def_params) or (len(arg_texts) > len(def_params) and "..." not in def_params)
                  or (def_ret != site_ret and "void" in (def_ret, site_ret) and "..." not in def_params))
                 and all(t in _SCALARS for t in def_params)
                 and (def_ret == site_ret or "void" in (def_ret, site_ret) or (site_ret in ("ptr", "i32") and def_ret in ("ptr", "i32"))))
        if short:
            # The decomp calls some functions without their arguments (`func_8213FB50();` for a function of one pointer): on the console the
            # argument registers still hold the caller's own arguments, so the callee sees them. Supply that: the caller's parameter at the
            # same position (converted when pointer and integer differ), else zero.
            for i in range(len(arg_texts), len(def_params)):
                want = def_params[i]
                have, val = self.params[i] if i < len(self.params) else (None, None)
                if val is None or have not in _SCALARS:
                    new_args.append("%s %s" % (want, "null" if want == "ptr" else "0" if want.startswith("i") else "zeroinitializer"))
                elif have == want:
                    new_args.append("%s %s" % (want, val))
                elif have == "i32" and want == "ptr":
                    t = self.tmp()
                    pre.append("%s%s = call ptr @%s(i32 %s)" % (ind, t, I2P_HOOK, val))
                    new_args.append("ptr %s" % t)
                elif have == "ptr" and want == "i32":
                    t = self.tmp()
                    pre.append("%s%s = call i32 @%s(ptr %s)" % (ind, t, P2I_HOOK, val))
                    new_args.append("i32 %s" % t)
                else:
                    new_args.append("%s %s" % (want, "null" if want == "ptr" else "0" if want.startswith("i") else "zeroinitializer"))
            if len(new_args) > len(def_params):                                 # more arguments than the definition takes (it ignores them)
                new_args = new_args[:len(def_params)]
            self.stats["short_calls"] = self.stats.get("short_calls", 0) + 1
            changed = True
        post = []
        new_head = head
        if short:                                                              # the call states the definition's own function type
            new_head = "%s (%s) " % (def_ret, ", ".join(_first_type(a) for a in new_args))
        if short and def_ret == "void" and res:                                # the caller reads a value the definition does not return
            filler = _filler(site_ret)
            return pre + ["%scall %s@%s(%s)%s" % (ind, new_head, m.group(3), ", ".join(new_args), s[close + 1:]),
                          "%s%s = %s" % (ind, res, filler)]
        if short and site_ret == "void":                                       # the caller ignores a value the definition returns
            sink = "" if def_ret == "void" else "%s = " % self.tmp()
            return pre + ["%s%scall %s@%s(%s)%s" % (ind, sink, new_head, m.group(3), ", ".join(new_args), s[close + 1:])]
        if site_ret in ("ptr", "i32") and def_ret in ("ptr", "i32") and site_ret != def_ret and res:
            raw = self.tmp()
            if def_ret == "ptr":                                               # the definition returns a pointer, the caller wants an integer
                post.append("%s%s = call i32 @%s(ptr %s)" % (ind, res, P2I_HOOK, raw))
                self.stats["p2i"] = self.stats.get("p2i", 0) + 1
            else:
                post.append("%s%s = call ptr @%s(i32 %s)" % (ind, res, I2P_HOOK, raw))
                self.stats["i2p"] = self.stats.get("i2p", 0) + 1
            if not short:
                new_head = re.sub(r"\b%s\b" % site_ret, def_ret, head, count=1)
            changed = True
            self.stats["sig_calls"] = self.stats.get("sig_calls", 0) + 1
            call = "%s%s = call %s@%s(%s)%s" % (ind, raw, new_head, m.group(3), ", ".join(new_args), s[close + 1:])
            return pre + [call] + post
        if not changed:
            return None
        self.stats["sig_calls"] = self.stats.get("sig_calls", 0) + 1
        prefix = s[:m.start(2)] + head                                         # everything before "@" (with the call's own function type updated)
        if short:
            prefix = (("%s = " % res) if res else "") + "call " + new_head
        call = ind + prefix + "@" + m.group(3) + "(" + ", ".join(new_args) + ")" + s[close + 1:]
        return pre + [call]

    # --- line rewriting ------------------------------------------------------------------------------------------------------------
    def rewrite(self, line):
        """Returns the list of lines that replace `line`."""
        s = line.strip()
        if "%bf." in s:
            self.stats["bitfield"].append(self.fname)
            if self.source not in self.allow_bf and "*" not in self.allow_bf:
                self.err("bit-field access: bit-fields are allocated from the other end of the word on MIPS, so a byte-reversed "
                         "access cannot reproduce them. Replace the bit-field by shifts and masks (see docs/architecture.md), or "
                         "list the file in port/bitfield_known.txt until that is done", line)
            if self.source in self.allow_bf or "*" in self.allow_bf:
                # The tree's bit-fields were flipped per storage unit (bitfield_flip.py): the field arithmetic (lshr/and/or/shl/trunc ...) is the console's
                # once the unit's VALUE is the console's, so the LOAD and STORE of the unit go through the ordinary rules (byte reversal, and the address of
                # an overlay variable through HostI2P); only the arithmetic lines stay as they are. (Found 2026-11-15: the Game Boy sound registers sit in an
                # overlay, `movl 0x81138A80` read the console address itself and crashed GB Tower.)
                if not (" = load " in s or s.startswith("store ")):
                    return [line]
            else:
                return [line]      # a listed file: leave the access native (its bit-field VALUES are wrong, as the warning says)
        if self.windows and self.sigdb and " call " in " " + s and "@" in s:
            conv = self.convert_call(line)
            if conv is not None:
                out = []
                for l2 in conv:
                    out.extend(self.rewrite(l2) if _CONST_CAST.search(l2) else [l2])
                return out
        if self.windows:
            pre = []
            if not re.match(r"^%[^\s=]+ = phi ", s) and _CONST_CAST.search(s):
                s2 = self.hoist_casts(s, pre)
                line = line[:len(line) - len(line.lstrip())] + s2
                s = s2
            elif _CONST_CAST.search(s):
                self.stats["unhoisted_casts"] = self.stats.get("unhoisted_casts", 0) + 1
            m = re.match(r"^(%[^\s=]+) = (inttoptr|ptrtoint) (?:i32 (.+) to ptr|ptr (.+) to i32)$", s)
            if m:
                ind0 = line[:len(line) - len(line.lstrip())]
                if m.group(2) == "inttoptr":
                    new_line = "%s%s = call ptr @%s(i32 %s)" % (ind0, m.group(1), I2P_HOOK, m.group(3))
                    self.stats["i2p"] = self.stats.get("i2p", 0) + 1
                else:
                    new_line = "%s%s = call i32 @%s(ptr %s)" % (ind0, m.group(1), P2I_HOOK, m.group(4))
                    self.stats["p2i"] = self.stats.get("p2i", 0) + 1
                return [ind0 + p.strip() for p in pre] + [new_line]
            if pre:
                ind0 = line[:len(line) - len(line.lstrip())]
                return [ind0 + p.strip() for p in pre] + self.rewrite(line)
        if _BAD_WORDS.search(s):
            self.err("construct not supported by the big-endian rewrite (atomic, fence, va_arg instruction or inline assembly)", line)
        for im in re.finditer(r"@llvm\.([\w.]+)", s):
            if not im.group(1).startswith(_OK_INTRINSICS):
                self.err("intrinsic llvm.%s has not been reviewed for byte order; add it to _OK_INTRINSICS if it is safe" % im.group(1), line)

        ind = line[:len(line) - len(line.lstrip())]
        # ---- load -----------------------------------------------------------------------------------------------------------------
        if " = load " in s:
            m = re.match(r"^(%[^\s=]+) = load (volatile )?(.*)$", s)
            if not m:
                self.err("unrecognised load (atomic?)", line)
            res, vol, body = m.group(1), m.group(2) or "", m.group(3)
            parts = split_top(body)
            ty = parts[0].strip()
            if len(parts) < 2 or not parts[1].strip().startswith("ptr "):
                self.err("load that is not of the form `load T, ptr P`", line)
            ptr = parts[1].strip()[4:]
            tail = [p for p in parts[2:] if p.strip().startswith("align")]        # keep alignment, drop value-specific metadata
            tail_s = "".join("," + p for p in tail)
            if ty in ("i8", "i1"):
                return [line]
            if _NATIVE_LOAD_PTR.match(ptr):                       # va_arg reads the caller's pushed argument: native form (rule 3)
                return [line]
            wide = self.wide_unit(ty)
            if wide:
                return self.wide_load(ind, res, vol, wide, ptr)
            if ty not in _INT_SCALARS and ty not in ("float", "double", "ptr"):
                self.err("load of type %r is not supported (aggregate, vector, long double ...)" % ty, line)
            self.stats["loads"] += 1
            ity = ty if ty in _INT_SCALARS else {"float": "i32", "double": "i64", "ptr": "i32"}[ty]
            raw = self.tmp()
            out = ["%s%s = load %s%s, ptr %s%s" % (ind, raw, vol, ity, ptr, tail_s)]
            if ty in _INT_SCALARS:
                out.append("%s%s = call %s @llvm.bswap.%s(%s %s)" % (ind, res, ity, ity, ity, raw))
            else:
                sw = self.tmp()
                out.append("%s%s = call %s @llvm.bswap.%s(%s %s)" % (ind, sw, ity, ity, ity, raw))
                if ty == "ptr" and self.windows:
                    out.append("%s%s = call ptr @%s(i32 %s)" % (ind, res, I2P_HOOK, sw))
                    self.stats["i2p"] = self.stats.get("i2p", 0) + 1
                else:
                    out.append("%s%s = %s %s %s to %s" % (ind, res, "inttoptr" if ty == "ptr" else "bitcast", ity, sw, ty))
            return out
        # ---- store ----------------------------------------------------------------------------------------------------------------
        if s.startswith("store "):
            m = re.match(r"^store (volatile )?(.*)$", s)
            if not m:
                self.err("unrecognised store (atomic?)", line)
            vol, body = m.group(1) or "", m.group(2)
            parts = split_top(body)
            first = parts[0].strip()
            ty, _, val = first.partition(" ")
            if len(parts) < 2 or not parts[1].strip().startswith("ptr "):
                self.err("store that is not of the form `store T V, ptr P`", line)
            ptr = parts[1].strip()[4:]
            tail = [p for p in parts[2:] if p.strip().startswith("align")]
            tail_s = "".join("," + p for p in tail)
            if ty in ("i8", "i1"):
                return [line]
            wide = self.wide_unit(ty)
            if wide:
                return self.wide_store(ind, vol, wide, val.strip(), ptr)
            if ty not in _INT_SCALARS and ty not in ("float", "double", "ptr"):
                self.err("store of type %r is not supported (aggregate, vector, long double ...)" % ty, line)
            self.stats["stores"] += 1
            out = []
            v, ity = self.swap_value(out, ty, val.strip())
            out = [ind + o.strip() if o.strip() else o for o in out]
            out.append("%sstore %s%s %s, ptr %s%s" % (ind, vol, ity, v, ptr, tail_s))
            return out
        # ---- indirect call: the target goes through HostResolveCallTarget (see CALL_HOOK) ------------------------------------------
        m = _INDIRECT_CALL.search(s)
        if m and not s.startswith(("declare ", "define ")):
            callee = m.group(1)
            t = self.tmp()
            self.stats["indirect_calls"] += 1
            at = len(ind) + m.start(1)                       # position of the callee in `line` (s is line without its indentation)
            return ["%s%s = call ptr @%s(ptr %s)" % (ind, t, CALL_HOOK, callee),
                    line[:at] + t + line[at + len(callee):]]
        # ---- va_start: make the cursor it wrote agree with the (reversed) cursor loads and stores that follow ---------------------
        m = re.search(r"call void @llvm\.va_start(?:\.p\d+)?\(ptr ([^)]+)\)", s)
        if m:
            ap = m.group(1)
            a, b = self.tmp(), self.tmp()
            self.stats["va_start"] += 1
            return [line,
                    "%s%s = load i32, ptr %s, align 1" % (ind, a, ap),
                    "%s%s = call i32 @llvm.bswap.i32(i32 %s)" % (ind, b, a),
                    "%sstore i32 %s, ptr %s, align 1" % (ind, b, ap)]
        return [line]


def transform(text, source_name="<input>", allow_bitfields=(), preempt=False, fragment_index=None, symbol_addresses=None, console_map=None, sigdb=None):
    """Rewrites one module of LLVM IR text. Returns (new text, stats dict). Raises BeError for anything it refuses.
       fragment_index: the number of the code overlay this source file belongs to (None for the main program); its writable globals are
       put into the overlay's sections, see assign_fragment_section.
       symbol_addresses: {name: console address} of documented variables, used to order an overlay's variables (order_fragment_globals).
       console_map: a consolemap.ConsoleMap switches rule 8 on (the Japanese original's console memory).
       sigdb: {function name: [return type, [parameter types]]} of every function the program defines (collect_signatures); rule 9."""
    if "%be." in text or "@__be_fix" in text or "@" + CALL_HOOK in text or "@host_preempt_flag" in text:
        raise BeError("input already contains names reserved by this tool (processed twice?)")
    dl = re.search(r'^target datalayout = "([^"]*)"', text, re.M)
    if not dl or "p:32:32" not in dl.group(1):
        raise BeError("%s: only 32-bit-pointer targets are supported (datalayout %s)" % (source_name, dl.group(1) if dl else "missing"))
    if "@llvm.used" in text or "@llvm.global_ctors" in text:
        raise BeError("%s: module already has @llvm.used/@llvm.global_ctors; not supported yet" % source_name)
    lines = text.split("\n")
    defined_here = {h[0] for h in (parse_header(l) for l in lines if l.startswith("define ")) if h}
    if sigdb and re.search(r'^target triple = "wasm', text, re.M):
        # WebAssembly keeps data and functions apart: the decomp declares some functions as data (`extern u8 func_821640A0[]`, used only by
        # address) in one file and defines them in another, which ELF and COFF link without complaint and wasm-ld rejects. Declare them as functions.
        fixed = 0
        for i, l in enumerate(lines):
            m = re.match(r"^@([\w.$-]+) = external\b.*\bglobal\b", l)
            if m and m.group(1) in sigdb and m.group(1) not in defined_here:
                lines[i] = "declare void @%s()" % m.group(1)
                fixed += 1
        text = "\n".join(lines)
    map_stats = {}
    if console_map is not None:
        lines = apply_console_map(lines, console_map, map_stats, console_map.own_slots(source_name) if fragment_index is not None else set())
        text = "\n".join(lines)
    triple_m = re.search(r'^target triple = "([^"]*)"', text, re.M)
    windows = bool(triple_m and "windows" in triple_m.group(1))
    types = Types(lines)
    fix = FixEmitter(types)
    stats = {"loads": 0, "stores": 0, "globals": 0, "va_start": 0, "indirect_calls": 0, "preempt": 0, "retzero": 0, "padded_arrays": 0, "bitfield": []}
    stats.update(map_stats)
    out, fname, body_lines = [], None, []
    fragment_positions = []
    for ln in lines:
        if fname is None:
            if ln.startswith("define "):
                fname = (re.search(r"@(?:[\w.$-]+|\"[^\"]*\")", ln) or re.search(r".", ln)).group(0)
                rw = FuncRewriter(fname, source_name, set(allow_bitfields), stats, windows=console_map is not None, sigdb=sigdb, defined=defined_here)
                rw.params = define_params(ln)
                body_lines = []
                out.append(ln)
            elif ln.startswith("@"):
                new = process_global(ln, types, fix)
                if new is not ln:
                    stats["globals"] += 1
                if fragment_index is not None:
                    new2 = assign_fragment_section(new, fragment_index, windows)
                    if new2 is not new:
                        stats["fragment_globals"] = stats.get("fragment_globals", 0) + 1
                        fragment_positions.append(len(out))
                    new = new2
                out.append(new)
            else:
                out.append(ln)
        else:
            if ln.startswith("}"):
                out.extend(rw.process_function(body_lines, preempt))
                fname = None
                out.append(ln)
            else:
                body_lines.append(ln)

    order_fragment_globals(out, fragment_positions, symbol_addresses)

    extra = []
    body = "\n".join(out)
    for bits in (16, 32, 64):
        used = fix.lines or re.search(r"@llvm\.bswap\.i%d\(" % bits, body)
        declared = re.search(r"^declare [^\n]*@llvm\.bswap\.i%d\(" % bits, body, re.M)
        if used and not declared:
            extra.append("declare i%d @llvm.bswap.i%d(i%d)" % (bits, bits, bits))
    if stats["indirect_calls"]:
        extra.append("declare ptr @%s(ptr)" % CALL_HOOK)
    if stats.get("i2p"):
        extra.append("declare ptr @%s(i32)" % I2P_HOOK)
    if stats.get("p2i"):
        extra.append("declare i32 @%s(ptr)" % P2I_HOOK)
    if stats["preempt"]:
        extra.append("@host_preempt_flag = external global i32")
        extra.append("declare void @HostPreemptPoll()")
    if fix.lines:
        triple = re.search(r'^target triple = "([^"]*)"', text, re.M)
        section = ".befix$m" if triple and "windows" in triple.group(1) else "be_fixups"
        extra += fix.finish()
        extra.append('@__be_fixptr = internal constant ptr @__be_fix, section "%s", align 4' % section)
        extra.append('@llvm.used = appending global [1 x ptr] [ptr @__be_fixptr], section "llvm.metadata"')
    result = "\n".join(out) + "\n" + "\n".join(extra) + "\n"
    if sigdb and re.search(r'^target triple = "wasm', result, re.M):
        # The calls were brought to the one definition's signature above; the file's own declaration of that function must agree, or wasm-ld
        # rejects the module (a function symbol has exactly one type).
        def redeclare(m):
            sig = sigdb.get(m.group(2))
            if not sig or m.group(2) in defined_here or len(sig) > 2:
                return m.group(0)
            return "declare %s @%s(%s)" % (sig[0], m.group(2), ", ".join(sig[1]))
        result = re.sub(r"^declare (?:[\w.]+ )*?(\w+) @([\w.$-]+)\((?:[^()]|\([^()]*\))*\)(.*)$", redeclare, result, flags=re.M)
        if re.search(r'^target triple = "wasm', result, re.M):
            result = conform_calls(result, stats)
    return result, stats


# --------------------------------------------------------------------------------------------------------------------------------
# WebAssembly: every direct call has exactly the type of the function it calls
# --------------------------------------------------------------------------------------------------------------------------------
# The decomp's declarations are not always the definition's (`s32 f(s32, s32)` for `void f(s8, s8)`; a float passed in an `s32`). ELF and COFF link such a call
# without a word and the machine does what the console did. In WebAssembly the type of a function is part of the call: LLVM replaces a call whose type differs from
# the declaration's by a call to a function that traps (`.Lf_bitcast_invalid`), and wasm-ld does the same across files. So, after rule 9 has chosen the types of the
# DEFINITION for the declarations, each call is brought to them: integers are cut or widened (the way the argument registers of the console and of the x86 build
# would hold them), an integer and a float of the same size are reinterpreted (what a stack word is on x86), a pointer and an integer are converted by the hooks,
# arguments the call leaves out are zero and arguments the callee does not take are dropped, a value the callee does not return is zero.

_EXT_ATTRS = ("signext", "zeroext")
_ARG_RE = re.compile(r"^(ptr|float|double|i\d+)((?:\s+(?:noundef|signext|zeroext|nonnull|noalias|nocapture|readonly|writeonly|returned|inreg|align\s+\d+|dereferenceable(?:_or_null)?\(\d+\)))*)\s+(.+)$", re.S)
_INT_TYPE = re.compile(r"^i(\d+)$")


def _header_scalars(line):
    """(name, return type, return text, [(type, attrs text)], variadic) of a `declare`/`define` line whose parameters are all scalars, else None."""
    m = re.match(r"^(?:declare|define)\s+(.*?)@([\w.$-]+|\"[^\"]*\")\s*\(", line)
    if not m:
        return None
    op = m.end() - 1
    close = _matching_paren(line, op)
    if close < 0:
        return None
    pre = m.group(1)
    ret_tokens = [t for t in pre.split() if t not in ("hidden", "dso_local", "internal", "private", "external", "noundef", "signext", "zeroext", "weak", "linkonce_odr", "fastcc", "ccc", "nonnull")]
    if not ret_tokens or not _SIG_TYPE.match(ret_tokens[-1]):
        return None
    params, variadic = [], False
    for part in ([x.strip() for x in split_top(line[op + 1:close])] if line[op + 1:close].strip() else []):
        if part == "...":
            variadic = True
            continue
        mm = re.match(r"^(ptr|float|double|i\d+)\b((?:\s+(?:noundef|signext|zeroext|nonnull|noalias|nocapture|readonly|writeonly|returned|inreg|align\s+\d+|dereferenceable(?:_or_null)?\(\d+\)))*)", part)
        if not mm:
            return None
        params.append((mm.group(1), mm.group(2)))
    ext = "signext" if "signext" in pre.split() else "zeroext" if "zeroext" in pre.split() else ""
    return m.group(2).strip('"'), ret_tokens[-1], ext, params, variadic


def _int_const(val, bits):
    """The constant `val` (decimal text) as a signed number of `bits` bits, or None when it is not a plain decimal."""
    if not re.fullmatch(r"-?\d+", val):
        return None
    v = int(val) & ((1 << bits) - 1)
    return v - (1 << bits) if v >= (1 << (bits - 1)) else v


_DEF_PARAM = re.compile(r"^(ptr|float|double|i\d+)\b(?:\s+(?:noundef|signext|zeroext|nonnull|noalias|nocapture|readonly|writeonly|returned|inreg|align\s+\d+|dereferenceable(?:_or_null)?\(\d+\)))*\s+(%[\w.$-]+)$")


def _define_params(line):
    """(function name, [(type, %name)] of its parameters) of a `define` line; the parameters stop at the first one that is not a plain scalar."""
    m = re.match(r"^define\s+(?:.*?)@([\w.$-]+|\"[^\"]*\")\s*\(", line)
    if not m:
        return "", []
    op = m.end() - 1
    close = _matching_paren(line, op)
    if close < 0:
        return m.group(1), []
    params = []
    for part in ([x.strip() for x in split_top(line[op + 1:close])] if line[op + 1:close].strip() else []):
        mm = _DEF_PARAM.match(part)
        if not mm:
            break
        params.append((mm.group(1), mm.group(2)))
    return m.group(1).strip('"'), params


def _pad_argument(index, ptype, ext, caller_params, caller, callee, stats):
    """The argument for a parameter the call does not supply (the decomp wrote `f();` for a `void f(s8 *a)`).

    On the console the argument registers $a0..$a3 still held what the caller itself had been given (or had just computed, which the decomp's
    author would have written as an argument): `FreeBattle_SetEntryScreenState(entry, state, flags)` ends in `FreeBattle_EnterEntryScreenState();` and
    the callee reads `entry` from $a0. A null there (what the first version of this pass supplied) makes the callee read and write address 0:
    the entry confirm window of Free Battle was never set up, and the screen stood still. So an integer or pointer parameter among the first four
    that the call leaves out is passed the caller's own parameter of the same position and type, when there is one; anything else is 0 / null.
    """
    ext_text = (" " + ext) if ext else ""
    if index < 4 and index < len(caller_params) and caller_params[index][0] == ptype and (ptype == "ptr" or _INT_TYPE.match(ptype)):
        stats["padded_from_caller"] = stats.get("padded_from_caller", 0) + 1
        kind = "caller %s" % caller_params[index][1]
        text = "%s%s %s" % (ptype, ext_text, caller_params[index][1])
    else:
        stats["padded_zero"] = stats.get("padded_zero", 0) + 1
        kind = "zero"
        text = "%s %s" % (ptype, "null" if ptype == "ptr" else "0.0" if ptype in ("float", "double") else "0")
    log = os.environ.get("KYUJO_PAD_LOG")
    if log:
        with open(log, "a") as f:
            f.write("%s -> %s arg %d (%s): %s\n" % (caller, callee.strip('"'), index, ptype, kind))
    return text


def conform_calls(text, stats):
    sigs = {}
    for ln in text.split("\n"):
        if ln.startswith("declare ") or ln.startswith("define "):
            h = _header_scalars(ln)
            if h:
                sigs.setdefault(h[0], h)
    counter = [0]
    need = {"i2p": False, "p2i": False}

    def tmp():
        counter[0] += 1
        return "%%cc.%d" % counter[0]

    def convert(val, have, want, attrs, ind, pre):
        """The value `val` of type `have` as a value of type `want` (None when there is no rule); instructions go to `pre`."""
        if have == want:
            return val
        hi, wi = _INT_TYPE.match(have), _INT_TYPE.match(want)
        if hi and wi:
            hb, wb = int(hi.group(1)), int(wi.group(1))
            c = _int_const(val, wb if wb < hb else hb)
            if c is not None and re.fullmatch(r"-?\d+", val):
                return str(_int_const(val, wb)) if wb < hb else val
            t = tmp()
            if wb < hb:
                pre.append("%s%s = trunc %s %s to %s" % (ind, t, have, val, want))
            else:
                pre.append("%s%s = %s %s %s to %s" % (ind, t, "zext" if "zeroext" in attrs else "sext", have, val, want))
            return t
        if have == "i32" and want == "float" or have == "float" and want == "i32" or have == "i64" and want == "double" or have == "double" and want == "i64":
            if re.fullmatch(r"-?\d+", val) and have == "i32":
                import struct
                return "0x%016X" % struct.unpack(">Q", struct.pack(">d", struct.unpack("<f", struct.pack("<I", int(val) & 0xFFFFFFFF))[0]))[0]
            t = tmp()
            pre.append("%s%s = bitcast %s %s to %s" % (ind, t, have, val, want))
            return t
        if have == "float" and want == "ptr":                  # an argument the callee ignores, or an integer in a float's clothes: the same 32 bits
            t, t2 = tmp(), tmp()
            pre.append("%s%s = bitcast float %s to i32" % (ind, t, val))
            pre.append("%s%s = inttoptr i32 %s to ptr" % (ind, t2, t))
            return t2
        if have == "i32" and want == "ptr":
            if val == "0":
                return "null"
            t = tmp()
            pre.append("%s%s = call ptr @%s(i32 %s)" % (ind, t, I2P_HOOK, val))
            need["i2p"] = True
            return t
        if have == "ptr" and want == "i32":
            t = tmp()
            pre.append("%s%s = call i32 @%s(ptr %s)" % (ind, t, P2I_HOOK, val))
            need["p2i"] = True
            return t
        return None

    out, changed = [], 0
    cur_name, cur_params = "", []                  # the function being scanned and its parameters (type, %name), for _pad_argument
    for ln in text.split("\n"):
        s = ln.strip()
        if ln.startswith("define "):
            cur_name, cur_params = _define_params(ln)
        m = _CALL_LINE.match(s) if " call " in " " + s else None
        h = sigs.get(m.group(3).strip('"')) if m else None
        if not m or h is None or m.group(3).startswith('"'):
            out.append(ln)
            continue
        _, d_ret, d_ext, d_params, d_var = h
        op = m.end() - 1
        close = _matching_paren(s, op)
        if close < 0:
            out.append(ln)
            continue
        arg_texts = [a.strip() for a in split_top(s[op + 1:close])] if s[op + 1:close].strip() else []
        head = m.group(2)
        res = m.group(1)
        site_ret = _first_type(head.split("(")[0] if "(" in head else head)
        site_ext = "signext" if "signext" in head.split("(")[0] else "zeroext" if "zeroext" in head.split("(")[0] else ""
        ind = ln[:len(ln) - len(ln.lstrip())]
        pre, new_args, ok = [], [], True
        for i, (pt, pattrs) in enumerate(d_params):
            ext = "signext" if "signext" in pattrs else "zeroext" if "zeroext" in pattrs else ""
            if i < len(arg_texts):
                mm = _ARG_RE.match(arg_texts[i])
                if not mm:
                    ok = False
                    break
                have, attrs, val = mm.group(1), mm.group(2), mm.group(3).strip()
                v = convert(val, have, pt, attrs, ind, pre)
                if v is None:
                    ok = False
                    break
                new_args.append("%s%s %s" % (pt, (" " + ext) if ext else "", v) if (v != val or have != pt) else arg_texts[i])
            else:
                new_args.append(_pad_argument(i, pt, ext, cur_params, cur_name, m.group(3), stats))
        if not ok:
            out.append(ln)
            continue
        extra_args = arg_texts[len(d_params):]
        if d_var:
            new_args += extra_args
        fn_ty = "%s (%s) " % (d_ret, ", ".join([p[0] for p in d_params] + ["..."])) if d_var else ""
        post = []
        new_res = res
        if res and d_ret != site_ret:
            if d_ret == "void":
                # the caller uses a value the definition does not return (the decomp declares the function void, or the caller assumed a
                # return type): on the console it is whatever $v0 held, here it is a filler. Listed in $KYUJO_PAD_LOG so that a function
                # whose result matters can be given a return statement by a port patch.
                log = os.environ.get("KYUJO_PAD_LOG")
                if log:
                    with open(log, "a") as f:
                        f.write("%s -> %s result (%s) used but the definition is void\n" % (cur_name, m.group(3).strip('"'), site_ret))
                post.append("%s%s = %s" % (ind, res, _filler(site_ret)))
                new_res = None
            else:
                raw = tmp()
                v = convert(raw, d_ret, site_ret, d_ext or site_ext, ind, post)
                if v is None:
                    out.append(ln)
                    continue
                if v == raw:
                    new_res = res
                else:
                    new_res = raw
                    post.append("%s%s = %s %s %s" % (ind, res, "add" if _INT_TYPE.match(site_ret) else "bitcast", site_ret, "%s, 0" % v if _INT_TYPE.match(site_ret) else "%s to %s" % (v, site_ret)))
        if d_ret == "void":
            new_res = None
        line = "%s%scall %s%s@%s(%s)%s" % (ind, (new_res + " = ") if new_res else "", fn_ty if fn_ty else (d_ret + " "), "", m.group(3), ", ".join(new_args), s[close + 1:])
        new_lines = pre + [line] + post
        if len(new_lines) == 1 and new_lines[0].strip() == s:
            out.append(ln)
        else:
            out.extend(new_lines)
            changed += 1
    stats["conformed_calls"] = changed
    extra = []
    if need["i2p"] and not re.search(r"^declare ptr @%s\(" % I2P_HOOK, text, re.M):
        extra.append("declare ptr @%s(i32)" % I2P_HOOK)
    if need["p2i"] and not re.search(r"^declare i32 @%s\(" % P2I_HOOK, text, re.M):
        extra.append("declare i32 @%s(ptr)" % P2I_HOOK)
    return "\n".join(out + extra)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--allow-bitfields", action="store_true", help="accept bit-field accesses (they will be wrong; for experiments)")
    args = ap.parse_args()
    text = open(args.input).read()
    try:
        new, stats = transform(text, args.input, {args.input} if args.allow_bitfields else ())
    except BeError as e:
        sys.stderr.write("be_memory: %s\n" % e)
        return 1
    open(args.output, "w").write(new)
    sys.stderr.write("be_memory: %d loads, %d stores, %d globals, %d va_start, %d indirect calls\n" %
                     (stats["loads"], stats["stores"], stats["globals"], stats["va_start"], stats["indirect_calls"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
