#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds Pokemon Stadium Trilogy for Windows (64-bit .exe + .zip) from Linux or WSL.
# On Windows 10/11 you can instead double-click Setup.bat (or download KyujoTrilogy-Setup-Windows.zip).
# Usage:
#   ./build-windows.sh --roms /path/to/your/roms
#   ./build-windows.sh                           (uses ./roms/ or your last --roms folder)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
exec bash ./build.sh windows "$@"
