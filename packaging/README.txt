POKEMON STADIUM TRILOGY
=======================

Three Pokemon Stadium games in one native application, played from your own game files:

  left     Pokemon Stadium 0     needs Pokemon Stadium (Japan)             Japan exclusive, played in English
  centre   Pokemon Stadium       needs Pokemon Stadium (USA)               Rev 0, Rev 1, or Rev 2 (auto-detected)
  right    Pokemon Stadium 2     needs Pokemon Stadium 2 (USA)

START
  Windows:  KyujoTrilogy.exe
  Linux:    ./KyujoTrilogy        (or the single-file AppImage)
  Android:  install KyujoTrilogy-Android.apk, open "Kyujo Trilogy", tap the panel under the Game Paks
            and choose the folder with your game files (and Game Boy games with their saves).
            To keep Stadium saves in an easy-to-access folder on your device, open Settings -> Stadium saves folder
            and pick a folder; saves sync automatically before launching a game and when exiting back to the menu.
  Switch:   unzip KyujoTrilogy-Switch.zip onto the root of the SD card (places switch/kyujo_trilogy/),
            put your game files (and Game Boy games with their saves) into switch/kyujo_trilogy/roms/,
            open the Homebrew Menu by holding R while starting any game (title takeover, for full memory),
            and start "Kyujo Trilogy".
            Joy-Con: A play, X Game Paks, Y find game files, - settings, B back.
            Each game keeps its saves in switch/kyujo0, switch/kyujo and switch/Kyujo2 on the SD card.

  Pick a Game Pak with Left/Right and press Enter (A, the right face button, on a gamepad), or click it.
  In a game, "Exit to Main Menu" in its menu (or closing its window) brings you back here.

YOUR GAME FILES
  The launcher looks for them by itself: in the "roms" folder here, in the folder they were in when this
  package was built, and on first start also in your Downloads, Desktop and Documents folders.
  If one is not found:  choose its Game Pak and the launcher asks for the folder (the game then starts),
                        drop the file (or its folder) onto the launcher's window,
                        or press F2 (Y on a gamepad) and choose the folder.
  .z64, .n64 and .v64 files all work. They are only read, never changed.

GAME PAKS (GAME BOY CARTRIDGES)
  The Game Boy games in the Transfer Paks (for GB Tower and the Pokemon Lab) are set up once, here, for all three
  games: the Game Pak Setup page comes up at the first start, and later with P (X on a gamepad) or Settings.
  "Put my Game Boy games in automatically" fills the Transfer Paks with the Pokemon games found next to your
  game files. Each cartridge uses the save file of the same name beside it (Pokemon Red.gb -> Pokemon Red.sav).
  Red, Blue, Yellow and Green work in all three games; Gold, Silver and Crystal work in Pokemon Stadium 2.
  A cartridge changed in a game's own menu is carried over to the others.
  All three games save into the same .sav files, so Game Boy progress carries over between them (the first time a
  game changes a save, the original is kept once as <name>.sav.bak).

CONTROLS
  The keys and gamepad buttons are the same in all three games. Change them in Settings > Controls (choose an N64
  button, then press the key or button for it) or in any game's own controller menu.
  Gamepads use the Nintendo layout: the right face button is A, the bottom one is B (circle / cross on PlayStation).
  Cheat (on at first in all three games; their Options can switch it off): hold L + R in a battle to win it.

SETTINGS (TAB)
  On Windows and Linux, Fullscreen and Widescreen are ON by default; both can be changed in Settings (Tab) or with
  F11 / Alt+Enter. Full screen, widescreen, picture scaling and sound volume are shared across the launcher and all
  three games, and changes made inside a game come back to the launcher.

KEYS IN THE LAUNCHER
  Left/Right   choose a Game Pak          Enter    play
  P            Game Paks                  F2       find game files
  Tab          settings                   F11      full screen (or Alt+Enter)    Esc   quit
  Gamepad: D-pad or stick, A (right button) play, X (left) Game Paks, Y (top) find game files, Select settings,
  B (bottom button) back.

IN THE GAMES
  Each game keeps all of its own features: F1 or Esc (the Back/menu button on a gamepad) opens the game's menu,
  with controllers, Game Boy cartridges, saves, video and sound options and cheats.

WHERE THINGS ARE
  saves/kyujo0/   saves/kyujo/   saves/kyujo2/     each game's save, settings and log
  trilogy.cfg                                      the launcher's settings (and the Game Paks)
  (The AppImage keeps these in ~/.local/share/KyujoTrilogy instead.)
  Back up the "saves" folder to keep your progress. Settings -> "Open the saves folder" opens it.

PLEASE DO NOT SHARE THIS PACKAGE
  It contains the games' code, built on your computer from your own files. It is for you. Share the
  Pokemon Stadium Trilogy source (or Windows Setup Kit) instead and let others build their own (see NOTICE.md).

The games are the ports Kyujo0, Kyujo and Kyujo2 by Dan B. Cooper. Not affiliated with Nintendo, Game Freak,
Creatures Inc. or The Pokemon Company.
