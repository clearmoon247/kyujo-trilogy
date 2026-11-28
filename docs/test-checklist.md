<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Desktop validation checklist (Linux and Windows)

What to try before the trilogy moves on to Android and the Switch. Mark each line with the system it was checked on.

## 0.7.2 (Windows, from the 0.7.1 notes)
- [ ] Stadium: no popping in menus and battles. Stadium 2: no stutters in battles and the GB Tower.
- [ ] Stadium's GB Tower: "Loading..." ends around the Game Boy's Nintendo logo; the intro plays visibly.
- [ ] Stadium 0: a tournament through Pokémon selection into the battle. If it stops (code 70), send `saves\kyujo0\kyujo0-sdl-log.txt`
      (its "core: trap: stack" line) and say which tournament and which Pokémon were being chosen.

## 0.7.1 (Windows, from the 0.7.0 notes)
- [ ] Leaving the GB Tower returns to that game's menu in all three games (0.7.0 closed the game). A tournament battle plays to its end.
- [ ] Sound: no pops in Stadium's menus; Stadium 2's GB Tower and battles without skipping.
- [ ] The games' own menus (F1 / the Back button): the right face button chooses, the bottom one goes back.
- [ ] The trilogy's settings say "Back to Stadium Selection".
- [ ] If a game still closes: `saves\<game>\*-sdl-log.txt` and the time it happened (Windows keeps a crash record that can be read here).

## 0.7.0 (from the 0.6.0 Windows notes)
- [ ] First start (delete `trilogy.cfg`, game files in the `roms` folder): the three title cards appear within a second or two
      (no "no game file yet" wait while other N64 files are looked through), then the Game Pak Setup page opens by itself.
- [ ] Choosing a Game Pak whose file is missing asks for the folder ("Choose folder"); after choosing it the game starts.
- [ ] Settings → Controls: Left/Right switches between the keyboard and each gamepad; choosing an N64 button and pressing a key or
      pad button changes it; the games use the change. "Use the first layout" restores it.
- [ ] Gamepad in the launcher: the right face button (circle) chooses, the bottom one (cross) goes back. In the games, N64 A is the
      right face button and N64 B the bottom one (the earlier profiles were changed once).
- [ ] All three games open at the menu's window size and place (Stadium 2 too).
- [ ] Stadium 0 and Stadium on Windows: the GB Tower loads in seconds and runs at full speed; no lag after Press Start; the
      tournament's Pokémon load quickly. (Measured here on the owner's laptop: Stadium 0's GB Tower 60 pictures/s, was 10.)
- [ ] Sound: no pops in the menus and battles; if the game is late, the sound fades briefly instead of clicking.
- [ ] Stadium 0: a tournament from the cup choice through Pokémon selection into the battle (0.6.0 crashed in the selection).
      If it fails, `saves\kyujo0\kyujo0-sdl-log.txt` now keeps its last lines.
- [ ] Stadium 2's menu has "Quit Stadium Trilogy". Cheats are on in all three games at first; L + R wins the battle in all three
      (Stadium 0 and Stadium: no separate knock-out any more).

## 0.6.0 (Windows feedback round)
- [ ] First start with no game files found (delete `trilogy.cfg` and empty the `roms` folder): the welcome message asks for
      the folder at once; Enter opens the folder picker; after choosing it the title cards appear.
- [ ] Windows: Stadium 0's menus have no horizontal lines; Stadium has no lag after Start; the GB Tower opens in a few
      seconds ("Loading..." with the faster loading) and plays at full speed, in Stadium 0 and Stadium.
- [ ] Windows: `saves\kyujo0\kyujo0-sdl-log.txt` and `saves\kyujo\kyujo-sdl-log.txt` exist after a game (`present2d:` lines name
      the Direct3D renderer; `perf:` lines say 60 fields per second).
- [ ] All three games open their window where the menu's window was, at its size; full screen when the trilogy is.
- [ ] Keyboard: the same keys in all three games (A = X, B = Z, Start = Enter). Change a key in one game's controller menu:
      the other two games have it too.
- [ ] Each game's menu: "Exit to Main Menu" returns to the trilogy; "Quit Stadium Trilogy" (asks first) closes the game and the
      trilogy together, also from the middle of a battle.

## First start
- [ ] The launcher is titled POKÉMON STADIUM TRILOGY and shows Stadium 0 (left, "Japan Exclusive - USA Release"), Stadium
      (centre, selected at first start) and Stadium 2 (right) on the Game Pak Check wallpaper, in the games' lettering.
- [ ] Each Game Pak shows its game's title screen as its label (Stadium, the Japanese Stadium, Stadium 2 with its logo).
- [ ] All three say READY (with the package built from all three files).
- [ ] Without `trilogy-default.cfg` (delete it and `trilogy.cfg`): the launcher looks for the files by itself; with the files
      in Downloads, Desktop, Documents or the package's `roms` folder they are found.
- [ ] Dropping a game file, or a folder of them, on the window adds it; a wrong file (another version, another game,
      not an N64 file) gets a message that says what it is.
- [ ] F2 opens the system's folder dialog (Windows; Linux with zenity/kdialog) or the launcher's own browser.

## Playing
- [ ] Each Game Pak starts its game; the launcher's window goes away while the game runs.
- [ ] The game's menu says **Exit to Main Menu** (not Quit game); it, or closing the window, brings the launcher back.
- [ ] No "Kyujo" anywhere in the games: menus, About page, window titles, error boxes, Task Manager's description.
- [ ] Restart in the game's menu restarts the game, and the launcher does **not** come back in the meantime.
- [ ] Every game keeps its own features: F1/Esc menu, controllers and rebinding, Game Boy cartridges in the Transfer Pak
      (GB Tower), loading another save, video/sound options, cheats.
- [ ] Saves and settings land in `saves/kyujo`, `saves/kyujo0`, `saves/kyujo2` next to the launcher (AppImage:
      `~/.local/share/KyujoTrilogy/saves`), and persist between runs.
- [ ] Full screen in the launcher's settings (or F11) makes the launcher and the games full screen.

## Game Paks (Game Boy cartridges)
- [ ] At the first start (after the game files are found), the launcher's Game Pak Setup page comes up once; the games' own setup page never does.
- [ ] "Put my Game Boy games in automatically" fills the Transfer Paks with the Pokémon games found next to the ROMs.
- [ ] Each game starts with those cartridges (GB Tower / Pokémon Lab see them) and their saves; Gold/Silver/Crystal
      only appear in Stadium 2, and stay set up for it after playing Stadium or Stadium 0.
- [ ] A cartridge changed in a game's own menu shows up in the launcher's Game Paks page and in the other games.
- [ ] Progress saved to a Game Boy cartridge in Stadium 2 (GB Tower, trades) is there in Stadium / Stadium 0 and in the
      `.sav` file; `<name>.sav.bak` holds the original; Gold/Silver keep their clock.

## Shared settings
- [ ] Stretch, scaling and volume set in the launcher's Settings are what each game starts with.
- [ ] Changing one inside a game (its Options page, F11) shows up in the launcher and the next game.

## Input
- [ ] Keyboard: Left/Right, Enter, P, F2, Tab, F11, Esc (Esc on the Game Paks goes to Settings with Quit selected).
- [ ] Gamepad: D-pad and stick, A, B, X (Game Paks), Y, Select (settings), Start; the prompts at the bottom change to pad buttons.
- [ ] Mouse: pointing selects, clicking the selected Game Pak plays, right click goes back, the wheel scrolls lists.

## Window
- [ ] Resizing keeps the picture's proportions; wide windows show more wallpaper, not black bars.
- [ ] On a high-DPI screen (Windows) the window opens at a sensible size and the text is sharp.
- [ ] The new stadium icon shows on the window, the taskbar and KyujoTrilogy.exe.

## Android
- [ ] The app installs and opens in landscape with the Game Paks; tapping the bottom panel opens the folder picker.
- [ ] After choosing the folder with the game files (and Game Boy games), the title cards appear and all three are READY
      (Stadium 2 on arm64 phones only).
- [ ] Tapping a Game Pak twice starts the game with its touch controls; "Exit to Main Menu" (and Back) returns to the menu.
- [ ] Restart in Stadium 2's menu restarts it and lands back in the game.
- [ ] The Game Paks set up in the menu are in each game; Settings → "Copy the saves to a folder of yours" writes the saves.

## Nintendo Switch
- [ ] "Pokemon Stadium Trilogy" with the stadium icon is in the Homebrew Menu (only it, not the three games).
- [ ] Started in title-takeover mode (hold R on a game) there is no applet-mode warning; from the Album there is one.
- [ ] Joy-Con: D-pad/stick, A, B, X (Game Paks), Y, + (play), − (settings); the touch screen taps work.
- [ ] Each game starts from its Game Pak; "Exit to Main Menu" brings back the trilogy's menu (not the Homebrew Menu).
- [ ] Changes made in a game (Game Paks, options) show up in the menu afterwards; saves stay in switch/kyujo0, kyujo, Kyujo2.
