# Notice

## What this repository is
Pokémon Stadium Trilogy is a standalone launcher, build system, and collection of the three open-source port layers (`games/Kyujo`, `games/Kyujo0`, and `games/kyujo2`). It contains **no ROMs, no game assets, no decompilation source files, and no compiled game binaries**: the upstream community decompilations (by Team Hippodrome and Pret) are fetched at pinned commits while you build.

## No affiliation
This project is not affiliated with, authorised by or endorsed by Nintendo, Game Freak, Creatures Inc. or The Pokémon Company. "Pokémon", "Pokémon Stadium", "Nintendo", "Nintendo 64", and "Nintendo Switch" are trademarks of their owners and are used only to say which games and hardware the project works with. The launcher's icon is the project owner's own artwork (`packaging/icon-source.jpeg`; `tools/make_icon.py` makes the icon sizes from it) and uses no logo, character or lettering of any game.

## No game content
This repository and the Windows Setup Kit (`KyujoTrilogy-Setup-Windows.zip`) contain no ROM and nothing taken from one. The launcher reads the menu's letters, the Game Pak Check wallpaper and the three title cards **from the player's own game files every time it starts**; it stores none of them. The places it reads are written down in `launcher/src/skin.c` and `launcher/src/titlecard.c` as offsets into the supported dumps, which identify the data but contain none of it.

The finished packages `build.sh` makes (`dist/`) contain compiled game code built from the decompilations, and Pokémon Stadium 2 contains code statically recompiled from the player's own cartridge. **Built packages (`.exe`, Linux binary/AppImage, `.apk`, `.nro`) are strictly for the person who built them. Do not publish or share them.** Share this repository or `KyujoTrilogy-Setup-Windows.zip` instead, and let others build their own.

## Licence
The launcher, scripts, setup kit, patches, bundled port layers (`games/`), and documentation written for this project are licensed **GPL-3.0-only** (`LICENSE`). That covers these files only; it does not cover the games or the upstream decompilations, which keep their own owners and terms. Third-party components: [`THIRD-PARTY.md`](THIRD-PARTY.md).
