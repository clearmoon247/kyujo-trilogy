#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the Free Battle callback type emitted by wasm2c.

Run after building the Switch NRO:
    python3 tests/native/render/test_free_battle_signature.py \
        build/switch-fnmap.txt build/switch/w2c/kyujo-impl.h
"""

import argparse
import re
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("function_map", type=Path)
    parser.add_argument("generated_header", type=Path)
    args = parser.parse_args()

    [index] = re.findall(r"^(\d+):FreeBattle_RunFrame$", args.function_map.read_text(), re.MULTILINE)
    declaration = rf"^u32 w2c_kyujo_f{index}\(w2c_kyujo\*, u32\);$"
    if not re.search(declaration, args.generated_header.read_text(), re.MULTILINE):
        raise SystemExit("FreeBattle_RunFrame must return the i32 result consumed by the frame loop")
    print("FreeBattle_RunFrame has the expected (i32) -> i32 callback type")


if __name__ == "__main__":
    main()
