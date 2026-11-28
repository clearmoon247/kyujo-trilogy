#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Packs the trilogy's program (the menu and the three games in one) into one folder per system (called by build.sh).

    dist/KyujoTrilogy-<System>/
        KyujoTrilogy[.exe]  the program: the menu and all three games in one (Android: one app, Switch: one .nro)
        lib/                         Linux: SDL2 and the other libraries it brings along
        roms/                        a place for the player's game files
        trilogy-default.cfg          first-start settings: where the game files were when this was built
        README.txt, LICENSE, NOTICE.md, THIRD-PARTY.md, licenses/

Linux also gets a .tar.gz of that folder and a single-file AppImage; Windows a .zip.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

GAMES = {  # id: (repo dir under .work/games, program name)
    "kyujo": ("Kyujo", "kyujo"),
    "kyujo0": ("Kyujo0", "kyujo0"),
    "kyujo2": ("kyujo2", "Kyujo2"),
}
SHA = {
    "ed7bef5a306f88c0a6e96b15e71fee2ef32058f3": "kyujo",   # Pokemon Stadium (USA) Rev 0
    "488bb6d112427823d77fcecdd9297fd86875263d": "kyujo",   # Pokemon Stadium (USA) Rev 1
    "0d3b1d740c6ee6da6923550bf24ad827262fd8c0": "kyujo",   # Pokemon Stadium (USA) Rev 2
    "8bc8d2ff7df25b26bd0c353d2adfe83e4e3a7a87": "kyujo0",
    "d8343e69a7dc63b869cf6361d87cde64444281d3": "kyujo2",
}


def say(*a):
    print("  ", *a)


def z64_sha1(path):
    d = bytearray(path.read_bytes())
    if d[:2] == b"\x37\x80":
        d[0::2], d[1::2] = d[1::2], d[0::2]
    elif d[:2] == b"\x40\x12":
        for i in range(0, len(d), 4):
            d[i:i + 4] = d[i:i + 4][::-1]
    return hashlib.sha1(d).hexdigest()


def find_roms(folder):
    found = {}
    if not folder:
        return found
    for p in sorted(Path(folder).rglob("*")):
        if p.is_file() and p.suffix.lower() in (".z64", ".n64", ".v64") and p.stat().st_size in (16 << 20, 32 << 20, 64 << 20):
            g = SHA.get(z64_sha1(p))
            if g and g not in found:
                found[g] = p
    return found


def windows_path(p):
    """A WSL path /mnt/c/... as C:\\...; None for a path Windows cannot see."""
    m = re.match(r"^/mnt/([a-zA-Z])(/.*)?$", str(p))
    if not m:
        return None
    return m.group(1).upper() + ":" + (m.group(2) or "\\").replace("/", "\\")


def install(src, dst, mode=0o755, strip=None):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)
    os.chmod(dst, mode)
    if strip:
        subprocess.run([strip, "--strip-debug", str(dst)], check=False)


def docs(root, work, out, crlf):
    licenses = out / "licenses"
    licenses.mkdir(parents=True, exist_ok=True)
    for name in ("LICENSE", "NOTICE.md", "THIRD-PARTY.md"):
        shutil.copy2(root / name, out / name)
    for gid, (repo, _) in GAMES.items():
        for name in ("LICENSE", "NOTICE.md", "THIRD-PARTY.md"):
            src = work / "games" / repo / name
            if src.exists():
                shutil.copy2(src, licenses / f"{repo}-{name}")
    k2 = work / "games" / "kyujo2" / ".work"
    for src, name in ((k2 / "N64ModernRuntime" / "COPYING", "N64ModernRuntime-COPYING"), (k2 / "N64Recomp" / "LICENSE", "N64Recomp-LICENSE")):
        if src.exists():
            shutil.copy2(src, licenses / name)
    text = (root / "packaging" / "README.txt").read_text()
    if crlf:
        text = text.replace("\r\n", "\n").replace("\n", "\r\n")
    (out / "README.txt").write_text(text, newline="")


def default_cfg(out, roms, found, to_windows):
    lines = ["# First-start settings written when this package was built. The launcher copies them into trilogy.cfg once.\n"]
    if roms:
        folder = windows_path(roms) if to_windows else str(roms)
        if folder:
            lines.append(f"rom_dir={folder}\n")
        for gid, p in found.items():
            path = windows_path(p) if to_windows else str(p)
            if path:
                lines.append(f"rom_{gid}={path}\n")
    (out / "trilogy-default.cfg").write_text("".join(lines), newline="\r\n" if to_windows else "\n")


def bundled_libs(binary, sysroot):
    """The libraries of `binary` that come from the build's sysroot (not every system has them), and SDL2 always."""
    env = dict(os.environ)
    if sysroot and sysroot.is_dir():
        extra = f"{sysroot}/lib/x86_64-linux-gnu:{sysroot}/lib/x86_64-linux-gnu/pulseaudio"
        env["LD_LIBRARY_PATH"] = extra + (":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")
    res = subprocess.run(["ldd", str(binary)], capture_output=True, text=True, env=env)
    libs = {}
    for line in res.stdout.splitlines():
        m = re.match(r"\s*(\S+) => (/\S+)", line)
        if m and ((sysroot and sysroot.is_dir() and m.group(2).startswith(str(sysroot) + "/")) or m.group(1) == "libSDL2-2.0.so.0"):
            libs[m.group(1)] = Path(m.group(2))
    return libs


def package_linux(root, work, roms, found, kyujo2):
    """The one program (the menu and the three games) with the libraries it brings along."""
    out = root / "dist" / "KyujoTrilogy-Linux"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    sysroot = work / "games" / "kyujo2" / ".work" / "sysroot" / "usr"
    program = root / "build" / "trilogy-linux" / "KyujoTrilogy"
    install(program, out / "KyujoTrilogy", strip="strip")
    libs = bundled_libs(program, sysroot)
    for soname, path in libs.items():
        install(path, out / "lib" / soname, mode=0o644)
    (out / "roms").mkdir()
    shutil.copy2(root / "packaging" / "icon.png", out / "icon.png")
    (out / "KyujoTrilogy.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=Pokemon Stadium Trilogy\nComment=Pokemon Stadium 0, Pokemon Stadium and Pokemon Stadium 2 from your own game files\n"
        "Exec=KyujoTrilogy\nIcon=kyujo-trilogy\nCategories=Game;\nTerminal=false\n")
    docs(root, work, out, crlf=False)
    default_cfg(out, roms, found, to_windows=False)
    say("Linux folder:", out.relative_to(root), "- one program (%d MB) + %d libraries" % ((out / "KyujoTrilogy").stat().st_size >> 20, len(libs)))
    tgz = root / "dist" / "KyujoTrilogy-Linux.tar.gz"
    with tarfile.open(tgz, "w:gz") as t:
        t.add(out, arcname=out.name)
    say("archive:", tgz.relative_to(root))
    appimage(root, work, out)


def appimage(root, work, folder):
    runtime = work / "games" / "kyujo2" / ".work" / "packages" / "appimage-runtime-x86_64"
    mksquashfs = shutil.which("mksquashfs")
    if not runtime.exists() or not mksquashfs:
        say("AppImage skipped:", "no AppImage runtime" if not runtime.exists() else "mksquashfs is not installed (sudo apt install squashfs-tools)")
        return
    stage = root / "build" / "AppDir"
    shutil.rmtree(stage, ignore_errors=True)
    shutil.copytree(folder, stage / "usr" / "bin", symlinks=True)
    shutil.copy2(root / "packaging" / "icon.png", stage / "kyujo-trilogy.png")
    shutil.copy2(root / "packaging" / "icon.png", stage / ".DirIcon")
    (stage / "kyujo-trilogy.desktop").write_text((folder / "KyujoTrilogy.desktop").read_text())
    apprun = stage / "AppRun"
    apprun.write_text('#!/bin/sh\nHERE="$(dirname "$(readlink -f "$0")")"\nexec "$HERE/usr/bin/KyujoTrilogy" "$@"\n')
    apprun.chmod(0o755)
    sq = root / "build" / "trilogy.squashfs"
    subprocess.run([mksquashfs, str(stage), str(sq), "-noappend", "-root-owned", "-comp", "zstd", "-quiet"], check=True)
    out = root / "dist" / "KyujoTrilogy-x86_64.AppImage"
    with open(out, "wb") as f:
        f.write(runtime.read_bytes())
        f.write(sq.read_bytes())
    out.chmod(0o755)
    sq.unlink()
    say("AppImage:", out.relative_to(root))


def package_windows(root, work, roms, found, kyujo2):
    """The one program (the menu and the three games; SDL is linked in: no DLL next to it)."""
    out = root / "dist" / "KyujoTrilogy-Windows"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    strip = shutil.which("x86_64-w64-mingw32-strip")
    install(root / "build" / "trilogy-windows" / "KyujoTrilogy.exe", out / "KyujoTrilogy.exe", strip=strip)
    (out / "roms").mkdir()
    docs(root, work, out, crlf=True)
    default_cfg(out, roms, found, to_windows=True)
    say("Windows folder:", out.relative_to(root), "- one program (%d MB)" % ((out / "KyujoTrilogy.exe").stat().st_size >> 20))
    zpath = root / "dist" / "KyujoTrilogy-Windows.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(out.rglob("*")):
            z.write(f, Path(out.name) / f.relative_to(out))
    say("archive:", zpath.relative_to(root))


def package_switch(root, work, kyujo2):
    """dist/KyujoTrilogy-Switch/switch/kyujo_trilogy/KyujoTrilogy.nro: the one program (the menu and the three games)."""
    out = root / "dist" / "KyujoTrilogy-Switch"
    shutil.rmtree(out, ignore_errors=True)
    app = out / "switch" / "kyujo_trilogy"
    (app / "roms").mkdir(parents=True)
    shutil.copy2(root / "build" / "launcher-switch" / "KyujoTrilogy.nro", app / "KyujoTrilogy.nro")
    (app / "roms" / "PUT-YOUR-GAME-FILES-HERE.txt").write_text(
        "Put your own game files here: Pokemon Stadium (Japan), Pokemon Stadium (USA), Pokemon Stadium 2 (USA) (.z64, .n64 or .v64),\n"
        "and your Pokemon Game Boy games (.gb, .gbc) with their .sav files for the Transfer Pak.\n")
    docs(root, work, out, crlf=False)
    say("Switch folder:", out.relative_to(root), "- one program (%d MB)" % ((app / "KyujoTrilogy.nro").stat().st_size >> 20))
    zpath = root / "dist" / "KyujoTrilogy-Switch.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(out.rglob("*")):
            z.write(f, f.relative_to(out))
    say("archive:", zpath.relative_to(root), "(unzip it onto the SD card)")


def package_android(root, work, kyujo2):
    """dist/KyujoTrilogy-Android.apk: one app, whose one library (libtrilogy.so, per ABI) holds the menu and the games (tools/android_apk.py)."""
    (root / "dist").mkdir(parents=True, exist_ok=True)
    games = work / "games"
    kw = work / "kyujo-work" / "tools"
    args = [sys.executable, "-I", str(root / "tools" / "android_apk.py"), "--root", str(root), "--games", str(games),
            "--sdk", str(kw / "android-sdk"), "--r8", str(kw / "r8-8.13.19.jar"), "--sdl", str(kw / "src" / "SDL"),
            "--out", str(root / "dist" / "KyujoTrilogy-Android.apk"), "--keystore", str(work / "trilogy-android.jks")]
    for abi in ("arm64-v8a", "x86_64"):
        sdl = games / "Kyujo" / "build" / "android" / ("sdl-" + abi) / "libSDL2.so"
        if not sdl.exists():
            sdl = games / "Kyujo" / "build" / "android-app" / ("sdl-" + abi) / "libSDL2.so"
        args += ["--sdl-lib", "%s=%s" % (abi, sdl), "--lib", "%s:trilogy=%s" % (abi, root / "build" / "launcher-android" / abi / "libtrilogy.so")]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(r.stdout + r.stderr)
    say(r.stdout.strip())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("target", choices=["linux", "windows", "android", "switch"])
    ap.add_argument("--root", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    ap.add_argument("--roms", type=Path)
    ap.add_argument("--kyujo2", action="store_true")
    a = ap.parse_args()
    found = find_roms(a.roms)
    if a.target == "linux":
        package_linux(a.root, a.work, a.roms, found, a.kyujo2)
    elif a.target == "windows":
        package_windows(a.root, a.work, a.roms, found, a.kyujo2)
    elif a.target == "android":
        package_android(a.root, a.work, a.kyujo2)
    else:
        package_switch(a.root, a.work, a.kyujo2)


if __name__ == "__main__":
    sys.exit(main())
