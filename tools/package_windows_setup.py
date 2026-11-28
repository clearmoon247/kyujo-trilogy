#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Packages the standalone Windows Setup Kit (KyujoTrilogy-Setup-Windows.zip) for GitHub Releases.

Usage:
    python3 tools/package_windows_setup.py --out dist/KyujoTrilogy-Setup-Windows.zip

What goes inside:
  - Setup.bat                   Double-click entry point (or drag your ROM folder onto it)
  - setup/Setup.ps1             PowerShell 5.1 setup wizard (checks ROMs, sets up WSL, builds & installs)
  - README-SETUP.txt            Plain-English setup instructions
  - setup/BUILD-INFO.txt        Version and commit metadata
  - setup/kit-files.sha256      SHA-256 checksum of every file in the kit
  - app/                        The complete standalone GPL-3.0 source of Pokemon Stadium Trilogy
                                (including bundled games/Kyujo, games/Kyujo0, games/kyujo2)

What is NEVER included (enforced by a safety audit):
  - No ROMs (.z64, .n64, .v64, .gb, .gbc) or save files (.sav, .srm)
  - No decompilation source files (fetched from team-hippodrome during build)
  - No compiled binaries (.exe, .dll, .apk, .nro, .AppImage, .so, .o, .a, .wasm)
  - No .git, .work, build, dist, or editor/scratch directories

Standard library only. Works both in a git checkout and in an unpacked source folder.
"""
import argparse
import hashlib
import os
import re
import subprocess
import sys
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

INCLUDE_DIRS = [
    "android",
    "docs",
    "games",
    "launcher",
    "packaging",
    "patches",
    "tools",
]
INCLUDE_FILES = [
    ".gitignore",
    "BUILDING.md",
    "LICENSE",
    "NOTICE.md",
    "README.md",
    "THIRD-PARTY.md",
    "build.sh",
    "build-linux.sh",
    "build-windows.sh",
    "build-android.sh",
    "build-switch.sh",
    "roms/PUT-YOUR-ROMS-HERE.txt",
]

SKIP_DIR_NAMES = {
    ".git", ".work", "build", "dist", "__pycache__", ".claude", "roms", "saves", "other_projects",
}
FORBIDDEN_SUFFIXES = {
    ".z64", ".n64", ".v64", ".gb", ".gbc", ".sav", ".srm", ".bak",
    ".exe", ".dll", ".apk", ".nro", ".appimage", ".so", ".o", ".a", ".wasm", ".pyc", ".pyo",
    ".jks", ".keystore",
}


def read_version() -> str:
    hdr = ROOT / "launcher" / "src" / "trilogy.h"
    m = re.search(r'#define\s+TRILOGY_VERSION\s+"([^"]+)"', hdr.read_text(encoding="utf-8"))
    return m.group(1) if m else "0.0.0"


def git_commit() -> str:
    try:
        out = subprocess.check_output(
            ["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"],
            stderr=subprocess.DEVNULL, text=True,
        ).strip()
        return out or "uncommitted"
    except Exception:
        return "standalone"


def collect_app_files() -> list[Path]:
    files: list[Path] = []
    for name in INCLUDE_FILES:
        p = ROOT / name
        if p.is_file():
            files.append(p)
    for dname in INCLUDE_DIRS:
        base = ROOT / dname
        if not base.is_dir():
            sys.exit(f"ERROR: required directory missing: {base}")
        for cur, dirs, names in os.walk(base):
            dirs[:] = sorted(d for d in dirs if d not in SKIP_DIR_NAMES)
            for n in sorted(names):
                p = Path(cur) / n
                if p.is_symlink():
                    continue
                if p.suffix.lower() in FORBIDDEN_SUFFIXES:
                    sys.exit(f"SAFETY STOP: forbidden file found in source tree: {p.relative_to(ROOT)}")
                if n == "trilogy.cfg":
                    continue
                files.append(p)
    return sorted(files, key=lambda p: p.relative_to(ROOT).as_posix())


def make_readme(version: str) -> str:
    lines = [
        f"POKEMON STADIUM TRILOGY {version} - WINDOWS SETUP KIT",
        "=" * 72,
        "",
        "This kit builds Pokemon Stadium Trilogy on YOUR computer from the",
        "standalone open-source port files and your own game files. Nothing in",
        "this zip is a ROM, a decompilation file, or a compiled game program.",
        "",
        "WHAT YOU NEED",
        "  - Windows 10 or Windows 11 (64-bit), about 8 GB free disk space,",
        "    and an internet connection for the first build.",
        "  - Your own N64 game files (.z64, .n64 or .v64):",
        "      * Pokemon Stadium (Japan)              [for Stadium 0 in English]",
        "      * Pokemon Stadium (USA) Rev 0, 1 or 2  [for Stadium + menu art]",
        "      * Pokemon Stadium 2 (USA)              [for Stadium 2]",
        "  - Optional: Pokemon Game Boy ROMs (.gb/.gbc) and .sav files for",
        "    GB Tower and Transfer Pak.",
        "",
        "HOW TO INSTALL (3 STEPS)",
        "  1. Unzip this folder to a SHORT path such as C:\\KyujoTrilogy",
        "     (avoid deep paths inside Downloads or OneDrive).",
        "  2. Double-click Setup.bat (or drag your ROMs folder onto Setup.bat).",
        "     Choose your ROMs folder when asked.",
        "  3. Wait for the build to finish (20-40 minutes the first time).",
        "     When it says Done, start 'Play Kyujo Trilogy' from",
        "     this folder (or Game\\KyujoTrilogy.exe).",
        "",
        "NOTES",
        "  - Building all three games (especially Pokemon Stadium 2) uses",
        "    Microsoft's Windows Subsystem for Linux (WSL). Setup.bat checks",
        "    WSL automatically and can install Ubuntu and the required build",
        "    packages for you.",
        "  - If Windows asks to restart after installing WSL, restart, open",
        "    Ubuntu once to create your Linux username/password, and then",
        "    double-click Setup.bat again.",
        "  - The finished game opens in Fullscreen + Widescreen by default",
        "    (press F11 or Alt+Enter, or open Settings with Tab, to change).",
        "  - Your saves and settings stay in Game\\saves\\ and Game\\trilogy.cfg.",
        "",
        "ALSO BUILD OTHER PLATFORMS",
        "  Advanced users can pass -Target to setup\\Setup.ps1 to also build",
        "  Linux, Android (.apk), Switch (.nro), or all four platforms:",
        "    powershell -ExecutionPolicy Bypass -File setup\\Setup.ps1 -Target all",
        "",
        "PROBLEMS",
        "  If Setup stops, it explains what to fix and you can run Setup.bat",
        "  again to continue from where it left off. Logs are saved in:",
        "    work\\logs\\setup.log  and  work\\logs\\build.log",
        "",
        "PLEASE DO NOT SHARE THE BUILT GAME",
        "  This setup kit may be shared freely (GPL-3.0-only), because it",
        "  contains no game content. The KyujoTrilogy.exe built on",
        "  your PC contains compiled game code and is for your own use only",
        "  (see app\\NOTICE.md).",
        "",
    ]
    return "\r\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, type=Path, help="output zip path")
    a = ap.parse_args()

    version = read_version()
    commit = git_commit()
    when = time.strftime("%Y-%m-%d %H:%M:%S %z")
    files = collect_app_files()

    setup_bat = (ROOT / "Setup.bat").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
    setup_ps1 = (ROOT / "setup" / "Setup.ps1").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")

    # Enforce ASCII-only PowerShell 5.1 safety on Setup.bat and Setup.ps1
    for label, blob in (("Setup.bat", setup_bat), ("setup/Setup.ps1", setup_ps1)):
        try:
            blob.decode("ascii")
        except UnicodeDecodeError as e:
            sys.exit(f"ERROR: {label} contains non-ASCII bytes ({e}); Windows PowerShell 5.1 requires plain ASCII")

    a.out.parent.mkdir(parents=True, exist_ok=True)
    manifest: list[str] = []

    with zipfile.ZipFile(a.out, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        def add_bytes(arcname: str, data: bytes, mode: int = 0o644) -> None:
            info = zipfile.ZipInfo(arcname, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (mode & 0xFFFF) << 16
            z.writestr(info, data)
            manifest.append(f"{hashlib.sha256(data).hexdigest()}  {arcname}")

        add_bytes("Setup.bat", setup_bat, 0o755)
        add_bytes("setup/Setup.ps1", setup_ps1, 0o644)
        add_bytes("README-SETUP.txt", make_readme(version).encode("ascii"))
        roms_note = (ROOT / "roms" / "PUT-YOUR-ROMS-HERE.txt").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        add_bytes("roms/PUT-YOUR-ROMS-HERE.txt", roms_note, 0o644)

        for p in files:
            rel = p.relative_to(ROOT).as_posix()
            mode = 0o755 if os.access(p, os.X_OK) else 0o644
            add_bytes("app/" + rel, p.read_bytes(), mode)

        build_info = (
            f"Pokemon Stadium Trilogy - Windows Setup Kit\r\n"
            f"version: {version}\r\n"
            f"commit:  {commit}\r\n"
            f"built:   {when}\r\n"
            f"standalone: yes (Kyujo, Kyujo0 and kyujo2 sources bundled in app/games/)\r\n"
        ).encode("ascii")
        add_bytes("setup/BUILD-INFO.txt", build_info, 0o644)

        manifest_bytes = ("\n".join(manifest) + "\n").encode("ascii")
        info = zipfile.ZipInfo("setup/kit-files.sha256", date_time=(2026, 1, 1, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        z.writestr(info, manifest_bytes)

    size_mb = a.out.stat().st_size / 1e6
    print(f"wrote {a.out} ({size_mb:.2f} MB): version {version}, {len(files)} app files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
