#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compiles the sandboxed shell of Pokemon Stadium 0 or Pokemon Stadium for 64-bit Windows (MinGW-w64), for the trilogy's Windows program.

The games' own build_shell.py has no Windows target. This compiles the same files with the same settings as its desktop Linux target
(the C that wasm2c made from the game, wabt's runtime, shell/core, the SDL front, the renderer), with launcher/src/win_compat.h included first.
One difference: no OpenGL. The game draws with its software renderer, as its own Windows build does, and launcher/src/shell_present_2d.c shows the
pictures with SDL's 2D renderer (Direct3D) in place of shell/core/gpu_gles.c (main_sdl.c prepared by tools/shell_trilogy.py).
The objects become the game's module (tools/make_module.py); nothing is linked here.

    build_shell_windows.py --repo .work/games/Kyujo --w2c .work/games/Kyujo/build/shell-linux/w2c --wabt WABT --sdl-include DIR --gl-headers DIR --out DIR
"""
import argparse
import glob
import hashlib
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))


def default_mingw_cc():
    for cand in ("x86_64-w64-mingw32-gcc-posix", "x86_64-w64-mingw32-gcc"):
        if shutil.which(cand):
            return cand
    return "x86_64-w64-mingw32-gcc-posix"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--w2c", required=True)
    ap.add_argument("--wabt", required=True)
    ap.add_argument("--sdl-include", required=True)
    ap.add_argument("--gl-headers", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--cc", default=None)
    ap.add_argument("--decomp", default=None)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    a = ap.parse_args()
    if not a.cc:
        a.cc = default_mingw_cc()
    repo, rt = os.path.abspath(a.repo), os.path.join(os.path.abspath(a.wabt), "wasm2c")
    os.makedirs(a.out, exist_ok=True)
    compat = os.path.join(HERE, "..", "launcher", "src", "win_compat.h")
    # the release of Pokemon Stadium the core was built for (KYUJO_ROM_VERSION, the game's tools/native/romversion.py): the shell recognises
    # one of its routines (rmonPrintf) in the console's machine code
    rom_defines = []
    if os.path.exists(os.path.join(repo, "tools", "native", "romversion.py")):
        sys.path.insert(0, os.path.join(repo, "tools", "native"))
        import romversion
        decomp_dir = a.decomp or os.environ.get("KYUJO_DECOMP") or os.path.join(repo, "ext", "decomp")
        rom_defines = ["-D" + d for d in romversion.host_defines(decomp_dir)]
    flags = ["-O1", "-g0", "-mcmodel=small", "-DWASM_RT_USE_MMAP=0", "-DWASM_RT_MEMCHECK_BOUNDS_CHECK=1", "-I" + os.path.abspath(a.w2c), "-I" + rt,
             "-I" + os.path.join(repo, "shell", "core"), "-I" + os.path.join(repo, "src", "render"), "-I" + os.path.join(repo, "src", "platform"),
             "-DRDP_SHELL_NATIVE", "-DRDP_GPU", "-DUSE_GPU", "-DTRILOGY_PRESENT_2D", "-DKHRONOS_APICALL=", "-DGL_APICALL=", "-I" + a.sdl_include, "-I" + a.gl_headers, "-w", "-include", os.path.abspath(compat)] + rom_defines
    render = [os.path.join(repo, "src", "render", n) for n in ("rdp.c", "vi_out.c")] + [os.path.join(repo, "src", "rsp", "rsp_cpu.c")]
    sources = sorted(glob.glob(os.path.join(a.w2c, "kyujo_*.c"))) + [os.path.join(rt, n) for n in ("wasm-rt-impl.c", "wasm-rt-mem-impl.c", "wasm-rt-exceptions-impl.c")] + \
        [f for f in sorted(glob.glob(os.path.join(repo, "shell", "core", "*.c"))) if os.path.basename(f) != "gpu_gles.c"] + \
        [os.path.join(repo, "shell", "sdl", "main_sdl.c"), os.path.join(HERE, "..", "launcher", "src", "shell_present_2d.c")] + render
    if len(sources) < 20:
        sys.exit("build_shell_windows: the generated C is missing in %s (build the Linux shell first)" % a.w2c)
    # Objects are reused only when they were made with these same settings; objects of files no longer compiled are removed
    # (build_modules.py takes every object in the folder).
    # (win_compat.h is part of every file: a change to it counts as a change of the settings)
    stamp = os.path.join(a.out, "flags.txt")
    settings = " ".join(flags) + " compat:" + hashlib.sha1(open(compat, "rb").read()).hexdigest()
    if not os.path.exists(stamp) or open(stamp).read() != settings:
        for o in glob.glob(os.path.join(a.out, "*.o")):
            os.remove(o)
        open(stamp, "w").write(settings)
    wanted = {os.path.basename(s)[:-2] + ".o" for s in sources}
    for o in glob.glob(os.path.join(a.out, "*.o")):
        if os.path.basename(o) not in wanted:
            os.remove(o)

    def build(src):
        o = os.path.join(a.out, os.path.basename(src)[:-2] + ".o")
        if os.path.exists(o) and os.path.getmtime(o) >= os.path.getmtime(src):
            return None
        f = [x for x in flags if x != "-O1"] + ["-O2"] if src in render else flags
        r = subprocess.run([a.cc] + f + ["-c", src, "-o", o], capture_output=True, text=True)
        return None if r.returncode == 0 else "%s:\n%s" % (os.path.basename(src), r.stderr[-2000:])
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        errors = [e for e in pool.map(build, sources) if e]
    if errors:
        sys.exit("build_shell_windows: %d file(s) failed\n%s" % (len(errors), "\n".join(errors[:3])))
    print("built %d objects in %s" % (len(sources), a.out))


if __name__ == "__main__":
    main()
