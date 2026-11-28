#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
#
# Builds the Kyujo0 Android app. One command:   ./build-android.sh
#
# It fetches and builds the tools it needs (once, into .work), compiles the game, and writes build/Kyujo0-Android.apk.
# The first run takes 30 to 90 minutes and downloads about 2 GB; later runs only rebuild the game (about 20 minutes).
# Your ROM is not needed to build; you choose it in the app.
#
# Needs a Linux PC (or WSL) and, on Debian / Ubuntu, this one-time install:
#   sudo apt install git clang lld llvm cmake ninja-build make python3 python3-pil unzip curl default-jdk-headless
# Settings (all optional): KYUJO_DECOMP=<decompilation folder or zip>  KYUJO_WORK=<tool folder>  KYUJO_JOBS=<n>  KYUJO_YES=1 (accept the Android licence)
# The English text table (assets/kyujo0-en.loc) is carried in the app. KYUJO_BUNDLE_LOC=<file> uses another table, KYUJO_BUNDLE_LOC= (empty) none.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/tools/build-lib.sh"
STEP_TOTAL=5

step "Checking the tools"
need git clang llvm-ar llvm-nm llvm-ranlib cmake ninja make python3 java javac keytool unzip curl
check_clang; check_python_pil
# The English text table of the repository is carried by default; KYUJO_BUNDLE_LOC=<other file> uses another one, KYUJO_BUNDLE_LOC= (empty) none.
KYUJO_BUNDLE_LOC="${KYUJO_BUNDLE_LOC-$REPO/assets/kyujo0-en.loc}"
bundle_args=()
if [ -n "${KYUJO_BUNDLE_LOC:-}" ]; then
    [ -f "$KYUJO_BUNDLE_LOC" ] && [ -r "$KYUJO_BUNDLE_LOC" ] && [ -s "$KYUJO_BUNDLE_LOC" ] \
        || fail "KYUJO_BUNDLE_LOC must name a readable, non-empty English text table"
    bundle_args=(--bundle "$KYUJO_BUNDLE_LOC:assets/kyujo0-en.loc")
fi
note "all found; using $JOBS parallel jobs"

step "Getting the decompilation (the game's source code, by Team Hippodrome)"
ensure_decomp

step "Preparing the WebAssembly tools (first time only)"
ensure_wasi_sysroot; ensure_wabt; ensure_binaryen

step "Preparing the Android tools (first time only)"
ensure_android

step "Building the app"
build_wasm android --define HOST_SHELL_PICKER
note "building the app (about 15 minutes)"
python3 "$REPO/tools/android/build_apk.py" --sdk "$ANDROID_SDK" --ndk "$ANDROID_NDK" --sdl "$SDL_SRC" --wasm "$BUILD/android-opt.wasm" --wabt "$WABT" \
    --out "$BUILD/android-app" --abis arm64-v8a x86_64 --jobs "$JOBS" --d8-jar "$R8_JAR" "${bundle_args[@]}" > "$LOG/apk.log" 2>&1 \
    || { tail -n 25 "$LOG/apk.log" >&2; fail "building the app failed; the whole log is $LOG/apk.log"; }
cp "$BUILD/android-app/kyujo0-android.apk" "$BUILD/Kyujo0-Android.apk"

cat <<DONE

Done: build/Kyujo0-Android.apk
  Copy it to your phone and open it (allow "install unknown apps" for the app you open it from, if Android asks), or with a cable:
      adb install build/Kyujo0-Android.apk
  Then open Kyujo0, tap "Choose the game ROM", pick your game file, and tap Play.
This app contains the game's code: it is for you; do not share it (see NOTICE.md).
DONE
