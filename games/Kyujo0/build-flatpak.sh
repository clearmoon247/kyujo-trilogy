#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Dan B. Cooper
#
# Builds Kyujo0 for Linux as a Flatpak bundle. One command:   ./build-flatpak.sh
# It runs ./build-linux.sh first, then packs the program into build/Kyujo-x86_64.flatpak. Your ROM is not inside.
# One-time install:   sudo apt install flatpak flatpak-builder      (the runtime is fetched from Flathub, per user, no sudo)
# Settings (all optional): the same as build-linux.sh (KYUJO_DECOMP, KYUJO_WORK).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
WORK="${KYUJO_WORK:-$PWD/.work}"
fail() { echo; echo "Kyujo0 build stopped: $*" >&2; exit 1; }
for t in flatpak flatpak-builder python3; do command -v "$t" >/dev/null 2>&1 || fail "'$t' is not installed. On Debian/Ubuntu: sudo apt install flatpak flatpak-builder python3 python3-pil"; done
python3 -c "import PIL" 2>/dev/null || fail "Python's Pillow is missing: sudo apt install python3-pil"

bash ./build-linux.sh
F=tools/linux/flatpak
STAGE="$WORK/flatpak/stage"; rm -rf "$WORK/flatpak"; mkdir -p "$STAGE"
cp build/linux32/kyujo0 "$STAGE/kyujo"; cp build/linux32/kyujo0_probe "$STAGE/kyujo_probe"
cp $F/kyujo-flatpak $F/org.kyujo0.Kyujo.desktop $F/org.kyujo0.Kyujo.metainfo.xml LICENSE NOTICE.md "$STAGE/"
python3 -c "from PIL import Image; Image.open('assets/icon.jpg').convert('RGB').resize((256,256)).save('$STAGE/kyujo.png')"
cp $F/org.kyujo0.Kyujo.yml "$WORK/flatpak/"

echo "== Making the Flatpak (the runtime, about 600 MB, is fetched from Flathub the first time)"
flatpak --user remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
( cd "$WORK/flatpak" && flatpak-builder --user --force-clean --install-deps-from=flathub --repo=repo builddir org.kyujo0.Kyujo.yml ) \
    || fail "flatpak-builder failed; the message above says why"
flatpak build-bundle "$WORK/flatpak/repo" build/Kyujo-x86_64.flatpak org.kyujo0.Kyujo

cat <<DONE

Done: build/Kyujo-x86_64.flatpak
  Install:  flatpak install --user build/Kyujo-x86_64.flatpak     Run:  flatpak run org.kyujo0.Kyujo
  Put your game file (.z64 / .n64 / .v64) in ~/.var/app/org.kyujo0.Kyujo/data/Kyujo (or Downloads / Documents).
This program contains the game's code: it is for you; do not share it (see NOTICE.md).
DONE
