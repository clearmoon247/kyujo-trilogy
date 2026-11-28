#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Builds the Android app of Pokemon Stadium Trilogy: one .apk with the trilogy's menu and the three games (called by build.sh).

The games are built by their own scripts; this takes their native libraries and their Java code and puts everything in one app, without Gradle
(aapt2, javac, d8, zipalign and apksigner, as the games' own scripts do):

    lib/<abi>/libSDL2.so       SDL 2.32.10
    lib/<abi>/libtrilogy.so    the trilogy's program: the menu and all three games, each game one module (tools/make_module.py)
    classes.dex                SDL's Java layer, the menu's activity and the games' own activities (org.kyujo.app, org.kyujo0.app,
                               org.kyujo2.game), with three small changes for the trilogy, made here on copies:
                                 - every game screen runs libtrilogy.so (the menu passes --game <id>)
                                 - a game takes its arguments (ROM, folder) from the menu when the menu starts it ("trilogyArgs")
                                 - Kyujo2's Restart goes back through the menu, which starts the game again
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

TRILOGY_ARGS = '''        String[] trilogy = getIntent() != null ? getIntent().getStringArrayExtra("trilogyArgs") : null;   // started by Pokemon Stadium Trilogy's menu
        if (trilogy != null) return trilogy;
'''


def run(cmd, what, cwd=None):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("%s failed:\n%s\n%s" % (what, r.stdout[-3000:], r.stderr[-3000:]))
    return r.stdout


def edit(path, old, new):
    text = path.read_text(encoding="utf-8")
    if old not in text:
        sys.exit("android_apk: %s: expected text not found:\n%s" % (path, old))
    path.write_text(text.replace(old, new, 1), encoding="utf-8")


def stage_java(a, java):
    shutil.rmtree(java, ignore_errors=True)
    def put(src_glob, pkg_dir):
        d = java / pkg_dir
        d.mkdir(parents=True, exist_ok=True)
        files = glob.glob(src_glob)
        if not files:
            sys.exit("android_apk: no Java files at %s" % src_glob)
        for f in files:
            shutil.copy2(f, d)
    games = Path(a.games)
    put(os.path.join(a.sdl, "android-project/app/src/main/java/org/libsdl/app/*.java"), "org/libsdl/app")
    put(str(games / "Kyujo/android/java/org/kyujo/app/*.java"), "org/kyujo/app")
    put(str(games / "Kyujo0/android/java/org/kyujo0/app/*.java"), "org/kyujo0/app")
    put(str(games / "kyujo2/packaging/android/*.java"), "org/kyujo2/game")
    put(str(Path(a.root) / "android/java/org/stadiumtrilogy/app/*.java"), "org/stadiumtrilogy/app")
    # Kyujo2's build writes this class for its region (tools/package-android.sh)
    (java / "org/kyujo2/game/Cartridge.java").write_text(
        'package org.kyujo2.game;\nfinal class Cartridge {\n    static final String GAME = "Pokémon Stadium 2 (USA)";\n'
        '    static final String SHA1 = "d8343e69a7dc63b869cf6361d87cde64444281d3";\n    static final String FILE = "stadium2-us.z64";\n'
        '    static final String LEGACY_FILE = "Kyujo2-US.z64";\n}\n', encoding="utf-8")
    # the trilogy's changes, on these copies only
    for pkg in ("org/kyujo/app", "org/kyujo0/app"):
        g = java / pkg / "GameActivity.java"
        edit(g, 'return new String[] { "SDL2", "main" };', 'return new String[] { "SDL2", "trilogy" };')
        edit(g, '    protected String[] getArguments() {\n', '    protected String[] getArguments() {\n' + TRILOGY_ARGS)
    g = java / "org/kyujo2/game/Game.java"
    edit(g, 'return new String[] { "SDL2", "Kyujo2" };', 'return new String[] { "SDL2", "trilogy" };')
    edit(g, '    protected String[] getArguments() {\n', '    protected String[] getArguments() {\n' + TRILOGY_ARGS)
    text = g.read_text(encoding="utf-8")
    m = re.search(r"    public void restartGame\(\) \{.*?\n    \}\n", text, re.S)
    if not m:
        sys.exit("android_apk: Kyujo2 Game.restartGame not found")
    g.write_text(text[:m.start()] + '''    public void restartGame() {
        runOnUiThread(() -> {
            if (getIntent() != null && getIntent().hasExtra("trilogyArgs")) {   // Pokemon Stadium Trilogy: its menu starts the game again
                setResult(RESULT_FIRST_USER);
                finish();
                return;
            }
            Intent restart = new Intent(this, ImportRom.class);
            restart.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
            restart.putExtra("restartGame", true);
            startActivity(restart);
            finish();
        });
    }
''' + text[m.end():], encoding="utf-8")


def build_dex(a, java, out, android_jar):
    cls = out / "classes"
    shutil.rmtree(cls, ignore_errors=True)
    cls.mkdir(parents=True)
    sources = [str(p) for p in java.rglob("*.java")]
    run(["javac", "--release", "8", "-Xlint:-options", "-nowarn", "-encoding", "UTF-8", "-cp", android_jar, "-d", str(cls)] + sources, "javac")
    dex = out / "dex"
    shutil.rmtree(dex, ignore_errors=True)
    dex.mkdir()
    classes = [str(p) for p in cls.rglob("*.class")]
    run(["java", "-cp", a.r8, "com.android.tools.r8.D8", "--release", "--min-api", "24", "--lib", android_jar, "--output", str(dex)] + classes, "d8")
    return dex / "classes.dex"


def make_icons(root, res):
    from PIL import Image, ImageDraw
    src = Image.open(Path(root) / "packaging" / "icon-source.jpeg").convert("RGB")
    for dpi, px in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        d = res / ("mipmap-" + dpi)
        d.mkdir(parents=True, exist_ok=True)
        img = src.resize((px, px), Image.LANCZOS).convert("RGBA")
        mask = Image.new("L", (px * 4, px * 4), 0)
        ImageDraw.Draw(mask).rounded_rectangle([0, 0, px * 4 - 1, px * 4 - 1], int(px * 4 * 0.18), fill=255)
        img.putalpha(mask.resize((px, px), Image.LANCZOS))
        img.save(d / "ic_launcher.png", optimize=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--games", required=True, help=".work/games")
    ap.add_argument("--sdk", required=True)
    ap.add_argument("--r8", required=True)
    ap.add_argument("--sdl", required=True, help="SDL 2.32 source (for its Java layer)")
    ap.add_argument("--sdl-lib", action="append", default=[], metavar="ABI=PATH")
    ap.add_argument("--lib", action="append", default=[], metavar="ABI:NAME=PATH", help="a native library to carry (lib<name>.so)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--keystore", required=True)
    ap.add_argument("--version", default="0.9.0")
    ap.add_argument("--version-code", type=int, default=20)
    a = ap.parse_args()

    work = Path(a.root) / "build" / "android-apk"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    bt = os.path.join(a.sdk, "build-tools", "34.0.0")
    android_jar = os.path.join(a.sdk, "platforms", "android-34", "android.jar")
    strip = glob.glob(os.path.join(a.sdk, "ndk", "*", "toolchains", "llvm", "prebuilt", "linux-x86_64", "bin", "llvm-strip"))
    for p in (bt, android_jar, a.r8):
        if not os.path.exists(p):
            sys.exit("android_apk: missing %s" % p)

    java = work / "java"
    stage_java(a, java)
    dex = build_dex(a, java, work, android_jar)

    res = work / "res"
    make_icons(a.root, res)
    flat = work / "res.zip"
    run([os.path.join(bt, "aapt2"), "compile", "--dir", str(res), "-o", str(flat)], "aapt2 compile")
    base = work / "base.apk"
    run([os.path.join(bt, "aapt2"), "link", "-o", str(base), "-I", android_jar, "--manifest", os.path.join(a.root, "android", "AndroidManifest.xml"),
         "--min-sdk-version", "24", "--target-sdk-version", "34", "--version-code", str(a.version_code), "--version-name", a.version,
         "-R", str(flat), "--auto-add-overlay"], "aapt2 link")

    libs = {}                                       # zip path -> file
    for spec in a.sdl_lib:
        abi, path = spec.split("=", 1)
        libs["lib/%s/libSDL2.so" % abi] = path
    for spec in a.lib:
        abi_name, path = spec.split("=", 1)
        abi, name = abi_name.split(":", 1)
        libs["lib/%s/lib%s.so" % (abi, name)] = path
    unsigned = work / "unsigned.apk"
    with zipfile.ZipFile(base) as zin, zipfile.ZipFile(unsigned, "w", zipfile.ZIP_DEFLATED) as z:
        for info in zin.infolist():
            z.writestr(info, zin.read(info.filename), compress_type=zipfile.ZIP_STORED if info.filename == "resources.arsc" else zipfile.ZIP_DEFLATED)
        z.write(dex, "classes.dex")
        for zpath, path in sorted(libs.items()):
            src = path
            if strip:
                src = str(work / (zpath.replace("/", "_")))
                run([strip[0], "--strip-debug", "-o", src, path], "strip " + zpath)
            z.write(src, zpath)
    aligned = work / "aligned.apk"
    run([os.path.join(bt, "zipalign"), "-f", "-p", "4", str(unsigned), str(aligned)], "zipalign")
    if not os.path.exists(a.keystore):
        run(["keytool", "-genkeypair", "-keystore", a.keystore, "-storepass", "android", "-keypass", "android", "-alias", "trilogy",
             "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Pokemon Stadium Trilogy local build"], "keytool")
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    run([os.path.join(bt, "apksigner"), "sign", "--ks", a.keystore, "--ks-pass", "pass:android", "--key-pass", "pass:android",
         "--ks-key-alias", "trilogy", "--v4-signing-enabled", "false", "--out", a.out, str(aligned)], "apksigner sign")
    run([os.path.join(bt, "apksigner"), "verify", a.out], "apksigner verify")
    print("built %s (%d MB): %s" % (a.out, os.path.getsize(a.out) >> 20, ", ".join(sorted(libs))))


if __name__ == "__main__":
    sys.exit(main())
