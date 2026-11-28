#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds Pokemon Stadium Trilogy for Linux (folder, .tar.gz and single-file AppImage).
# Usage:
#   ./build-linux.sh --roms ~/path/to/your/roms
#   ./build-linux.sh                             (uses ./roms/ or your last --roms folder)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
exec bash ./build.sh linux "$@"
