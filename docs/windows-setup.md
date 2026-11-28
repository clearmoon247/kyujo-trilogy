<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Windows setup kit (for maintainers and GitHub Releases)

*Players: you don't need this page. Download **`KyujoTrilogy-Setup-Windows.zip`** from the [latest release](../../releases/latest), unzip it into a short folder such as `C:\KyujoTrilogy`, and double-click **`Setup.bat`** (see [`BUILDING.md`](../BUILDING.md#windows)).*

## Why a setup kit instead of a prebuilt `.exe`

A compiled `KyujoTrilogy.exe` contains game code built from the community decompilations and statically recompiled from the player's own Pokémon Stadium 2 cartridge. That executable is strictly for the player who built it and cannot be uploaded to GitHub Releases (see [`NOTICE.md`](../NOTICE.md)).

`KyujoTrilogy-Setup-Windows.zip` contains **no ROMs, no decompilation files, and no compiled binaries** — only the standalone GPL-3.0 source of Pokémon Stadium Trilogy (including the bundled `games/Kyujo`, `games/Kyujo0`, and `games/kyujo2` port sources) plus `Setup.bat` and `setup/Setup.ps1`.

## What `Setup.bat` / `setup/Setup.ps1` does

1. **Checks the PC:** 64-bit Windows 10/11 and folder path length.
2. **Checks your ROMs:** opens a Windows folder picker (or accepts a dragged folder/file on `Setup.bat`), scans `.z64`, `.n64`, and `.v64` files, and checks SHA-1 in `.z64` byte order for:
   - Pokémon Stadium (Japan)
   - Pokémon Stadium (USA) — **Rev 0, Rev 1, or Rev 2**
   - Pokémon Stadium 2 (USA)
3. **Sets up WSL automatically:** detects an existing Debian/Ubuntu WSL distribution (or offers to run `wsl --install -d Ubuntu` if none is installed yet), checks for missing build tools, and installs them with `sudo apt-get`.
4. **Builds at native speed:** syncs `app/` into `~/.local/share/kyujo-trilogy-build/src` inside WSL's fast Linux filesystem (reusing `~/.local/share/kyujo-trilogy-build/work` across rebuilds) and runs `./build.sh windows --roms <folder>`.
5. **Installs locally:** copies `KyujoTrilogy.exe`, docs, and `trilogy-default.cfg` into `Game\`, creates `Play Kyujo Trilogy.lnk`, and offers to start the game.

Advanced options for `setup\Setup.ps1`:
- `-Roms <folder>` — skip the folder picker
- `-Target windows|linux|android|switch|all` — also build Linux, Android, or Switch packages (copied into `Packages\`)
- `-Distro <name>` — choose a specific WSL distribution
- `-Rebuild` — discard the cached WSL source directory and rebuild cleanly
- `-NoLaunch` — do not prompt to launch the game when finished

## Creating the GitHub Release kit locally

```bash
python3 tools/package_windows_setup.py --out dist/KyujoTrilogy-Setup-Windows.zip
```

The script audits every file before zipping (blocking any ROMs, save files, or binaries), normalizes `Setup.bat` and `setup/Setup.ps1` to plain ASCII with CRLF line endings for Windows PowerShell 5.1, and records every file's hash in `setup/kit-files.sha256`.

Pushing a version tag (`v*`) also runs [`.github/workflows/release.yml`](../.github/workflows/release.yml) to build and attach `KyujoTrilogy-Setup-Windows.zip` and `SHA256SUMS.txt` to the GitHub Release automatically.
