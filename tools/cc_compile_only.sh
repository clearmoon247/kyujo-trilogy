#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# A compiler for the games' build_shell.py when only its objects are wanted (the trilogy links them itself, as a module): compiles as clang
# does, and for the final link only creates an empty output file (the shell's own program, with its own GL libraries, is not needed).
for a in "$@"; do [ "$a" = "-c" ] && exec clang "$@"; done
out=""; prev=""
for a in "$@"; do [ "$prev" = "-o" ] && out="$a"; prev="$a"; done
[ -n "$out" ] && : > "$out"
exit 0
