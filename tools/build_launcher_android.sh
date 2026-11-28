#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Builds the trilogy's Android library: build/launcher-android/<abi>/libtrilogy.so — the menu and every game module found in
# MODULES_PATTERN (build/modules-android-{abi}/<game>.o, tools/make_module.py), linked into one library per ABI.
#   tools/build_launcher_android.sh NDK SDL_SOURCE SDL_LIB_DIR_PATTERN [MODULES_PATTERN]     (patterns contain {abi})
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NDK="$1"; SDL="$2"; SDLLIB="$3"; MODS="${4:-}"
BIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
for abi in arm64-v8a x86_64; do
    case "$abi" in arm64-v8a) tgt=aarch64-linux-android24 ;; x86_64) tgt=x86_64-linux-android24 ;; esac
    out="$ROOT/build/launcher-android/$abi"; mkdir -p "$out"
    lib="${SDLLIB//\{abi\}/$abi}"
    mods=(); defs=()
    if [ -n "$MODS" ]; then
        dir="${MODS//\{abi\}/$abi}"
        for g in kyujo0 kyujo kyujo_rev1 kyujo_rev2 kyujo2; do
            if [ -f "$dir/$g.o" ]; then mods+=("$dir/$g.o"); defs+=("-DTRILOGY_WITH_$(echo $g | tr a-z A-Z)"); fi
        done
    defs+=("-DTRILOGY_KYUJO_REV=${TRILOGY_KYUJO_REV:-0}")      # the release of Pokemon Stadium (USA) built (build.sh)
    fi
    "$BIN/clang++" --target=$tgt -O2 -fPIC -shared -x c -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
        "${defs[@]}" -I"$SDL/include" "$ROOT"/launcher/src/{main,canvas,skin,romfile,titlecard,config,platform,android,modules}.c -x none \
        "${mods[@]}" -static-libstdc++ -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,--build-id=sha1 \
        -L"$lib" -lSDL2 -lEGL -lGLESv3 -llog -landroid -latomic -lm -o "$out/libtrilogy.so"
    echo "$out/libtrilogy.so: ${#mods[@]} game(s)"
done
