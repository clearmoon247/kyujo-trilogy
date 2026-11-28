# Third-party components

| Component | Used for | Licence | How it is included |
|---|---|---|---|
| [SDL 2](https://libsdl.org) 2.32 | the launcher's window, input and picture | zlib | Windows: linked into `KyujoTrilogy.exe`; Linux: `lib/libSDL2-2.0.so.0` next to the program. Taken from pinned, hash-checked downloads. |
| [stb_image](https://github.com/nothings/stb) 2.30 (commit `f58f558`) | decoding the title cards' JPEG data | public domain / MIT (dual) | `launcher/third_party/stb_image.h`, unmodified (SHA-256 `594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3`) |
| Kyujo (`games/Kyujo`, snapshot of `7b66b75`) | Pokémon Stadium (USA) port layer | GPL-3.0-only | Bundled directly in `games/Kyujo/`; see `games/Kyujo/NOTICE.md` and `THIRD-PARTY.md` |
| Kyujo0 (`games/Kyujo0`, snapshot of `34b8008`) | Pokémon Stadium (Japan) port layer + English localization | GPL-3.0-only | Bundled directly in `games/Kyujo0/` |
| Kyujo2 (`games/kyujo2`, snapshot of `b7fa3a1`) | Pokémon Stadium 2 (USA) port layer | GPL-3.0 | Bundled directly in `games/kyujo2/` |
| Pokémon Stadium decompilations ([pokestadium](https://github.com/team-hippodrome/pokestadium) `8efced6`, [pokestadium0](https://github.com/team-hippodrome/pokestadium0) `35d7a61`, [pokestadiumgs](https://github.com/team-hippodrome/pokestadiumgs) `c0e10f2`) | the games' source | no stated licence | Fetched automatically at pinned commits during build; never copied into this repository |
| [N64Recomp](https://github.com/N64Recomp/N64Recomp), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) | Pokémon Stadium 2 static recompilation and runtime | MIT / GPL-3.0 | Fetched at pinned commits during build |

Built packages carry the licence files of all bundled port layers and of N64Recomp and N64ModernRuntime in `licenses/`.
