#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
"""Names of functions in a linked WebAssembly module, from its `name` section (the numbers the core's trap report and stall report print).

    wasm_names.py build/wasm32/kyujo0.wasm 1234 5678 ...
Standard library only."""
import sys


def leb(b, i):
    r = s = 0
    while True:
        x = b[i]; i += 1
        r |= (x & 0x7F) << s; s += 7
        if not x & 0x80:
            return r, i


def function_names(path):
    b = open(path, "rb").read()
    i = 8
    names = {}
    while i < len(b):
        sid = b[i]; i += 1
        size, i = leb(b, i)
        end = i + size
        if sid == 0:
            n, j = leb(b, i)
            if b[j:j + n] == b"name":
                j += n
                while j < end:
                    sub = b[j]; j += 1
                    ssz, j = leb(b, j)
                    if sub == 1:
                        cnt, k = leb(b, j)
                        for _ in range(cnt):
                            idx, k = leb(b, k)
                            ln, k = leb(b, k)
                            names[idx] = b[k:k + ln].decode("utf-8", "replace"); k += ln
                    j += ssz
        i = end
    return names


if __name__ == "__main__":
    nm = function_names(sys.argv[1])
    for a in sys.argv[2:]:
        print(a, nm.get(int(a), "?"))
