#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds Pokemon Stadium Trilogy for Nintendo Switch homebrew (.nro + SD-card .zip).
# Usage:
#   ./build-switch.sh --roms ~/path/to/your/roms
#   ./build-switch.sh                            (uses ./roms/ or your last --roms folder)
#
# Optional: KYUJO_YES=1 answers yes to installing devkitPro if it is not installed yet.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
exec bash ./build.sh switch "$@"
