#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Makes the three game modules of one system out of the games' own builds (called by build.sh): build/modules-<target>/<game>.o.

    build_modules.py --root ROOT --work WORK linux|windows|android-arm64-v8a|android-x86_64|switch

Pokemon Stadium 0 and Pokemon Stadium: their sandboxed shell's objects (the games' build_shell.py, or tools/build_shell_windows.py).
Pokemon Stadium 2: the objects and libraries of Kyujo2's CMake build, as its own link command lists them (ninja -t commands).
Each becomes one object with only its entry point visible (tools/make_module.py). Per system:
  windows  Kyujo2 is not merged into one object (a Windows object holds at most ~65,000 sections); its objects are listed in kyujo2.objects.txt
           with its WinMain renamed, and linked directly (its names clash with nothing once the Stadium 0 and Stadium modules are closed).
  android  each module also keeps its JNI functions (Java_...), which Android finds by name.
  switch   Kyujo's module keeps libnx's start-up hooks (heap, crash handler, exit mode); Kyujo2 keeps the C++ library's weak templates,
           which devkitA64's libstdc++ relies on.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
from pathlib import Path


def run(cmd, what, cwd=None):
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=cwd)
    if r.returncode != 0:
        sys.exit("build_modules: %s failed\n%s" % (what, (r.stderr or r.stdout)[-3000:]))
    return r.stdout


def link_inputs(build_dir, target, env):
    """The objects and static libraries of a CMake/ninja target's link command, absolute; and its --wrap options."""
    cmd = run(["ninja", "-C", str(build_dir), "-t", "commands", target], "ninja -t commands", cwd=None).strip().splitlines()[-1]
    objs, libs, wraps = [], [], []
    for tok in cmd.split():
        if tok.startswith("-Wl,--wrap="):
            wraps.append(tok[len("-Wl,"):])
        elif tok.startswith("CMakeFiles/") and (tok.endswith(".o") or tok.endswith(".obj")):
            objs.append(str(build_dir / tok))
        elif tok.endswith(".a") and not os.path.isabs(tok) and not tok.startswith("-"):
            libs.append(str(build_dir / tok))
    return objs, libs, wraps


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    ap.add_argument("target")
    a = ap.parse_args()
    games = a.work / "games"
    out = a.root / "build" / ("modules-" + a.target)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    mm = [sys.executable, "-I", str(a.root / "tools" / "make_module.py")]
    k2tools = games / "kyujo2" / ".work" / "sysroot" / "usr" / "bin"
    ndk = a.work / "kyujo-work" / "tools" / "android-sdk" / "ndk" / "27.3.13750724" / "toolchains" / "llvm" / "prebuilt" / "linux-x86_64" / "bin"
    dkp = Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")) / "devkitA64" / "bin"
    t = a.target
    if t == "linux":
        tools = ["--ld", "ld.lld", "--objcopy", "llvm-objcopy", "--nm", "llvm-nm"]
        stadium = {
            "kyujo": games / "Kyujo/build/shell-linux",
            "kyujo_rev1": games / "Kyujo/build/shell-linux_us_rev1",
            "kyujo_rev2": games / "Kyujo/build/shell-linux_us_rev2",
            "kyujo0": games / "Kyujo0/build/shell-linux",
        }
        k2dir, k2target = games / "kyujo2/build/native-linux", "Kyujo2"
    elif t == "windows":
        def win_tool(name):
            cand = k2tools / name
            return str(cand) if cand.exists() else (shutil.which(name) or name)
        tools = ["--ld", win_tool("x86_64-w64-mingw32-ld"), "--objcopy", win_tool("x86_64-w64-mingw32-objcopy"), "--nm", win_tool("x86_64-w64-mingw32-nm")]
        stadium = {
            "kyujo": games / "Kyujo/build/shell-windows",
            "kyujo_rev1": games / "Kyujo/build/shell-windows_us_rev1",
            "kyujo_rev2": games / "Kyujo/build/shell-windows_us_rev2",
            "kyujo0": games / "Kyujo0/build/shell-windows",
        }
        k2dir, k2target = games / "kyujo2/build/native-windows", "Kyujo2"
    elif t.startswith("android-"):
        abi = t[len("android-"):]
        tools = ["--ld", str(ndk / "ld.lld"), "--objcopy", str(ndk / "llvm-objcopy"), "--nm", str(ndk / "llvm-nm")]
        def shell(repo, sub_name="android"):
            for sub in (sub_name, sub_name + "-app"):
                d = games / repo / "build" / sub / ("shell-" + abi)
                if d.is_dir():
                    return d
            return games / repo / "build" / sub_name / ("shell-" + abi)
        stadium = {
            "kyujo": shell("Kyujo", "android"),
            "kyujo_rev1": shell("Kyujo", "android_us_rev1"),
            "kyujo_rev2": shell("Kyujo", "android_us_rev2"),
            "kyujo0": shell("Kyujo0", "android"),
        }
        k2dir, k2target = games / "kyujo2/build" / ("game-android" if abi == "arm64-v8a" else "game-android-" + abi), "Kyujo2"
    elif t == "switch":
        tools = ["--ld", str(dkp / "aarch64-none-elf-ld"), "--objcopy", str(dkp / "aarch64-none-elf-objcopy"), "--nm", str(dkp / "aarch64-none-elf-nm")]
        stadium = {
            "kyujo": games / "Kyujo/build/switch",
            "kyujo_rev1": games / "Kyujo/build/switch_us_rev1",
            "kyujo_rev2": games / "Kyujo/build/switch_us_rev2",
            "kyujo0": games / "Kyujo0/build/switch",
        }
        k2dir, k2target = games / "kyujo2/build/game-switch", "Kyujo2.elf"
    else:
        sys.exit("build_modules: unknown target %s" % t)

    # If a single-revision build was requested (TRILOGY_KYUJO_REVS), only bundle the requested revisions.
    want_revs = os.environ.get("TRILOGY_KYUJO_REVS", "0 1 2").split()
    rev_map = {"0": "kyujo", "1": "kyujo_rev1", "2": "kyujo_rev2"}
    for r, key in rev_map.items():
        if r not in want_revs:
            stadium.pop(key, None)

    switch_hook_owner = next((k for k in ("kyujo", "kyujo_rev1", "kyujo_rev2") if k in stadium and glob.glob(str(stadium[k] / "*.o"))), None)

    for game, d in stadium.items():
        objs = sorted(glob.glob(str(d / "*.o")))
        if not objs:
            print("  %s: no objects in %s (not built)" % (game, d))
            continue
        if t == "windows":
            renamed = windows_rename(game, objs, out, tools[5], tools[3])
            print("module %s: %d objects, %d names renamed, linked directly (%s.objects.txt)" % (game, len(objs), renamed, game))
            continue
        extra = []
        if t.startswith("android-"):
            if game == "kyujo0":
                extra += ["--keep-prefix", "Java_org_kyujo0_"]
            else:
                # Rename Kyujo's 3 JNI hooks so Rev 0, Rev 1 and Rev 2 coexist; modules.c dispatches Java_org_kyujo_*.
                extra += [
                    "--redefine", "Java_org_kyujo_app_TouchOverlay_nativeTouch=trilogy_%s_jni_touch" % game,
                    "--redefine", "Java_org_kyujo_app_TouchOverlay_nativeActive=trilogy_%s_jni_active" % game,
                    "--redefine", "Java_org_kyujo_app_GameActivity_nativeGbPicked=trilogy_%s_jni_gbpicked" % game,
                ]
        if t == "switch" and game == switch_hook_owner:
            extra += ["--keep", "__libnx_exception_handler", "--keep", "__libnx_initheap", "--keep", "__nx_applet_exit_mode"]
        print(run(mm + ["--game", game] + tools + extra + ["--out", str(out / (game + ".o"))] + objs, "module " + game).strip())

    if not (k2dir / "build.ninja").exists():
        print("  kyujo2: not built for %s" % t)
        return 0
    env = dict(os.environ, PATH=str(k2tools) + os.pathsep + os.environ.get("PATH", ""))
    objs, libs, wraps = link_inputs(k2dir, k2target, env)
    if t == "windows":
        d = out / "kyujo2"
        d.mkdir()
        listing = []
        for o in objs:
            name = os.path.relpath(o, k2dir / "CMakeFiles" / "Kyujo2.dir").replace("/", "_")
            dest = d / name
            if os.path.basename(o) == "trace.cpp.obj":       # Kyujo2's Windows entry point
                run([tools[3], "--redefine-sym", "WinMain=trilogy_kyujo2_winmain", o, str(dest)], "rename WinMain")
            else:
                shutil.copy2(o, dest)
            listing.append(str(dest))
        (out / "kyujo2.objects.txt").write_text("\n".join(listing + libs) + "\n")
        print("module kyujo2: %d objects and %d libraries, linked directly (kyujo2.objects.txt)" % (len(objs), len(libs)))
        return 0
    extra = ["--ld-arg=" + w for w in wraps]
    if t.startswith("android-"):
        extra += ["--keep-prefix", "Java_org_kyujo2_"]
    if t == "switch":
        extra += ["--keep-std-weak"]
    print(run(mm + ["--game", "kyujo2"] + tools + extra + ["--out", str(out / "kyujo2.o")] + objs + libs, "module kyujo2").strip()[:160])
    return 0


def windows_rename(game, objs, out, nm, objcopy):
    defined = set()
    entry = None
    for o in objs:
        for line in run([nm, "--defined-only", "-g", o], "nm " + o).splitlines():
            parts = line.split()
            if len(parts) >= 3:
                defined.add(parts[-1])
    for e in ("SDL_main", "main"):
        if e in defined:
            entry = e
            break
    if not entry:
        sys.exit("build_modules: %s has no entry point (SDL_main or main)" % game)
    mapping = out / (game + ".rename.txt")
    with open(mapping, "w") as f:
        for name in sorted(defined):
            f.write("%s %s\n" % (name, ("trilogy_%s_main" % game) if name == entry else ("trilogy_%s__%s" % (game, name))))
    d = out / game
    d.mkdir(exist_ok=True)
    listing = []
    for o in objs:
        dest = d / os.path.basename(o)
        run([objcopy, "--redefine-syms=" + str(mapping), o, str(dest)], "rename in " + o)
        listing.append(str(dest))
    (out / (game + ".objects.txt")).write_text("\n".join(listing) + "\n")
    return len(defined)


if __name__ == "__main__":
    sys.exit(main())
