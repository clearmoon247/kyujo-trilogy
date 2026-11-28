<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Building Pokémon Stadium Trilogy

Pokémon Stadium Trilogy is a **standalone repository** — all three Kyujo port sources (`games/Kyujo`, `games/Kyujo0`, and `games/kyujo2`) are included directly here, so no individual Kyujo GitHub repositories or releases are needed.

Every platform has a straightforward one-step setup:

| Platform | Easiest method | Notes |
|---|---|---|
| [Windows](#windows) | Download `KyujoTrilogy-Setup-Windows.zip` and double-click **`Setup.bat`** | Guides you through ROM selection, WSL setup, and building automatically |
| [Linux](#linux) | `./build-linux.sh --roms <dir>` | Builds folder, `.tar.gz`, and single-file `.AppImage` |
| [Android](#android) | `./build-android.sh --roms <dir>` | Builds `arm64-v8a` + `x86_64` APK (**Kyujo Trilogy**) |
| [Nintendo Switch](#nintendo-switch) | `./build-switch.sh --roms <dir>` | Builds `.nro` + SD-card `.zip` (**Kyujo Trilogy**) |
| All four platforms | `./build.sh all --roms <dir>` | Builds Linux, Windows, Android, and Switch in one run |

Run all Linux/WSL build scripts as your **normal user** (never with `sudo`). The first run downloads the pinned upstream decompilations and build tools into `.work/` (about 6 GB, 20–40 minutes for desktop, 30–90 minutes the first time for Android/Switch); subsequent runs reuse `.work/` and rebuild much faster.

## Your game files

Put your N64 game files in a folder and pass `--roms <folder>` — or simply place them in `./roms/` inside this repository (subfolders are searched automatically). `.z64`, `.n64`, and `.v64` all work; your original files are never modified.

| Game file | Needed at build time? | Needed at play time? |
|---|---|---|
| Pokémon Stadium (Japan) | No | Pokémon Stadium 0 (played in English) |
| Pokémon Stadium (USA) — **Rev 0, Rev 1, or Rev 2** | Yes, for Stadium 2's menu font/wallpaper | Pokémon Stadium & launcher theme |
| Pokémon Stadium 2 (USA) | Yes, for static recompilation | Pokémon Stadium 2 |

All three revisions of **Pokémon Stadium (USA)** are compiled into every build by default and chosen automatically at runtime. If Stadium 2 or Stadium (USA) is missing during the build, Stadium 0 and Stadium still build and Stadium 2 is skipped with a clear message.

---

## Windows

You do not need to type Linux commands by hand:

1. Download **`KyujoTrilogy-Setup-Windows.zip`** from the [latest release](../../releases/latest) (or clone/download this repository) and unzip it to a **short path** such as `C:\KyujoTrilogy` (avoid deep paths inside Downloads or OneDrive).
2. Double-click **`Setup.bat`** (or drag your ROMs folder onto `Setup.bat`).
3. Choose your ROMs folder when asked. `Setup.bat` immediately verifies your ROMs by SHA-1, checks WSL (offering to install Ubuntu in WSL automatically if you don't have it yet), installs any missing Linux build packages, builds `KyujoTrilogy.exe` inside WSL's fast Linux filesystem, and copies it into `Game\`.
4. Launch **`Play Kyujo Trilogy`** from the same folder (or `Game\KyujoTrilogy.exe`).

If Windows asks to restart after installing WSL, restart your PC, open **Ubuntu** from the Start menu once to create your Linux username/password, and double-click `Setup.bat` again.

You can also build the Windows package directly from Linux or WSL with:

```bash
./build-windows.sh --roms /path/to/your/roms
```

For maintainer details and creating the GitHub Release setup zip (`tools/package_windows_setup.py`), see [`docs/windows-setup.md`](docs/windows-setup.md).

---

## Linux

Works on **Ubuntu 24.04+**, **Debian 13+**, **Linux Mint 22+**, **Pop!_OS**, **Fedora 40+**, **Arch / Manjaro**, and **openSUSE** (any 64-bit Linux distro with `clang` 18+):

```bash
./build-linux.sh --install-deps --roms ~/path/to/your/roms
```

`--install-deps` detects your package manager (`apt`, `dnf`, `pacman`, or `zypper`) and installs the needed packages automatically. If you prefer installing manually:

- **Debian / Ubuntu / Mint / Pop!_OS:**
  `sudo apt install build-essential git clang lld llvm cmake ninja-build make python3 python3-venv python3-pil curl unzip patch squashfs-tools libsdl2-dev binutils-mips-linux-gnu`
  *(add `g++-mingw-w64-x86-64-posix` for Windows builds, `default-jdk-headless` for Android, `wget` for Switch)*
- **Fedora:**
  `sudo dnf install gcc git clang lld llvm cmake ninja-build make python3 python3-pillow curl unzip patch squashfs-tools SDL2-devel`
  *(add `mingw64-gcc mingw64-gcc-c++ mingw64-binutils` for Windows; building Pokémon Stadium 2 also requires `mips-linux-gnu-ld`)*
- **Arch / Manjaro:**
  `sudo pacman -S --needed base-devel git clang lld llvm cmake ninja make python python-pillow curl unzip patch squashfs-tools sdl2`
  *(add `mingw-w64-gcc` for Windows; building Pokémon Stadium 2 also requires `mips-linux-gnu-binutils` from AUR)*

Outputs:
- `dist/KyujoTrilogy-Linux/KyujoTrilogy` (plus bundled `lib/` and `KyujoTrilogy-Linux.tar.gz`)
- `dist/KyujoTrilogy-x86_64.AppImage` (single portable file; stores settings and saves in `~/.local/share/KyujoTrilogy`)

---

## Android

Requires a JDK (`default-jdk-headless`, installed automatically with `--install-deps`):

```bash
./build-android.sh --install-deps --roms ~/path/to/your/roms
```

On the first run, the script asks you to accept Google's Android SDK licence once (pass `KYUJO_YES=1` to accept non-interactively), downloads the SDK/NDK (~1.5 GB), and builds **`dist/KyujoTrilogy-Android.apk`** (`arm64-v8a` + `x86_64`, app name **Kyujo Trilogy**).

The APK is signed with a local keystore saved at `.work/trilogy-android.jks` — keep that file so future updates install cleanly over earlier builds. Install by copying the APK to your device or via `adb install -r dist/KyujoTrilogy-Android.apk`.

---

## Nintendo Switch

```bash
./build-switch.sh --install-deps --roms ~/path/to/your/roms
```

If **devkitPro** is not already installed at `/opt/devkitpro`, the script offers to run devkitPro's official installer (`sudo` once) and install the required Switch packages (`switch-dev switch-sdl2 switch-mesa switch-libdrm_nouveau`).

Outputs:
- `dist/KyujoTrilogy-Switch/` and **`dist/KyujoTrilogy-Switch.zip`**

Unzip `KyujoTrilogy-Switch.zip` onto the root of your Switch SD card (creates `switch/kyujo_trilogy/KyujoTrilogy.nro`), copy your ROMs and Game Boy saves into `switch/kyujo_trilogy/roms/`, and start **Kyujo Trilogy** from the Homebrew Menu in title-takeover mode (hold **R** while launching any game).

---

## Options & environment variables

| Option / Variable | Description |
|---|---|
| `--roms <dir>` | Folder containing your N64 ROMs (optional if placed in `./roms/` or remembered from your last build) |
| `--install-deps` | Automatically install missing Debian/Ubuntu `apt` packages via `sudo apt-get` |
| `--stadium-rev all\|0\|1\|2` | Build all 3 Stadium (USA) revisions (`all`, default) or a single revision |
| `KYUJO_JOBS=<n>` | Limit parallel compile jobs (useful if low on RAM) |
| `KYUJO_YES=1` | Answer yes to interactive prompts (Android SDK licence, devkitPro install) |
| `KYUJO_TRILOGY_WORK=<dir>` | Override the `.work` cache folder |

Logs for every build step are written to `.work/logs/`.

## Developer & launcher-only builds

```bash
cmake -S launcher -B build/launcher -G Ninja -DSDL2_ROOT=<prefix>
cmake --build build/launcher
ctest --test-dir build/launcher --output-on-failure
```

Useful launcher flags:
- `--version` — print version and exit
- `--screenshot out.bmp [--screen home|settings|browse|about] [--select N]` — render one frame headlessly (with `SDL_VIDEODRIVER=dummy`)
- `--play kyujo|kyujo0|kyujo2` — launch a specific game directly
- `KYUJO_TRILOGY_HOME=<dir>` — override where `trilogy.cfg` and `saves/` are stored
