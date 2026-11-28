<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Quick reference: building and testing Linux, Android, and Switch

On Linux or inside WSL, open a terminal in the repository root:

```bash
cd ~/kyujo_trilogy
```

The ROM folder from your last build is remembered in `.work/roms-folder.txt` (or place ROMs in `./roms/`, or pass `--roms "<folder>"`).

## Build commands

| Platform | Command | First run / incremental |
|---|---|---|
| Linux (folder + `.tar.gz` + `.AppImage`) | `./build-linux.sh` | ~20 min / a few minutes |
| Windows (folder + `.zip`) | `./build-windows.sh` | ~20 min / a few minutes |
| Android (`.apk`, `arm64-v8a` + `x86_64`) | `./build-android.sh` | 30–90 min / ~15 min |
| Nintendo Switch (`.nro` + SD `.zip`) | `./build-switch.sh` | 30–90 min / ~15 min |
| All four platforms | `./build.sh all` | — |
| Windows GitHub Release setup kit | `python3 tools/package_windows_setup.py --out dist/KyujoTrilogy-Setup-Windows.zip` | ~2 seconds |

Add `--install-deps` on Debian/Ubuntu/WSL to install missing build packages automatically. Logs for every step are written to `.work/logs/<step>.log`.

## Quick checks

**Linux**
```bash
dist/KyujoTrilogy-Linux/KyujoTrilogy --version
dist/KyujoTrilogy-Linux/KyujoTrilogy
```
Logs are written to `dist/KyujoTrilogy-Linux/saves/<kyujo|kyujo0|kyujo2>/`.

**Android** (device with USB debugging, or emulator)
```bash
ADB=.work/kyujo-work/tools/android-sdk/platform-tools/adb
$ADB install -r dist/KyujoTrilogy-Android.apk
$ADB logcat -d | grep -iE "kyujo|trilogy|SDL" | tail -50 > android-log.txt
```
Open **Kyujo Trilogy** on the device. Use **Settings → Stadium saves folder** to sync saves with a user-chosen folder on device storage.

**Nintendo Switch**
Unzip `dist/KyujoTrilogy-Switch.zip` onto the root of the SD card, copy your ROMs and Game Boy saves into `switch/kyujo_trilogy/roms/`, and start **Kyujo Trilogy** from the Homebrew Menu in title-takeover mode (hold **R** while launching any game). Logs and saves live in `switch/kyujo0/`, `switch/kyujo/`, and `switch/Kyujo2/`.
