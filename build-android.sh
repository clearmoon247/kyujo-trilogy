#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds Pokemon Stadium Trilogy for Android (arm64-v8a + x86_64 APK).
# Usage:
#   ./build-android.sh --roms ~/path/to/your/roms
#   ./build-android.sh                           (uses ./roms/ or your last --roms folder)
#
# Optional: KYUJO_YES=1 accepts the Android SDK licence non-interactively.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
exec bash ./build.sh android "$@"
