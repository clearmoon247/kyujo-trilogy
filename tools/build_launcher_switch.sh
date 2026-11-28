#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Builds the trilogy for the Nintendo Switch: build/launcher-switch/KyujoTrilogy.nro — one program with the menu (which draws without
# the graphics driver) and every game module found in MODULES (build/modules-switch/<game>.o, tools/make_module.py).
#   tools/build_launcher_switch.sh [DEVKITPRO [MODULES]]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DKP="${1:-${DEVKITPRO:-/opt/devkitpro}}"
MODS="${2:-}"
OUT="$ROOT/build/launcher-switch"
CC="$DKP/devkitA64/bin/aarch64-none-elf-gcc"
[ -x "$CC" ] || { echo "devkitA64 is missing in $DKP" >&2; exit 1; }
mkdir -p "$OUT"
VERSION=$(sed -n 's/#define TRILOGY_VERSION "\(.*\)"/\1/p' "$ROOT/launcher/src/trilogy.h")
ARCH=(-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE)
CFLAGS=(-O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -ffunction-sections
        "${ARCH[@]}" -D__SWITCH__ -I"$DKP/libnx/include" -I"$DKP/portlibs/switch/include")
objs=()
defs=(); mods=()
if [ -n "$MODS" ]; then
    for g in kyujo0 kyujo kyujo_rev1 kyujo_rev2 kyujo2; do
        if [ -f "$MODS/$g.o" ]; then mods+=("$MODS/$g.o"); defs+=("-DTRILOGY_WITH_$(echo $g | tr a-z A-Z)"); fi
    done
    defs+=("-DTRILOGY_KYUJO_REV=${TRILOGY_KYUJO_REV:-0}")      # the release of Pokemon Stadium (USA) built (build.sh)
fi
for s in main canvas skin romfile titlecard config platform modules; do
    "$CC" "${CFLAGS[@]}" "${defs[@]}" -c "$ROOT/launcher/src/$s.c" -o "$OUT/$s.o"
    objs+=("$OUT/$s.o")
done
"$DKP/devkitA64/bin/aarch64-none-elf-g++" -specs="$DKP/libnx/switch.specs" "${ARCH[@]}" -Wl,-Map,"$OUT/launcher.map" "${objs[@]}" "${mods[@]}" \
    -L"$DKP/portlibs/switch/lib" -L"$DKP/libnx/lib" -lSDL2 -lEGL -lGLESv2 -lglapi -ldrm_nouveau -lnx -lm -lpthread -lstdc++ -o "$OUT/KyujoTrilogy.elf"
echo "games built in: ${#mods[@]}"
"$DKP/tools/bin/nacptool" --create "Kyujo Trilogy" "Dan B. Cooper" "$VERSION" "$OUT/launcher.nacp" >/dev/null
python3 -c "
from PIL import Image; import sys
Image.open(sys.argv[1]).convert('RGB').resize((256,256), Image.LANCZOS).save(sys.argv[2], quality=92)" "$ROOT/packaging/icon-source.jpeg" "$OUT/icon.jpg"
"$DKP/tools/bin/elf2nro" "$OUT/KyujoTrilogy.elf" "$OUT/KyujoTrilogy.nro" --icon="$OUT/icon.jpg" --nacp="$OUT/launcher.nacp" >/dev/null
echo "$OUT/KyujoTrilogy.nro"
