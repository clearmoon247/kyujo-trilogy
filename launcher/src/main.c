/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * main.c - the Pokemon Stadium Trilogy launcher: the Game Pak screen, the Game Boy Game Pak set-up shared by the three
 * games, the settings, the file browser, finding the player's game files, and starting the chosen game.
 *
 * The three games stay the programs they are (the ports Kyujo0, Kyujo and Kyujo2), each with its own in-game menu,
 * controllers, saves and options. The launcher starts the right one with the player's file, a data folder of its own
 * inside the trilogy's folder and the Transfer Pak cartridges chosen here, hides its window while the game runs, and
 * comes back when the game ends ("Exit to Main Menu" in the game's menu).
 *
 * The three games are built into this program (modules.c); folders:
 *            <data>/trilogy.cfg                          the launcher's settings
 *            <data>/saves/<id>/                          each game's settings, saves and log
 *            <data>/roms/                                a place for the player's game files (searched at every start)
 * <data> is the program's folder when it can be written to (the folder can be moved as a whole), the AppImage's data
 * folder (~/.local/share/KyujoTrilogy) when running as an AppImage, or KYUJO_TRILOGY_HOME when that is set.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "compat.h"
#ifdef _WIN32
#include <fcntl.h>
#include <stdlib.h>
#endif

#include "trilogy.h"
#include "icon64.h"

/* ---- state ------------------------------------------------------------------------------------------------------ */
typedef enum { SCR_HOME, SCR_SETTINGS, SCR_BROWSE, SCR_MESSAGE, SCR_PAKS, SCR_PAKPICK, SCR_CONTROLS } Screen;
typedef enum { IN_KEYS, IN_PAD, IN_MOUSE, IN_TOUCH, IN_CONSOLE } InputKind;

#ifndef __SWITCH__
static SDL_Window *gWin;
static SDL_Renderer *gRen;
static SDL_Texture *gTex;
#endif
static Canvas gCv;
#ifndef __SWITCH__
static int gTexW;
#endif
static Screen gScreen = SCR_HOME, gMsgReturn = SCR_HOME;
static InputKind gInput = IN_KEYS;
static int gSel;                            /* the selected Game Pak */
static float gRaise[GAME_COUNT];            /* 0..1: how far each Game Pak is lifted (eases toward the selection) */
static double gTime;
static int gQuit;

static char gData[TRI_PATH], gCfgPath[TRI_PATH], gGamesDir[TRI_PATH];
static Image gCard[GAME_COUNT];
static int gCardTried[GAME_COUNT];
static int gInstalled[GAME_COUNT];
static char gOtherVersion[GAME_COUNT][128];  /* "found X, which is another version" */

/* settings list */
enum { S_PAKS, S_CONTROLS, S_FIND, S_SEARCH, S_ROM0, S_ROM1, S_ROM2, S_FULLSCREEN, S_WIDE, S_SCALE, S_VOLUME, S_SAVES, S_ABOUT, S_BACK, S_QUIT, S_COUNT };
/* a little more space after these rows of the settings list (groups) */
static int settings_gap(int i) { return (i == S_CONTROLS || i == S_SEARCH || i == S_ROM2 || i == S_VOLUME || i == S_ABOUT) ? 29 : 23; }
static int gSetSel;

/* message box */
static char gMsgTitle[96], gMsg[1600];

/* browser */
#define BROWSE_MAX 2048
static DirEntry *gEnt;
static int gEntN, gBrowseSel, gBrowseTop, gBrowseGame = -1;   /* gBrowseGame: -1 any game file / a folder; else picking a file for that game */
static int gBrowseGb;                       /* the browser looks for Game Boy cartridges (for the Transfer Pak of gPakPort) */
static char gBrowseDir[TRI_PATH];

/* the background search for game files */
static SDL_Thread *gSearchThread;
static SDL_atomic_t gSearchDone, gSearchFiles;
static char gSearchRoots[24][TRI_PATH];
static int gSearchRootN, gSearchDepth;
static char gFound[GAME_COUNT][TRI_PATH];
static char gFoundOther[GAME_COUNT][128];
static SDL_atomic_t gFoundFlag[GAME_COUNT];  /* gFound[g] is complete: the menu takes it at once (its title card shows while the search goes on) */
static int gSearchHave;                     /* the games whose files were known when the search started: it ends when it has the others */
static int gSearchNewly;                    /* files of games that had none, taken during this search */
static int gSearchManual;                   /* started by the player: report what was found */

/* the running game */
static Child *gChild;
static int gChildGame = -1;
static Uint32 gChildStart;
static int gPlayOnly;                       /* --play: the launcher quits when that game ends */
static int gPlayPending = -1;               /* --play waits for the search when the game's file is not known yet */
static int gLaunchAfterFind = -1;           /* the player chose this game without its file: it starts once the file is found */

/* the Game Boy Game Paks (Transfer Pak cartridges) shared by the three games */
#define CARTS_MAX 48
typedef struct Cart { char path[TRI_PATH]; const char *name; int gen1, has_save; } Cart;
static Cart gCarts[CARTS_MAX];
static int gCartN;
static int gPakSel, gPakPort, gPickSel, gPickTop;
static int gPakLaunch = -1;                 /* the first Game Pak Setup page comes before this game starts */
static char gWrotePak[4][2][TRI_PATH];      /* what was given to the running game (rom, save): what it changes comes back here */
static int gWroteOpt[4];                    /* the shared options given to it: fullscreen, widescreen, scale_style, volume */
static const char *const kOptKeys[4] = { "fullscreen", "widescreen", "scale_style", "volume" };

/* ---- the window (nothing to do on the Switch and on Android: the launcher is the whole screen) ---- */
#if !defined(__SWITCH__) && !defined(__ANDROID__)
static int gWinX = -100000, gWinY = -100000, gWinW = 960, gWinH = 720, gHaveWinPos;
static void fe_remember_windowed(void)
{
    if (!gWin || gCfg.fullscreen) return;
    if (SDL_GetWindowFlags(gWin) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIDDEN)) return;
    SDL_GetWindowPosition(gWin, &gWinX, &gWinY);
    SDL_GetWindowSize(gWin, &gWinW, &gWinH);
    if (gWinW >= 640 && gWinH >= 480) {
        gHaveWinPos = 1;
        gCfg.win_w = gWinW;
        gCfg.win_h = gWinH;
    }
}
static void fe_apply_window_state_file(void)
{
    char p[TRI_PATH];
    FILE *f;
    int full = 0, x = -100000, y = -100000, w = 0, h = 0, changed = 0;
    path_join(p, sizeof p, gData, "window-state.txt");
    f = fopen(p, "r");
    if (!f) return;
    if (fscanf(f, "%d %d %d %d %d", &full, &x, &y, &w, &h) >= 1) {
        full = full != 0;
        if (gCfg.fullscreen != full) { gCfg.fullscreen = full; changed = 1; }
        if (w >= 640 && h >= 480 && w <= 7680 && h <= 4320) {
            if (gWinW != w || gWinH != h) changed = 1;
            gWinW = w; gWinH = h;
            gCfg.win_w = w; gCfg.win_h = h;
            if (x > -10000 && y > -10000) { gWinX = x; gWinY = y; gHaveWinPos = 1; }
        }
    }
    fclose(f);
    remove(p);
    if (changed) config_save(gCfgPath);
}
#endif
static void fe_hide(void)
{
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    fe_remember_windowed();
    if (gCfg.fullscreen) SDL_SetWindowFullscreen(gWin, 0);
    SDL_HideWindow(gWin);
#endif
}
static void fe_show(void)
{
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    if (gWinW >= 640 && gWinH >= 480) SDL_SetWindowSize(gWin, gWinW, gWinH);
    if (gHaveWinPos) SDL_SetWindowPosition(gWin, gWinX, gWinY);
    SDL_ShowWindow(gWin);
    if (gCfg.fullscreen) SDL_SetWindowFullscreen(gWin, SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_RaiseWindow(gWin);
    plat_focus_process_window();
#endif
}
static void fe_fullscreen(void)
{
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    if (gCfg.fullscreen) {
        SDL_SetWindowFullscreen(gWin, SDL_WINDOW_FULLSCREEN_DESKTOP);
    } else {
        SDL_SetWindowFullscreen(gWin, 0);
        if (gWinW >= 640 && gWinH >= 480) SDL_SetWindowSize(gWin, gWinW, gWinH);
        if (gHaveWinPos) SDL_SetWindowPosition(gWin, gWinX, gWinY);
    }
#endif
}

/* ---- small helpers ---------------------------------------------------------------------------------------------- */
static int gMsgFind;                       /* the message on screen offers the game file folder: OK opens the picker */

static void message(const char *title, const char *text)
{
    gMsgFind = 0;
    snprintf(gMsgTitle, sizeof gMsgTitle, "%s", title);
    snprintf(gMsg, sizeof gMsg, "%s", text);
    if (gScreen != SCR_MESSAGE) gMsgReturn = gScreen;
    gScreen = SCR_MESSAGE;
}

static int rom_ok(int g) { return gCfg.rom[g][0] && plat_is_file(gCfg.rom[g]); }

/* What runs a game session. All three games are built into this one program (modules.c); a session runs the game's module:
 *   desktop  this same program again, in a process of its own, with TRILOGY_GAME naming the game (a game is made for one run per process: its
 *            state starts clean, and quitting it ends the process; the menu waits and comes back)
 *   Android  the game's activity, in a process of its own, running this program's library with --game <id>
 *   Switch   the game's module, called directly in this process (see launch()) */
static const char *game_session_id(int g, const char *rom_path)
{
    if (g == GAME_KYUJO) {
        int rev = rom_kyujo_revision(rom_path);
        if (rev == 1) return "kyujo_rev1";
        if (rev == 2) return "kyujo_rev2";
        return "kyujo";
    }
    return kGames[g].id;
}

static void game_exe(int g, const char *sid, char *out, size_t n)
{
    char dir[TRI_PATH], name[64];
#if defined(__SWITCH__)
    snprintf(out, n, "%s", plat_self_exe());
    (void)g; (void)sid; (void)dir; (void)name;
#elif defined(__ANDROID__)
    snprintf(out, n, "android:%s", sid);
    (void)g; (void)dir; (void)name;
#else
    /* the game is part of this program: a play session is this same program, told which game to run (TRILOGY_GAME) */
    snprintf(out, n, "%s", plat_self_exe());
    (void)g; (void)sid; (void)dir; (void)name;
#endif
}

/* Each game's own folder (settings, save, log) inside the trilogy's folder (<gData>/saves/<id>). */
static void game_data(int g, char *out, size_t n)
{
    char saves[TRI_PATH];
    path_join(saves, sizeof saves, gData, "saves");
    path_join(out, n, saves, kGames[g].id);
}

/* A game is there when its module is built into this program (modules.c). */
static void refresh_installed(void)
{
    int g;
    for (g = 0; g < GAME_COUNT; g++) gInstalled[g] = trilogy_module(g) != NULL;
}

static void load_look(void)
{
    int g;
    if (!skin_from_game() && rom_ok(GAME_KYUJO)) skin_load_from_rom(gCfg.rom[GAME_KYUJO]);
    for (g = 0; g < GAME_COUNT; g++)
        if (!gCard[g].rgba && !gCardTried[g] && rom_ok(g)) { gCardTried[g] = 1; titlecard_load(g, gCfg.rom[g], &gCard[g]); }
}

/* A new file for game g: remember it and show its title card. */
static void set_rom(int g, const char *path)
{
    snprintf(gCfg.rom[g], TRI_PATH, "%s", path);
    image_free(&gCard[g]);
    gCardTried[g] = 0;
    gOtherVersion[g][0] = 0;
    load_look();
    config_save(gCfgPath);
}

/* ---- finding the game files --------------------------------------------------------------------------------------- */
static int search_complete(void);
static void launch(int g);
static int plausible_size(uint64_t s) { return s == (16u << 20) || s == (32u << 20) || s == (64u << 20); }

static void scan_dir(const char *dir, int depth, int *budget)
{
    DirEntry *e;
    int n, i;
    if (depth < 0 || *budget <= 0) return;
    e = (DirEntry *)malloc(sizeof *e * 1024);
    if (!e) return;
    n = plat_list_dir(dir, e, 1024);
    for (i = 0; i < n && *budget > 0 && !search_complete(); i++) {
        char full[TRI_PATH];
        (*budget)--;
        path_join(full, sizeof full, dir, e[i].name);
        if (e[i].is_dir) {
            /* folders that never hold game files and are huge */
            if (!strcmp(e[i].name, "node_modules") || !strcmp(e[i].name, "AppData") || !strcmp(e[i].name, "Library") ||
                !strcmp(e[i].name, "proc") || !strcmp(e[i].name, "saves")) continue;
            scan_dir(full, depth - 1, budget);
        } else if (plausible_size(e[i].size) && rom_name_plausible(e[i].name)) {
            RomIdent id = rom_identify(full);
            SDL_AtomicAdd(&gSearchFiles, 1);
            if (id.kind == ROM_SUPPORTED && !gFound[id.game][0]) { snprintf(gFound[id.game], TRI_PATH, "%s", full); SDL_AtomicSet(&gFoundFlag[id.game], 1); }
            else if (id.kind == ROM_OTHER_VERSION && !gFoundOther[id.game][0]) snprintf(gFoundOther[id.game], 128, "%s", id.name);
        }
    }
    free(e);
}

/* All three games have a file (known before, or found now): the rest of the folders need not be looked through. */
static int search_complete(void)
{
    int g, have = gSearchHave;
    for (g = 0; g < GAME_COUNT; g++) if (SDL_AtomicGet(&gFoundFlag[g])) have |= 1 << g;
    return have == (1 << GAME_COUNT) - 1;
}

static int search_thread(void *unused)
{
    int i, budget = 60000;
    (void)unused;
    /* the folders in order: the trilogy's roms folders and the remembered ones first, the player's Downloads, Desktop ... after them */
    for (i = 0; i < gSearchRootN && !search_complete(); i++) scan_dir(gSearchRoots[i], gSearchDepth, &budget);
    SDL_AtomicSet(&gSearchDone, 1);
    return 0;
}

static void add_root(const char *dir)
{
    int i;
    if (!dir || !dir[0] || gSearchRootN >= 24 || !plat_is_dir(dir)) return;
    for (i = 0; i < gSearchRootN; i++) if (strcmp(gSearchRoots[i], dir) == 0) return;
    snprintf(gSearchRoots[gSearchRootN++], TRI_PATH, "%s", dir);
}

/* Searches the given folder, or (dir NULL) the usual places. home: also the user's Downloads, Documents ... */
static void start_search(const char *dir, int home, int manual)
{
    char p[TRI_PATH];
    int i;
    if (gSearchThread) return;
    memset(gFound, 0, sizeof gFound);
    memset(gFoundOther, 0, sizeof gFoundOther);
    gSearchRootN = 0;
    gSearchDepth = 4;
    if (dir) add_root(dir);
    else {
        path_join(p, sizeof p, gData, "roms"); add_root(p);
        path_join(p, sizeof p, plat_exe_dir(), "roms"); add_root(p);
        for (i = 0; i < ROM_DIRS; i++) add_root(gCfg.rom_dirs[i]);
        if (home) {
            char dirs[8][TRI_PATH];
            int n = 0, k;
            plat_home_dirs(dirs, &n, 8);
            for (k = 0; k < n; k++) add_root(dirs[k]);
        }
    }
    gSearchManual = manual;
    gSearchHave = 0;
    gSearchNewly = 0;
    for (i = 0; i < GAME_COUNT; i++) { SDL_AtomicSet(&gFoundFlag[i], 0); if (rom_ok(i) && !manual) gSearchHave |= 1 << i; }
    SDL_AtomicSet(&gSearchDone, 0);
    SDL_AtomicSet(&gSearchFiles, 0);
    gSearchThread = SDL_CreateThread(search_thread, "search", NULL);
    if (!gSearchThread) search_thread(NULL);
}

/* While the search runs: a game file it found is taken at once, so its Game Pak shows its title card and can be played. */
static void take_found(void)
{
    int g;
    for (g = 0; g < GAME_COUNT; g++)
        if (SDL_AtomicGet(&gFoundFlag[g]) && !rom_ok(g)) { set_rom(g, gFound[g]); gSearchNewly++; }
}

static void finish_search(void)
{
    int g, found = 0, newly;
    char report[1200] = "";
    if (gSearchThread) take_found();
    if (!gSearchThread && !SDL_AtomicGet(&gSearchDone)) return;
    if (!SDL_AtomicGet(&gSearchDone)) return;
    if (gSearchThread) SDL_WaitThread(gSearchThread, NULL);
    gSearchThread = NULL;
    SDL_AtomicSet(&gSearchDone, 0);
    take_found();
    newly = gSearchNewly;
    for (g = 0; g < GAME_COUNT; g++) {
        if (gFound[g][0]) {
            char folder[TRI_PATH];
            found++;
            path_parent(gFound[g], folder, sizeof folder);
            config_add_rom_dir(folder);
            snprintf(report + strlen(report), sizeof report - strlen(report), "  Found  %s\n", kGames[g].needs);
        } else if (gFoundOther[g][0] && !rom_ok(g)) {
            snprintf(gOtherVersion[g], sizeof gOtherVersion[g], "%s", gFoundOther[g]);
        }
    }
    gCfg.searched_home = 1;
    config_save(gCfgPath);
    if (gLaunchAfterFind >= 0) {                /* the game the player chose: its file was the one looked for */
        int want = gLaunchAfterFind;
        gLaunchAfterFind = -1;
        if (rom_ok(want)) {
            if (gScreen == SCR_MESSAGE || gScreen == SCR_BROWSE || gScreen == SCR_SETTINGS) gScreen = SCR_HOME;
            gSel = want;
            launch(want);
            return;
        }
    }
    if (gSearchManual) {
        char text[1600];
        int missing = 0;
        for (g = 0; g < GAME_COUNT; g++) if (!rom_ok(g)) missing++;
        if (!found) {
            snprintf(text, sizeof text, "No Pok\xC3\xA9mon Stadium game files were found there.\n\n"
                     "The games need your own copies, as .z64, .n64 or .v64 files:\n  %s\n  %s\n  %s",
                     kGames[0].needs, kGames[1].needs, kGames[2].needs);
            for (g = 0; g < GAME_COUNT; g++)
                if (gOtherVersion[g][0]) {
                    snprintf(text + strlen(text), sizeof text - strlen(text), "\n\nFound %s, which is another version.", gOtherVersion[g]);
                    break;
                }
            message("Nothing found", text);
        } else {
            snprintf(text, sizeof text, "%s%s", report, missing ? "\nThe other Game Paks still need their files." : "\nAll three Game Paks are ready to play.");
            message(newly ? "Game files found" : "Search finished", text);
        }
    }
}

static void use_dropped_or_picked(const char *path)
{
    if (plat_is_dir(path)) { config_add_rom_dir(path); start_search(path, 0, 1); return; }
    {
        RomIdent id = rom_identify(path);
        char text[600];
        if (id.kind == ROM_SUPPORTED) {
            char folder[TRI_PATH];
            set_rom(id.game, path);
            path_parent(path, folder, sizeof folder);
            config_add_rom_dir(folder);
            config_save(gCfgPath);
            gSel = id.game;
            if (gScreen == SCR_BROWSE) gScreen = SCR_SETTINGS;
            if (gLaunchAfterFind == id.game) { gLaunchAfterFind = -1; gScreen = SCR_HOME; launch(id.game); return; }
            snprintf(text, sizeof text, "%s is ready.\n\n%s", kGames[id.game].needs,
                     gInstalled[id.game] ? "Choose its Game Pak and press A to play." : "Its program is not installed in this package yet.");
            message("Game file accepted", text);
        } else if (id.kind == ROM_OTHER_VERSION) {
            if (id.game == GAME_KYUJO)                 /* any of the three US releases can be built for; this package has one of them */
                snprintf(text, sizeof text, "This is %s.\n\nThis copy of the trilogy was built for %s.\nTo play with this cartridge, build the trilogy "
                         "with it in your game folder\n(build.sh uses the release it finds there).", id.name, kGames[id.game].needs);
            else
                snprintf(text, sizeof text, "This is %s.\n\nThe port needs %s, the version it was made from. Other versions are not supported.",
                         id.name, kGames[id.game].needs);
            message("Another version", text);
        } else if (id.kind == ROM_UNKNOWN) {
            message("Not one of the three games", "This N64 game file is not one of the supported dumps:\n  " "Pok\xC3\xA9mon Stadium (USA)\n  Pok\xC3\xA9mon Stadium (Japan)\n  Pok\xC3\xA9mon Stadium 2 (USA)");
        } else {
            message("Not an N64 game file", "That file is not an N64 game file (.z64, .n64 or .v64).");
        }
    }
}

/* ---- paths as the Stadium 0 and Stadium modules see them --------------------------------------------------------------------------- */
/* Pokemon Stadium 0 and Pokemon Stadium run in a sandbox (WebAssembly translated to C): they see the files below one host folder, the "root",
 * as "/". Linux: the root is "/", so every path is the same. Windows: the drive the trilogy is on ("C:/"), so C:\Games\x.z64 is /Games/x.z64.
 * Android: the app's own folder (the game files are copied there). Switch: the SD card ("sdmc:/"). Pokemon Stadium 2 sees host paths. */
static const char *shell_root(void)
{
#if defined(__SWITCH__)
    return "sdmc:/";
#elif defined(__ANDROID__)
    static char root[TRI_PATH + 2];                                     /* with its final '/': the shell joins root and home as they are */
    snprintf(root, sizeof root, "%s%s", gData, gData[0] && gData[strlen(gData) - 1] == '/' ? "" : "/");
    return root;
#elif defined(_WIN32)
    static char drive[4];
    snprintf(drive, sizeof drive, "%c:/", gData[0] ? gData[0] : 'C');
    return drive;
#else
    return "/";
#endif
}

static void to_game(int g, const char *host, char *out, size_t n)
{
    size_t i;
    if (g == GAME_KYUJO2 || !host[0]) { snprintf(out, n, "%s", host); return; }
#if defined(__SWITCH__)
    snprintf(out, n, "%s", !strncmp(host, "sdmc:", 5) ? host + 5 : host);
#elif defined(__ANDROID__)
    {
        size_t r = strlen(gData);
        snprintf(out, n, "%s", !strncmp(host, gData, r) ? (host[r] == '/' ? host + r : host) : host);
    }
#elif defined(_WIN32)
    snprintf(out, n, "%s", (host[1] == ':' && (host[0] | 32) == (gData[0] | 32)) ? host + 2 : host);
#else
    snprintf(out, n, "%s", host);
#endif
    for (i = 0; out[i]; i++) if (out[i] == '\\') out[i] = '/';
}

static void to_host(int g, const char *game, char *out, size_t n)
{
    if (g == GAME_KYUJO2 || game[0] != '/') { snprintf(out, n, "%s", game); return; }
#if defined(__SWITCH__)
    snprintf(out, n, "sdmc:%s", game);
#elif defined(__ANDROID__)
    snprintf(out, n, "%s%s", gData, game);
#elif defined(_WIN32)
    {
        size_t i;
        snprintf(out, n, "%c:%s", gData[0], game);
        for (i = 0; out[i]; i++) if (out[i] == '/') out[i] = '\\';
    }
#else
    snprintf(out, n, "%s", game);
#endif
}

/* ---- the games' own settings files ---------------------------------------------------------------------------------- */
/* Kyujo2 sets up its keyboard itself only when it finds no settings file: a file made here carries the same keys. */
/* The controls, the same in all three games: the keyboard keys and every gamepad's assignment (lines keyboard_port, deadzone, key_<button>,
 * profile<n>_...; the three games share this settings format). The trilogy keeps them in controls.cfg, gives them to the game before it starts and
 * takes back what the player changed in the game's controller menu after it. The first set is the layout Stadium 0 and Stadium start with
 * (Stadium 2's own first layout swapped A and B). */
static const char *kDefaultControls =
    "keyboard_port=1\ndeadzone=24\n"
    "key_a=X,SPACE\nkey_b=Z,BACKSPACE\nkey_z=C\nkey_start=ENTER\nkey_dup=W\nkey_ddown=S\nkey_dleft=A\nkey_dright=D\nkey_l=Q\nkey_r=E\n"
    "key_cup=I\nkey_cdown=K\nkey_cleft=J\nkey_cright=L\nkey_stick_up=UP\nkey_stick_down=DOWN\nkey_stick_left=LEFT\nkey_stick_right=RIGHT\n";

static int is_control_line(const char *line)
{
    if (!strncmp(line, "key_", 4) || !strncmp(line, "keyboard_port=", 14) || !strncmp(line, "deadzone=", 9)) return 1;
    return !strncmp(line, "profile", 7) && line[7] >= '0' && line[7] <= '9';
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n = 0;
    char *t;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
    rewind(f);
    if (n < 0 || n > (1 << 20) || !(t = (char *)calloc(1, (size_t)n + 1))) { fclose(f); return NULL; }
    if (n && fread(t, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(t); return NULL; }
    fclose(f);
    return t;
}

/* The value of "key=" in a settings text, into out ("" if absent). */
static void cfg_get(const char *text, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *line = text;
    out[0] = 0;
    while (line && *line) {
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            const char *v = line + kl + 1;
            size_t len = strcspn(v, "\r\n");
            if (len >= n) len = n - 1;
            memcpy(out, v, len); out[len] = 0;
            return;
        }
        line = strchr(line, '\n');
        if (line) line++;
    }
}

/* Sets keys in the game's settings file: lines that are there are replaced, the others added. */
static void cfg_set(int g, const char *data_dir, int n, const char *const *keys, const char *const *vals)
{
    char path[TRI_PATH], *text, *out, *o;
    const char *line;
    int i, *seen;
    size_t cap;
    FILE *f;
    path_join(path, sizeof path, data_dir, kGames[g].cfg);
    text = read_text(path);
    if (!text) text = strdup("");
    if (!text) return;
    cap = strlen(text) + 64;
    for (i = 0; i < n; i++) cap += strlen(keys[i]) + strlen(vals[i]) + 4;
    out = (char *)malloc(cap);
    seen = (int *)calloc((size_t)n + 1, sizeof *seen);
    if (!out || !seen) { free(text); free(out); free(seen); return; }
    o = out;
    for (line = text; *line;) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line + 1) : strlen(line);
        int hit = -1;
        for (i = 0; i < n && hit < 0; i++) {
            size_t kl = strlen(keys[i]);
            if (!strncmp(line, keys[i], kl) && line[kl] == '=') hit = i;
        }
        if (hit >= 0) { if (!seen[hit]) o += sprintf(o, "%s=%s\n", keys[hit], vals[hit]); seen[hit] = 1; }
        else { memcpy(o, line, len); o += len; if (!end) *o++ = '\n'; }
        line += len;
    }
    for (i = 0; i < n; i++) if (!seen[i]) o += sprintf(o, "%s=%s\n", keys[i], vals[i]);
    f = fopen(path, "wb");
    if (f) { fwrite(out, 1, (size_t)(o - out), f); fclose(f); }
    free(text); free(out); free(seen);
}

/* The control lines of a settings text, in order (a new string). */
static char *control_lines(const char *text)
{
    size_t cap = (text ? strlen(text) : 0) + 1;
    char *out = (char *)malloc(cap), *o = out;
    const char *line;
    if (!out) return NULL;
    for (line = text ? text : ""; *line;) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line + 1) : strlen(line);
        if (is_control_line(line)) { memcpy(o, line, len); o += len; if (!end) *o++ = '\n'; }
        line += len;
    }
    *o = 0;
    return out;
}

static void controls_path(char *p, size_t n) { path_join(p, n, gData, "controls.cfg"); }

/* key=value in a settings text, in place: the line is replaced, or added at the end. *text is reallocated. */
static void text_set(char **text, const char *key, const char *val)
{
    size_t kl = strlen(key), n = strlen(*text);
    char *line = *text, *out;
    while (line && *line) {
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            char *end = line + strcspn(line, "\n");
            size_t head = (size_t)(line - *text), tail = strlen(end);
            out = (char *)malloc(head + kl + strlen(val) + 2 + tail + 1);
            if (!out) return;
            memcpy(out, *text, head);
            sprintf(out + head, "%s=%s", key, val);
            strcat(out, end);
            free(*text);
            *text = out;
            return;
        }
        line = strchr(line, '\n');
        if (line) line++;
    }
    out = (char *)malloc(n + kl + strlen(val) + 4);
    if (!out) return;
    sprintf(out, "%s%s%s=%s\n", *text, n && (*text)[n - 1] != '\n' ? "\n" : "", key, val);
    free(*text);
    *text = out;
}

static void controls_save(const char *text)
{
    char cp[TRI_PATH];
    FILE *f;
    controls_path(cp, sizeof cp);
    if ((f = fopen(cp, "wb")) != NULL) { fputs(text, f); fclose(f); }
}

/* ---- the gamepads: their button layout in the shared controls ------------------------------------------------------------------------ */
/* The games keep one profile per gamepad in the controls (profile<n>_name = "<the pad's name> #<its place>", as the games name a pad), made when
 * a game first sees that pad. The trilogy makes them itself for the pads it sees, with the Nintendo layout: N64 A on the right face button (B on
 * an Xbox pad, circle on a PlayStation pad), N64 B on the bottom and left ones; the games' own first layout had A at the bottom. Nintendo pads
 * report their buttons by their labels (the games' SDL setting), so for them the games' layout already is the Nintendo one. */
#define PROFILES 8
static const char *const kPadActs[] = { "a", "b", "z", "start", "l", "r", "cup", "cdown", "cleft", "cright", "dup", "ddown", "dleft", "dright",
                                        "stick_up", "stick_down", "stick_left", "stick_right", "menu" };
static const char *const kPadActLabel[] = { "A", "B", "Z", "Start", "L", "R", "C-up", "C-down", "C-left", "C-right", "D-pad up", "D-pad down",
                                            "D-pad left", "D-pad right", "Stick up", "Stick down", "Stick left", "Stick right", "Open the game's menu" };
#define PAD_ACTS ((int)(sizeof kPadActs / sizeof kPadActs[0]))
#define KEY_ACTS (PAD_ACTS - 1)                       /* the keyboard opens the menu with F1 or Esc */
static const char *const kNintendoLayout[PAD_ACTS] = { "B", "A,X", "LT,RT", "START", "LB", "RB", "RS_UP", "RS_DOWN", "RS_LEFT", "RS_RIGHT",
                                                       "DUP", "DDOWN", "DLEFT", "DRIGHT", "none", "none", "none", "none", "BACK" };
static const char *const kLabelLayout[PAD_ACTS] = { "A", "X,B", "LT,RT", "START", "LB", "RB", "RS_UP", "RS_DOWN", "RS_LEFT", "RS_RIGHT",
                                                    "DUP", "DDOWN", "DLEFT", "DRIGHT", "none", "none", "none", "none", "BACK" };
static const char *const kDefaultKeys[KEY_ACTS] = { "X,SPACE", "Z,BACKSPACE", "C", "ENTER", "Q", "E", "I", "K", "J", "L", "W", "S", "A", "D",
                                                    "UP", "DOWN", "LEFT", "RIGHT" };

static int pad_name_is_nintendo(const char *name)
{
    return strstr(name, "Nintendo") || strstr(name, "Switch") || strstr(name, "Joy-Con") || strstr(name, "Joy Con");
}

/* the profile number (1..PROFILES) of the pad called `name`, or 0 */
static int profile_find(const char *text, const char *name)
{
    char key[32], v[128];
    int n;
    for (n = 1; n <= PROFILES; n++) {
        snprintf(key, sizeof key, "profile%d_name", n);
        cfg_get(text, key, v, sizeof v);
        if (v[0] && !strcmp(v, name)) return n;
    }
    return 0;
}

static void profile_write_layout(char **text, int n, const char *name)
{
    const char *const *lay = pad_name_is_nintendo(name) ? kLabelLayout : kNintendoLayout;
    char key[48];
    int a;
    for (a = 0; a < PAD_ACTS; a++) { snprintf(key, sizeof key, "profile%d_%s", n, kPadActs[a]); text_set(text, key, lay[a]); }
}

/* A new profile for the pad called `name` (the N64 controller `port`), with the Nintendo layout; 0 when all are taken. */
static int profile_add(char **text, const char *name, int port)
{
    char key[48], v[16];
    int n;
    for (n = 1; n <= PROFILES; n++) {
        snprintf(key, sizeof key, "profile%d_name", n);
        cfg_get(*text, key, v, sizeof v);
        if (!v[0]) break;
    }
    if (n > PROFILES) return 0;
    snprintf(key, sizeof key, "profile%d_name", n); text_set(text, key, name);
    snprintf(key, sizeof key, "profile%d_generic", n); text_set(text, key, "0");
    snprintf(key, sizeof key, "profile%d_port", n); snprintf(v, sizeof v, "%d", port); text_set(text, key, v);
    snprintf(key, sizeof key, "profile%d_deadzone", n); text_set(text, key, "24");
    profile_write_layout(text, n, name);
    return n;
}

#ifndef __SWITCH__
static SDL_GameController *gPad[4];
static SDL_JoystickID gPadId[4];
static void pad_name(int slot, char *out, size_t n)
{
    const char *nm = gPad[slot] ? SDL_GameControllerName(gPad[slot]) : NULL;
    snprintf(out, n, "%.40s #%d", nm ? nm : "Controller", slot + 1);            /* as the games name it (their SDL front) */
}
static int pad_slot_of(SDL_JoystickID id)
{
    int i;
    for (i = 0; i < 4; i++) if (gPad[i] && gPadId[i] == id) return i;
    return -1;
}
static void pad_added(int index)
{
    int slot;
    SDL_GameController *c;
    for (slot = 0; slot < 4 && gPad[slot]; slot++) {}
    if (slot >= 4 || !(c = SDL_GameControllerOpen(index))) return;
    if (pad_slot_of(SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c))) >= 0) { SDL_GameControllerClose(c); return; }   /* already open */
    gPad[slot] = c;
    gPadId[slot] = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c));
}
static void pad_removed(SDL_JoystickID id)
{
    int slot = pad_slot_of(id);
    if (slot < 0) return;
    SDL_GameControllerClose(gPad[slot]);
    gPad[slot] = NULL;
}
static int pad_is_nintendo(SDL_JoystickID id)
{
    SDL_GameController *c = SDL_GameControllerFromInstanceID(id);
    SDL_GameControllerType t = c ? SDL_GameControllerGetType(c) : SDL_CONTROLLER_TYPE_UNKNOWN;
    return t == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO || t == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
           t == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT || t == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
}
#endif

/* The shared controls as text (made with the first layout if there are none yet), with the one-time change to the Nintendo layout and a profile
 * for every gamepad connected now. Written back when something changed. The caller frees it. */
static char *controls_text(void)
{
    char cp[TRI_PATH], key[48], v[128];
    char *text, *before;
    int n;
    controls_path(cp, sizeof cp);
    text = read_text(cp);
    if (!text || !strchr(text, '=')) { free(text); text = strdup(kDefaultControls); }
    if (!text) return NULL;
    before = strdup(text);
    if (gCfg.pad_layout < 2) {
        /* the profiles the games made with their first layout (A at the bottom) get the Nintendo one; a layout the player changed stays */
        for (n = 1; n <= PROFILES; n++) {
            char a[64], b[64];
            snprintf(key, sizeof key, "profile%d_name", n); cfg_get(text, key, v, sizeof v);
            if (!v[0] || pad_name_is_nintendo(v)) continue;
            snprintf(key, sizeof key, "profile%d_a", n); cfg_get(text, key, a, sizeof a);
            snprintf(key, sizeof key, "profile%d_b", n); cfg_get(text, key, b, sizeof b);
            if (!strcmp(a, "A") && !strcmp(b, "X,B")) {
                snprintf(key, sizeof key, "profile%d_a", n); text_set(&text, key, "B");
                snprintf(key, sizeof key, "profile%d_b", n); text_set(&text, key, "A,X");
            }
        }
        gCfg.pad_layout = 2;
        config_save(gCfgPath);
    }
#ifndef __SWITCH__
    for (n = 0; n < 4; n++) {
        char name[96];
        if (!gPad[n]) continue;
        pad_name(n, name, sizeof name);
        if (!profile_find(text, name)) profile_add(&text, name, n + 1);
    }
#endif
    if (!before || strcmp(before, text)) controls_save(text);
    free(before);
    return text;
}

/* Before a game: its control lines become the trilogy's (the others of its settings stay). */
static void give_controls(int g, const char *data_dir)
{
    char path[TRI_PATH], *text, *shared, *mine, *out, *o;
    const char *line;
    FILE *f;
    shared = controls_text();
    if (!shared) return;
    mine = control_lines(shared);
    path_join(path, sizeof path, data_dir, kGames[g].cfg);
    text = read_text(path);
    out = (char *)malloc((text ? strlen(text) : 0) + (mine ? strlen(mine) : 0) + 128);
    if (out && mine) {
        o = out;
        for (line = text ? text : ""; *line;) {
            const char *end = strchr(line, '\n');
            size_t len = end ? (size_t)(end - line + 1) : strlen(line);
            if (!is_control_line(line)) { memcpy(o, line, len); o += len; if (!end) *o++ = '\n'; }
            line += len;
        }
        o += sprintf(o, "%s", mine);
        if ((f = fopen(path, "wb")) != NULL) { fwrite(out, 1, (size_t)(o - out), f); fclose(f); }
    }
    free(text); free(shared); free(mine); free(out);
}

/* After a game: a change made in its controller menu (keys, a gamepad's buttons, a new gamepad) becomes the trilogy's, for all three games. */
static void collect_controls(int g)
{
    char data[TRI_PATH], path[TRI_PATH], cp[TRI_PATH], *text, *mine, *shared, *sharedl;
    FILE *f;
    game_data(g, data, sizeof data);
    path_join(path, sizeof path, data, kGames[g].cfg);
    if (!(text = read_text(path))) return;
    mine = control_lines(text);
    controls_path(cp, sizeof cp);
    shared = read_text(cp);
    sharedl = control_lines(shared);
    if (mine && mine[0] && (!sharedl || strcmp(mine, sharedl)) && (f = fopen(cp, "wb")) != NULL) { fputs(mine, f); fclose(f); }
    free(text); free(mine); free(shared); free(sharedl);
}

/* Kyujo0 and Kyujo (WebAssembly shell) store widescreen as fill_screen; Kyujo2 (native) stores it as widescreen. */
static const char *opt_key(int g, int i)
{
    if (i == 1 && g != GAME_KYUJO2) return "fill_screen";
    return kOptKeys[i];
}

/* Gives the game the shared options (full screen, stretch, scaling, volume) and the Transfer Pak cartridges. Gold, Silver and Crystal are left
 * out for Pokemon Stadium 0 and Pokemon Stadium (they only read Red, Blue, Yellow and Green), so those ports stay empty there. */
static void prepare_game_settings(int g, const char *data_dir)
{
    static char vals[6][16];
    static char keyname[8][16];
    const char *keys[16], *v[16];
    int i, k = 0;
    gWroteOpt[0] = gCfg.fullscreen; gWroteOpt[1] = gCfg.widescreen; gWroteOpt[2] = gCfg.scale_style; gWroteOpt[3] = gCfg.volume;
    for (i = 0; i < 4; i++) { snprintf(vals[i], 16, "%d", gWroteOpt[i]); keys[k] = opt_key(g, i); v[k] = vals[i]; k++; }
    snprintf(vals[4], 16, "1"); keys[k] = "pak_setup_done"; v[k] = vals[4]; k++;
    if (!(gCfg.cheats_on & (1 << g)) || (g == GAME_KYUJO2 && !(gCfg.cheats_on & 8))) {        /* the cheats are on in all three games at first (and re-enabled once for Stadium 2 after 0.8.1 unified saves/); the game's own switch decides after that */
        snprintf(vals[5], 16, "1"); keys[k] = "cheats"; v[k] = vals[5]; k++;
        gCfg.cheats_on |= (1 << g) | (g == GAME_KYUJO2 ? 8 : 0);
        config_save(gCfgPath);
    }
    if (g != GAME_KYUJO2) {                    /* the Stadium modules: the ROM through their settings as well (the Switch shell takes no arguments) */
        static char rom[TRI_PATH];
        to_game(g, gCfg.rom[g], rom, sizeof rom);
        keys[k] = "game_rom"; v[k] = rom; k++;
    }
    for (i = 0; i < 4; i++) {
        int gen1 = 0, usable = gCfg.pak_rom[i][0] && plat_is_file(gCfg.pak_rom[i]) && gb_cart_name(gCfg.pak_rom[i], &gen1);
        if (usable && g != GAME_KYUJO2 && !gen1) usable = 0;
        to_game(g, usable ? gCfg.pak_rom[i] : "", gWrotePak[i][0], TRI_PATH);
        to_game(g, usable ? gCfg.pak_save[i] : "", gWrotePak[i][1], TRI_PATH);
        snprintf(keyname[i * 2], 16, "p%d_rom", i + 1);
        snprintf(keyname[i * 2 + 1], 16, "p%d_save", i + 1);
        keys[k] = keyname[i * 2]; v[k] = gWrotePak[i][0]; k++;
        keys[k] = keyname[i * 2 + 1]; v[k] = gWrotePak[i][1]; k++;
    }
    cfg_set(g, data_dir, k, keys, v);
    give_controls(g, data_dir);
}

/* The Switch launcher is not running while a game runs: what was given to the game is written down here, and the next
 * start of the launcher (the game's "Exit to Main Menu" loads it) collects the game's changes from it. */
#ifdef __SWITCH__
static void remember_launch(int g)
{
    char p[TRI_PATH];
    FILE *f;
    int i;
    path_join(p, sizeof p, gData, "last-launch.txt");
    if (!(f = fopen(p, "w"))) return;
    fprintf(f, "%d\n", g);
    for (i = 0; i < 4; i++) fprintf(f, "%d\n", gWroteOpt[i]);
    for (i = 0; i < 4; i++) fprintf(f, "%s\n%s\n", gWrotePak[i][0], gWrotePak[i][1]);
    fclose(f);
}
static void collect_game_paks(int g);
static void collect_last_launch(void)
{
    char p[TRI_PATH], line[TRI_PATH];
    FILE *f;
    int g = -1, i;
    path_join(p, sizeof p, gData, "last-launch.txt");
    if (!(f = fopen(p, "r"))) return;
    if (fgets(line, sizeof line, f)) g = atoi(line);
    for (i = 0; i < 4; i++) if (fgets(line, sizeof line, f)) gWroteOpt[i] = atoi(line);
    for (i = 0; i < 8; i++) {
        if (!fgets(line, sizeof line, f)) line[0] = 0;
        line[strcspn(line, "\r\n")] = 0;
        snprintf(gWrotePak[i / 2][i % 2], TRI_PATH, "%s", line);
    }
    fclose(f);
    remove(p);
    if (g >= 0 && g < GAME_COUNT) { collect_game_paks(g); collect_controls(g); gSel = g; }
}
#endif

/* After the game: a cartridge the player changed in the game's own menu becomes the trilogy's, for all three games. */
static void collect_game_paks(int g)
{
    char data[TRI_PATH], path[TRI_PATH], key[16], rom[TRI_PATH], save[TRI_PATH], *text;
    int i, changed = 0;
    game_data(g, data, sizeof data);
    path_join(path, sizeof path, data, kGames[g].cfg);
    if (!(text = read_text(path))) return;
    for (i = 0; i < 4; i++) {
        snprintf(key, sizeof key, "p%d_rom", i + 1); cfg_get(text, key, rom, sizeof rom);
        snprintf(key, sizeof key, "p%d_save", i + 1); cfg_get(text, key, save, sizeof save);
        if (strcmp(rom, gWrotePak[i][0]) || strcmp(save, gWrotePak[i][1])) {
            to_host(g, rom, gCfg.pak_rom[i], TRI_PATH);
            to_host(g, save, gCfg.pak_save[i], TRI_PATH);
            changed = 1;
        }
    }
    /* the shared options: one changed in the game (F11, its Options page) is now the trilogy's */
    for (i = 0; i < 4; i++) {
        char v[32];
        int *dst[4] = { &gCfg.fullscreen, &gCfg.widescreen, &gCfg.scale_style, &gCfg.volume };
        cfg_get(text, opt_key(g, i), v, sizeof v);
        if (v[0] && atoi(v) != gWroteOpt[i]) { *dst[i] = atoi(v); changed = 1; }
    }
    if (gCfg.scale_style < 0 || gCfg.scale_style > 2) gCfg.scale_style = 0;
    if (gCfg.volume < 0 || gCfg.volume > 100) gCfg.volume = 100;
    free(text);
    if (changed) config_save(gCfgPath);
}

static void draw_frame(void);
static void present(void);
#ifdef __SWITCH__
static void switch_leave_menu(void);
#endif
static void open_paks(int then_launch);
static void scan_carts(const char *dir, int depth);
static void set_pak(int port, const char *rom);

static char gQuitGame[TRI_PATH], gQuitEnv[TRI_PATH + 32];

/* After a game: did the player choose "Quit Stadium Trilogy" in its menu? (the file is used once) */
static int quit_requested(void)
{
    char p[TRI_PATH];
    path_join(p, sizeof p, gData, "quit-trilogy.txt");
    if (!plat_is_file(p)) return 0;
    remove(p);
    return 1;
}

static void launch(int g)
{
    char exe[TRI_PATH], data[TRI_PATH], gamedir[TRI_PATH], why[600] = "", logp[TRI_PATH], logname[64];
#ifndef _WIN32
    static char env_ld[TRI_PATH + 32];
#endif
    const char *argv[14];
    const char *env[14];
    int a = 0, e = 0;
    if (!gInstalled[g]) {
        message("Not built in", "This game is not built into this copy of the trilogy.\n\n"
                "Build it with the trilogy's build script (see BUILDING.md). Pok\xC3\xA9mon Stadium 2 needs your "
                "Pok\xC3\xA9mon Stadium 2 (USA) and Pok\xC3\xA9mon Stadium (USA) files while it is built.");
        return;
    }
    if (!rom_ok(g)) {
        /* the folder question at once: once the file is found there, the game starts (finish_search, use_dropped_or_picked) */
        char text[600];
        snprintf(text, sizeof text, "%s needs your own copy of\n  %s\n(a .z64, .n64 or .v64 file).\n\n"
#ifdef __ANDROID__
                 "Tap to choose the folder that holds it: the game starts\nas soon as its file is found there.",
#else
                 "Enter (or A, or a click): choose the folder that holds it;\nthe game starts as soon as its file is found there.\n"
                 "You can also drop the file onto this window.  Esc: not now.",
#endif
                 kGames[g].title, kGames[g].needs);
        message("Game file needed", text);
        gMsgFind = 1;
        gLaunchAfterFind = g;
        return;
    }
    if (!gCfg.pak_setup_done) {               /* once, before the first game: the Game Boy cartridges for all three */
        open_paks(g);
        return;
    }
    const char *sid = game_session_id(g, gCfg.rom[g]);
    game_exe(g, sid, exe, sizeof exe);
    game_data(g, data, sizeof data);
    path_parent(exe, gamedir, sizeof gamedir);
    plat_mkdirs(data);
    prepare_game_settings(g, data);
    snprintf(logname, sizeof logname, "%s-log.txt", kGames[g].id);
    path_join(logp, sizeof logp, data, logname);
    argv[a++] = exe;
    {   /* "Quit Stadium Trilogy" in the game's menu leaves this file; the menu then closes as well (child_poll; the Switch: the game itself) */
        char qhost[TRI_PATH];
        path_join(qhost, sizeof qhost, gData, "quit-trilogy.txt");
        remove(qhost);
        to_game(g, qhost, gQuitGame, sizeof gQuitGame);
#ifdef __ANDROID__
        argv[a++] = "--quit-file"; argv[a++] = gQuitGame;     /* (the game's own process does not inherit this one's environment) */
#endif
    }
    if (g == GAME_KYUJO2) { argv[a++] = gCfg.rom[g]; argv[a++] = data; }
    else {
        /* the sandboxed shell: the root it sees as "/", its own folder and the ROM as it sees them */
        static char home[TRI_PATH], rom[TRI_PATH];
        to_game(g, data, home, sizeof home);
        to_game(g, gCfg.rom[g], rom, sizeof rom);
        argv[a++] = "--root"; argv[a++] = shell_root(); argv[a++] = "--home"; argv[a++] = home; argv[a++] = "--rom"; argv[a++] = rom;
    }
    argv[a] = NULL;
    env[e++] = "KYUJO_NO_SETUP_PAGE=1";
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    {
        static char env_game[48];
        snprintf(env_game, sizeof env_game, "TRILOGY_GAME=%s", sid);
        env[e++] = env_game;
        /* Stadium 0 and Stadium: their log in their folder (kyujo-sdl-log.txt / kyujo0-sdl-log.txt) on every desktop system; on Windows nothing
         * else keeps it (the program has no console), and it holds the speed figures a slow run is judged by */
        if (g != GAME_KYUJO2) env[e++] = "KYUJO_SDL_LOG=1";
        snprintf(gQuitEnv, sizeof gQuitEnv, "KYUJO_TRILOGY_QUIT_FILE=%s", gQuitGame);
        env[e++] = gQuitEnv;
        {   /* the game's window opens where this one was (windowed rect), and inherits fullscreen state; it writes its final state back on exit */
            static char env_win[64], env_full[32], env_wout[TRI_PATH + 32], env_ppid[40];
            char wout[TRI_PATH];
            unsigned long ppid = plat_current_pid();
            fe_remember_windowed();
            if (gWinW >= 640 && gWinH >= 480) {
                int x = gHaveWinPos ? gWinX : -100000;
                int y = gHaveWinPos ? gWinY : -100000;
                snprintf(env_win, sizeof env_win, "TRILOGY_WINDOW=%d,%d,%d,%d", x, y, gWinW, gWinH);
                env[e++] = env_win;
            }
            snprintf(env_full, sizeof env_full, "TRILOGY_FULLSCREEN=%d", gCfg.fullscreen ? 1 : 0);
            env[e++] = env_full;
            path_join(wout, sizeof wout, gData, "window-state.txt");
            remove(wout);
            snprintf(env_wout, sizeof env_wout, "TRILOGY_WINDOW_OUT=%s", wout);
            env[e++] = env_wout;
            if (ppid) { snprintf(env_ppid, sizeof env_ppid, "TRILOGY_PARENT_PID=%lu", ppid); env[e++] = env_ppid; }
        }
    }
#endif        /* the games' own first-start Game Pak page: the trilogy has its own */
#ifndef _WIN32
    {
        /* Kyujo2 uses SDL2: the copy in the game's own lib/ folder, or the one the launcher carries */
        char lib[TRI_PATH];
        const char *old = getenv("LD_LIBRARY_PATH");
        path_join(lib, sizeof lib, gamedir, "lib");
        if (!plat_is_dir(lib)) path_join(lib, sizeof lib, plat_exe_dir(), "lib");
        if (plat_is_dir(lib)) {
            snprintf(env_ld, sizeof env_ld, "LD_LIBRARY_PATH=%s%s%s", lib, old && *old ? ":" : "", old ? old : "");
            env[e++] = env_ld;
        }
    }
#endif
    env[e] = NULL;
    gCfg.last_game = g;
    config_save(gCfgPath);
#ifdef __SWITCH__
    /* the Switch: the game runs here and now, in this process. The menu has not used the graphics driver (it draws to the frame buffer), so
     * the game starts as it would on its own. When it ends ("Return to Stadium Selection"), the file below makes it load this program again,
     * which shows the menu (patches/kyujo*-switch-return.patch); the game ends the process itself. */
    {
        FILE *f;
        char marker[TRI_PATH];
        int code;
        path_join(marker, sizeof marker, gData, "return-to-menu.txt");
        if ((f = fopen(marker, "w")) != NULL) { fprintf(f, "%s\n", plat_self_exe()); fclose(f); }
        remember_launch(g);
        config_save(gCfgPath);
        setenv("KYUJO_NO_SETUP_PAGE", "1", 1);
        setenv("KYUJO_TRILOGY_GAME", sid, 1);
        setenv("KYUJO_TRILOGY_RETURN_FILE", marker, 1);
        setenv("KYUJO_TRILOGY_QUIT_FILE", gQuitGame, 1);         /* "Quit Stadium Trilogy": the game then goes back to the Homebrew Menu instead */
        switch_leave_menu();                   /* the frame buffer goes back to the system before the game opens its window */
        {
            TrilogyMain entry = (g == GAME_KYUJO) ? trilogy_kyujo_module(rom_kyujo_revision(gCfg.rom[g])) : trilogy_module(g);
            code = entry ? entry(a, (char **)argv) : 2;
        }
        exit(code);
    }
#endif
    gChild = plat_spawn(argv, env, gamedir, g == GAME_KYUJO2 ? NULL : logp, why, sizeof why);
    if (!gChild) { message("The game could not start", why); return; }
    gChildGame = g;
    gChildStart = SDL_GetTicks();
#ifdef _WIN32
    /* Keep the launcher as the foreground window until the game creates its own visible window, so Windows grants foreground focus to the game instead of another app underneath. */
    {
        Uint32 t0 = SDL_GetTicks();
        while (SDL_GetTicks() - t0 < 2500u) {
            SDL_PumpEvents();
            if (plat_child_window_ready(gChild)) break;
            SDL_Delay(15);
        }
    }
#endif
    fe_hide();
}

static void child_poll(void)
{
    int code = 0;
    if (!gChild || !plat_child_done(gChild, &code)) return;
    gChild = NULL;
    collect_game_paks(gChildGame);
    collect_controls(gChildGame);
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    fe_apply_window_state_file();
#endif
    if (quit_requested()) { gQuit = 1; return; }          /* "Quit Stadium Trilogy" in the game: the whole trilogy ends */
    fe_show();
#ifdef __ANDROID__
    if (code == 75) {                          /* the game's Restart: start it again (its old process has ended by now) */
        int g = gChildGame;
        gChildGame = -1;
        SDL_Delay(400);
        launch(g);
        return;
    }
#endif
    if (code != 0 && SDL_GetTicks() - gChildStart < 8000) {
        char data[TRI_PATH], text[1400];
        game_data(gChildGame, data, sizeof data);
        snprintf(text, sizeof text, "%s stopped right after it started (exit code %d).\n\nIts log file is in\n%s\n\n"
                 "Check that the game file is the right one; the log says what went wrong.", kGames[gChildGame].title, code, data);
        message("The game stopped", text);
    }
    gChildGame = -1;
    if (gPlayOnly && gScreen != SCR_MESSAGE) gQuit = 1;
}

/* ---- the browser -------------------------------------------------------------------------------------------------- */
static void browse_open(const char *dir, int game)
{
    int n, i, k = 0;
    if (!gEnt) gEnt = (DirEntry *)malloc(sizeof *gEnt * BROWSE_MAX);
    if (!gEnt) return;
    snprintf(gBrowseDir, sizeof gBrowseDir, "%s", dir);
    n = plat_list_dir(dir, gEnt, BROWSE_MAX);
    if (n < 0) n = 0;
    for (i = 0; i < n; i++)                                   /* only folders and N64 (or Game Boy) game files */
        if (gEnt[i].is_dir || (gBrowseGb ? gb_name_plausible(gEnt[i].name) : rom_name_plausible(gEnt[i].name))) gEnt[k++] = gEnt[i];
    gEntN = k;
    gBrowseSel = 0; gBrowseTop = 0;
    gBrowseGame = game;
    gScreen = SCR_BROWSE;
}

static void browse_start(int game)
{
    gBrowseGb = 0;
    char start[TRI_PATH] = "";
    if (game >= 0 && gCfg.rom[game][0]) path_parent(gCfg.rom[game], start, sizeof start);
    else if (gCfg.rom_dirs[0][0]) snprintf(start, sizeof start, "%s", gCfg.rom_dirs[0]);
    else { char dirs[8][TRI_PATH]; int n = 0; plat_home_dirs(dirs, &n, 8); if (n) snprintf(start, sizeof start, "%s", dirs[0]); }
    if (!plat_is_dir(start)) start[0] = 0;
#ifndef _WIN32
    if (!start[0]) strcpy(start, "/");
#endif
    browse_open(start, game);
}

/* rows: 0 "Use this folder" (when not at the drive list), 1 "Up one folder" (when there is a parent), then the entries */
static int browse_has_use(void) { return gBrowseDir[0] != 0; }
static int browse_has_up(void)
{
#ifdef _WIN32
    return gBrowseDir[0] != 0;
#else
    return strcmp(gBrowseDir, "/") != 0;
#endif
}
static int browse_rows(void) { return browse_has_use() + browse_has_up() + gEntN; }

static void browse_activate(void)
{
    int r = gBrowseSel;
    char p[TRI_PATH];
    if (browse_has_use()) {
        if (r == 0) {
            if (gBrowseGb) { config_add_rom_dir(gBrowseDir); config_save(gCfgPath); scan_carts(gBrowseDir, 2); gScreen = SCR_PAKPICK; return; }
            gScreen = SCR_SETTINGS; use_dropped_or_picked(gBrowseDir); return;
        }
        r--;
    }
    if (browse_has_up()) {
        if (r == 0) { path_parent(gBrowseDir, p, sizeof p); browse_open(p, gBrowseGame); return; }
        r--;
    }
    if (r < 0 || r >= gEntN) return;
    path_join(p, sizeof p, gBrowseDir, gEnt[r].name);
    if (gEnt[r].is_dir) browse_open(p, gBrowseGame);
    else if (gBrowseGb) {
        if (gb_cart_name(p, NULL)) { set_pak(gPakPort, p); gScreen = SCR_PAKS; }
        else message("Not a Pok\xC3\xA9mon cartridge", "The Transfer Pak games are Pok\xC3\xA9mon Red, Blue, Yellow and Green\n"
                     "(all three Stadium games) and Gold, Silver and Crystal (Pok\xC3\xA9mon Stadium 2).");
    }
    else { gScreen = SCR_SETTINGS; use_dropped_or_picked(p); }
}

#ifdef __ANDROID__
static int gImporting;                      /* the system's folder picker is open, or the files are being copied */
#endif
static void find_game_files(void)
{
    char dir[TRI_PATH];
#ifdef __ANDROID__
    /* Android keeps the player's files out of an app's reach: the system's folder picker, then the activity copies the game files
     * (and the Game Boy games with their saves) into the app's own roms folder, where the launcher and the games read them. */
    path_join(dir, sizeof dir, gData, "roms");
    if (android_import_start(dir)) gImporting = 1;
    return;
#endif
    if (plat_pick_folder(dir, sizeof dir)) use_dropped_or_picked(dir);
    else browse_start(-1);
}

/* ---- Game Boy Game Paks (the Transfer Pak cartridges all three games use) ------------------------------------------- */
static void add_cart(const char *path)
{
    int gen1 = 0, i;
    const char *name;
    char save[TRI_PATH];
    if (gCartN >= CARTS_MAX) return;
    for (i = 0; i < gCartN; i++) if (!strcmp(gCarts[i].path, path)) return;
    if (!(name = gb_cart_name(path, &gen1))) return;              /* only the Pokemon cartridges the games can use */
    snprintf(gCarts[gCartN].path, TRI_PATH, "%s", path);
    gCarts[gCartN].name = name;
    gCarts[gCartN].gen1 = gen1;
    {
        char *dot;
        snprintf(save, sizeof save, "%s", path);
        dot = strrchr(save, '.');
        if (dot && (size_t)(dot - save) + 5 < sizeof save) strcpy(dot, ".sav");
        gCarts[gCartN].has_save = plat_is_file(save);
    }
    gCartN++;
}

static void scan_carts(const char *dir, int depth)
{
    DirEntry *e;
    int n, i;
    if (depth < 0 || !dir[0]) return;
    e = (DirEntry *)malloc(sizeof *e * 512);
    if (!e) return;
    n = plat_list_dir(dir, e, 512);
    for (i = 0; i < n; i++) {
        char full[TRI_PATH];
        path_join(full, sizeof full, dir, e[i].name);
        if (e[i].is_dir) { if (depth > 0) scan_carts(full, depth - 1); }
        else if (gb_name_plausible(e[i].name) && e[i].size <= (8u << 20)) add_cart(full);
    }
    free(e);
}

/* The Pokemon Game Boy cartridges in the folders the launcher knows: its roms folder, the folders of the game files and
 * the remembered folders, and the ones in the Transfer Paks now. */
static void find_carts(void)
{
    char p[TRI_PATH];
    int i;
    gCartN = 0;
    for (i = 0; i < 4; i++) if (gCfg.pak_rom[i][0] && plat_is_file(gCfg.pak_rom[i])) add_cart(gCfg.pak_rom[i]);
    path_join(p, sizeof p, gData, "roms"); scan_carts(p, 2);
    for (i = 0; i < GAME_COUNT; i++) if (gCfg.rom[i][0]) { path_parent(gCfg.rom[i], p, sizeof p); scan_carts(p, 1); }
    for (i = 0; i < ROM_DIRS; i++) scan_carts(gCfg.rom_dirs[i], 2);
}

static const char *pak_label(int port)
{
    static char buf[TRI_PATH + 64];
    int gen1 = 0;
    const char *name;
    if (!gCfg.pak_rom[port][0]) return "Empty";
    if (!plat_is_file(gCfg.pak_rom[port])) return "file missing";
    name = gb_cart_name(gCfg.pak_rom[port], &gen1);
    snprintf(buf, sizeof buf, "%s", name ? name : path_base(gCfg.pak_rom[port]));
    return buf;
}

static void set_pak(int port, const char *rom)
{
    snprintf(gCfg.pak_rom[port], TRI_PATH, "%s", rom ? rom : "");
    gCfg.pak_save[port][0] = 0;                                     /* the save beside it, <rom>.sav, as the games do */
    if (rom && rom[0]) { char dir[TRI_PATH]; path_parent(rom, dir, sizeof dir); config_add_rom_dir(dir); }
    config_save(gCfgPath);
}

/* rows of the Game Pak page: the four controllers, "put them in automatically" (when there are cartridges), the end */
enum { PK_PORT0 = 0, PK_AUTO = 4, PK_DONE = 5, PK_ROWS = 6 };

static void open_paks(int then_launch)
{
    gPakLaunch = then_launch;
    find_carts();
    gPakSel = 0;
    gScreen = SCR_PAKS;
}

static void paks_finish(void)
{
    int g = gPakLaunch;
    gPakLaunch = -1;
    if (!gCfg.pak_setup_done) { gCfg.pak_setup_done = 1; config_save(gCfgPath); }   /* shown once, like the games' own page */
    gScreen = SCR_HOME;
    if (g >= 0) launch(g);
}

static void paks_auto(void)
{
    /* one of each game, in the order found, into the empty Transfer Paks */
    int port, c;
    for (port = 0, c = 0; port < 4 && c < gCartN; port++) {
        int k, used = 0;
        if (gCfg.pak_rom[port][0]) continue;
        for (; c < gCartN; c++) {
            for (used = 0, k = 0; k < 4; k++)
                if (!strcmp(gCfg.pak_rom[k], gCarts[c].path) || (gCfg.pak_rom[k][0] && gb_cart_name(gCfg.pak_rom[k], NULL) == gCarts[c].name)) used = 1;
            if (!used) break;
        }
        if (c < gCartN) { snprintf(gCfg.pak_rom[port], TRI_PATH, "%s", gCarts[c].path); gCfg.pak_save[port][0] = 0; c++; }
    }
    config_save(gCfgPath);
}

static void paks_activate(int row)
{
    if (row >= PK_PORT0 && row < PK_PORT0 + 4) { gPakPort = row; gPickSel = 0; gPickTop = 0; gScreen = SCR_PAKPICK; }
    else if (row == PK_AUTO) { if (gCartN) paks_auto(); else { gPakPort = 0; gPickSel = 0; gScreen = SCR_PAKPICK; } }
    else if (row == PK_DONE) paks_finish();
}

/* rows of the cartridge list: "Empty", the cartridges found, "Look in another folder..." */
static int pick_rows(void) { return gCartN + 2; }

static void browse_open(const char *dir, int game);
static void pick_activate(int row)
{
    if (row == 0) set_pak(gPakPort, NULL);
    else if (row <= gCartN) set_pak(gPakPort, gCarts[row - 1].path);
    else {
        char start[TRI_PATH] = "";
#ifdef __ANDROID__
        gScreen = SCR_PAKS;
        find_game_files();                     /* Game Boy games come in with the game files */
        return;
#endif
        if (gCfg.pak_rom[gPakPort][0]) path_parent(gCfg.pak_rom[gPakPort], start, sizeof start);
        else if (gCfg.rom_dirs[0][0]) snprintf(start, sizeof start, "%s", gCfg.rom_dirs[0]);
        if (!plat_is_dir(start)) start[0] = 0;
#ifndef _WIN32
        if (!start[0]) strcpy(start, "/");
#endif
        gBrowseGb = 1;
        browse_open(start, -1);
        return;
    }
    gScreen = SCR_PAKS;
}

/* ---- the controls page: the keys and gamepad buttons of the three games (controls.cfg) ------------------------------------------------ */
/* Rows: the device (Left/Right: the keyboard or one of the gamepads the controls know), its N64 buttons, "the first layout", Back. Choosing an N64
 * button waits for the key or gamepad button to give it (Esc cancels). The games read the controls when they start; a change made in a game's own
 * controller menu comes back here too (collect_controls). */
static int gCtlDev;                         /* 0 = keyboard, else a profile number */
static int gCtlSel, gCtlTop, gCtlWait;      /* gCtlWait: waiting for the new key / button of row gCtlSel */
static Uint32 gCtlWaitStart;
static char gCtlNote[160];

static int ctl_acts(void) { return gCtlDev ? PAD_ACTS : KEY_ACTS; }
static int ctl_rows(void) { return 1 + ctl_acts() + 2; }
enum { CTL_DEVICE = 0 };
static int ctl_row_reset(void) { return 1 + ctl_acts(); }
static int ctl_row_back(void) { return 2 + ctl_acts(); }

/* the profiles in the controls, in order (numbers), and their count */
static int ctl_profiles(int *out)
{
    char *text = controls_text(), key[32], v[8];
    int n, k = 0;
    if (!text) return 0;
    for (n = 1; n <= PROFILES; n++) { snprintf(key, sizeof key, "profile%d_name", n); cfg_get(text, key, v, sizeof v); if (v[0]) out[k++] = n; }
    free(text);
    return k;
}

static void controls_open(void)
{
    gCtlDev = 0; gCtlSel = 0; gCtlTop = 0; gCtlWait = 0; gCtlNote[0] = 0;
#ifndef __SWITCH__
    {   /* a gamepad in use: start with its page */
        int prof[PROFILES], n = ctl_profiles(prof), i;
        char *text = controls_text(), name[96];
        for (i = 0; text && i < 4 && gInput == IN_PAD; i++) if (gPad[i]) { pad_name(i, name, sizeof name); gCtlDev = profile_find(text, name); break; }
        free(text);
        (void)n;
    }
#endif
    gScreen = SCR_CONTROLS;
}

static void ctl_device_step(int d)
{
    int prof[PROFILES], n = ctl_profiles(prof), i, cur = 0;
    for (i = 0; i < n; i++) if (prof[i] == gCtlDev) cur = i + 1;
    cur = (cur + d + n + 1) % (n + 1);
    gCtlDev = cur ? prof[cur - 1] : 0;
    gCtlNote[0] = 0;
    if (gCtlSel > ctl_row_back()) gCtlSel = ctl_row_back();
}

static void ctl_key(char *key, size_t n, int act)
{
    if (gCtlDev) snprintf(key, n, "profile%d_%s", gCtlDev, kPadActs[act]);
    else snprintf(key, n, "key_%s", kPadActs[act]);
}

/* The value of row act as the player reads it ("X, SPACE"; "right button" ...). */
static void ctl_value(const char *text, int act, char *out, size_t n)
{
    char key[48], v[128], name[128], *tok, *save;
    int nin = 0;
    ctl_key(key, sizeof key, act);
    cfg_get(text, key, v, sizeof v);
    out[0] = 0;
    if (!v[0] || !strcmp(v, "none")) { snprintf(out, n, "-"); return; }
    if (!gCtlDev) {
        for (tok = strtok_r(v, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? ", " : "", tok);
        return;
    }
    snprintf(key, sizeof key, "profile%d_name", gCtlDev); cfg_get(text, key, name, sizeof name);
    nin = pad_name_is_nintendo(name);
    for (tok = strtok_r(v, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        static const struct { const char *k, *pos, *nin; } kNames[] = {
            { "A", "bottom button", "A" }, { "B", "right button", "B" }, { "X", "left button", "X" }, { "Y", "top button", "Y" },
            { "LB", "L1 / LB", "L" }, { "RB", "R1 / RB", "R" }, { "LT", "L2 / LT", "ZL" }, { "RT", "R2 / RT", "ZR" },
            { "BACK", "Back / Share", "-" }, { "START", "Start / Options", "+" }, { "LSTICK", "left stick click", "left stick click" },
            { "RSTICK", "right stick click", "right stick click" }, { "DUP", "D-pad up", "D-pad up" }, { "DDOWN", "D-pad down", "D-pad down" },
            { "DLEFT", "D-pad left", "D-pad left" }, { "DRIGHT", "D-pad right", "D-pad right" },
            { "LS_UP", "left stick up", "left stick up" }, { "LS_DOWN", "left stick down", "left stick down" },
            { "LS_LEFT", "left stick left", "left stick left" }, { "LS_RIGHT", "left stick right", "left stick right" },
            { "RS_UP", "right stick up", "right stick up" }, { "RS_DOWN", "right stick down", "right stick down" },
            { "RS_LEFT", "right stick left", "right stick left" }, { "RS_RIGHT", "right stick right", "right stick right" } };
        const char *w = tok;
        int i;
        for (i = 0; i < (int)(sizeof kNames / sizeof kNames[0]); i++) if (!strcmp(tok, kNames[i].k)) w = nin ? kNames[i].nin : kNames[i].pos;
        snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? ", " : "", w);
    }
}

static void ctl_set(int act, const char *val)
{
    char *text = controls_text(), key[48];
    if (!text) return;
    ctl_key(key, sizeof key, act);
    text_set(&text, key, val);
    controls_save(text);
    free(text);
}

static void ctl_reset(void)
{
    char *text = controls_text(), key[48], name[128];
    int a;
    if (!text) return;
    if (gCtlDev) {
        snprintf(key, sizeof key, "profile%d_name", gCtlDev); cfg_get(text, key, name, sizeof name);
        profile_write_layout(&text, gCtlDev, name);
    } else for (a = 0; a < KEY_ACTS; a++) { snprintf(key, sizeof key, "key_%s", kPadActs[a]); text_set(&text, key, kDefaultKeys[a]); }
    controls_save(text);
    free(text);
    snprintf(gCtlNote, sizeof gCtlNote, "The first layout is back for this device.");
}

static void ctl_activate(void)
{
    if (gCtlSel == CTL_DEVICE) ctl_device_step(1);
    else if (gCtlSel == ctl_row_reset()) ctl_reset();
    else if (gCtlSel == ctl_row_back()) gScreen = SCR_SETTINGS;
    else {
#ifdef __SWITCH__
        snprintf(gCtlNote, sizeof gCtlNote, "On the Switch, change the buttons in a game's own menu (Controls).");
#else
        if (gCtlDev) {                                      /* the gamepad must be connected to be listened to */
            char *text = controls_text(), key[32], name[128], pn[96];
            int i, on = 0;
            snprintf(key, sizeof key, "profile%d_name", gCtlDev);
            if (text) cfg_get(text, key, name, sizeof name); else name[0] = 0;
            free(text);
            for (i = 0; i < 4; i++) if (gPad[i]) { pad_name(i, pn, sizeof pn); if (!strcmp(pn, name)) on = 1; }
            if (!on) {
                char *hash = strstr(name, " #");
                if (hash) memmove(hash + 1, hash + 2, strlen(hash + 2) + 1);
                snprintf(gCtlNote, sizeof gCtlNote, "Connect %s to change its buttons.", name);
                return;
            }
        }
        gCtlWait = 1;
        gCtlWaitStart = SDL_GetTicks();
        gCtlNote[0] = 0;
#endif
    }
}

#ifndef __SWITCH__
/* While waiting for a new key or button: the event, if it gives one. Returns 1 when the event was used. */
static const char *ctl_key_name(SDL_Keycode k)
{
    static char one[2];
    static const struct { SDL_Keycode k; const char *n; } kKeys[] = {
        { SDLK_BACKSPACE, "BACKSPACE" }, { SDLK_TAB, "TAB" }, { SDLK_RETURN, "ENTER" }, { SDLK_SPACE, "SPACE" }, { SDLK_UP, "UP" },
        { SDLK_DOWN, "DOWN" }, { SDLK_LEFT, "LEFT" }, { SDLK_RIGHT, "RIGHT" }, { SDLK_LSHIFT, "LSHIFT" }, { SDLK_RSHIFT, "RSHIFT" },
        { SDLK_LCTRL, "LCTRL" }, { SDLK_RCTRL, "RCTRL" }, { SDLK_LALT, "LALT" }, { SDLK_RALT, "RALT" }, { SDLK_INSERT, "INSERT" },
        { SDLK_DELETE, "DELETE" }, { SDLK_HOME, "HOME" }, { SDLK_END, "END" }, { SDLK_PAGEUP, "PGUP" }, { SDLK_PAGEDOWN, "PGDN" },
        { SDLK_KP_0, "NUM0" }, { SDLK_KP_1, "NUM1" }, { SDLK_KP_2, "NUM2" }, { SDLK_KP_3, "NUM3" }, { SDLK_KP_4, "NUM4" },
        { SDLK_KP_5, "NUM5" }, { SDLK_KP_6, "NUM6" }, { SDLK_KP_7, "NUM7" }, { SDLK_KP_8, "NUM8" }, { SDLK_KP_9, "NUM9" },
        { SDLK_KP_PLUS, "NUMADD" }, { SDLK_KP_MINUS, "NUMSUB" }, { SDLK_KP_MULTIPLY, "NUMMUL" }, { SDLK_KP_DIVIDE, "NUMDIV" },
        { SDLK_KP_PERIOD, "NUMDOT" }, { SDLK_KP_ENTER, "NUMENTER" }, { SDLK_SEMICOLON, "SEMICOLON" }, { SDLK_QUOTE, "QUOTE" },
        { SDLK_COMMA, "COMMA" }, { SDLK_PERIOD, "PERIOD" }, { SDLK_SLASH, "SLASH" }, { SDLK_LEFTBRACKET, "LBRACKET" },
        { SDLK_RIGHTBRACKET, "RBRACKET" }, { SDLK_BACKSLASH, "BACKSLASH" }, { SDLK_MINUS, "MINUS" }, { SDLK_EQUALS, "EQUALS" },
        { SDLK_BACKQUOTE, "BACKQUOTE" } };
    int i;
    if ((k >= SDLK_a && k <= SDLK_z) || (k >= SDLK_0 && k <= SDLK_9)) { one[0] = (char)(k >= SDLK_a ? k - SDLK_a + 'A' : k); one[1] = 0; return one; }
    for (i = 0; i < (int)(sizeof kKeys / sizeof kKeys[0]); i++) if (kKeys[i].k == k) return kKeys[i].n;
    return NULL;                                            /* F1..F12 open the games' menus and change the window: not given to N64 buttons */
}

static int ctl_wait_event(const SDL_Event *ev)
{
    const char *name = NULL;
    int act = gCtlSel - 1, slot = -1;
    if (!gCtlWait) return 0;
    if (ev->type == SDL_KEYDOWN && ev->key.keysym.sym == SDLK_ESCAPE) { gCtlWait = 0; return 1; }
    if (gCtlDev == 0) {
        if (ev->type != SDL_KEYDOWN) return ev->type == SDL_CONTROLLERBUTTONDOWN;
        if (!(name = ctl_key_name(ev->key.keysym.sym))) { snprintf(gCtlNote, sizeof gCtlNote, "That key is kept for the games' menus; choose another."); return 1; }
    } else {
        char *text = controls_text(), key[32], want[128], pn[96];
        snprintf(key, sizeof key, "profile%d_name", gCtlDev);
        if (text) cfg_get(text, key, want, sizeof want); else want[0] = 0;
        free(text);
        if (ev->type == SDL_CONTROLLERBUTTONDOWN) slot = pad_slot_of(ev->cbutton.which);
        else if (ev->type == SDL_CONTROLLERAXISMOTION) slot = pad_slot_of(ev->caxis.which);
        else return ev->type == SDL_KEYDOWN;
        if (slot < 0) return 1;
        pad_name(slot, pn, sizeof pn);
        if (strcmp(pn, want)) return 1;                     /* another gamepad */
        if (ev->type == SDL_CONTROLLERBUTTONDOWN) {
            static const char *const kB[SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1] = { "A", "B", "X", "Y", "BACK", NULL, "START", "LSTICK", "RSTICK",
                                                                                  "LB", "RB", "DUP", "DDOWN", "DLEFT", "DRIGHT" };
            if (ev->cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) name = kB[ev->cbutton.button];
            if (!name) return 1;
        } else {
            int v = ev->caxis.value, ax = ev->caxis.axis;
            if (ax == SDL_CONTROLLER_AXIS_TRIGGERLEFT && v > 20000) name = "LT";
            else if (ax == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && v > 20000) name = "RT";
            else if (ax <= SDL_CONTROLLER_AXIS_RIGHTY && (v > 24000 || v < -24000)) {
                static const char *const kS[4][2] = { { "LS_LEFT", "LS_RIGHT" }, { "LS_UP", "LS_DOWN" }, { "RS_LEFT", "RS_RIGHT" }, { "RS_UP", "RS_DOWN" } };
                name = kS[ax][v > 0];
            } else return 1;
        }
    }
    ctl_set(act, name);
    gCtlWait = 0;
    if (gCtlSel < ctl_acts()) gCtlSel++;                    /* on to the next button: a whole layout is set one press after another */
    return 1;
}
#endif

/* ---- actions ------------------------------------------------------------------------------------------------------ */
static void toggle_fullscreen(void)
{
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    if (!gCfg.fullscreen) fe_remember_windowed();
#endif
    gCfg.fullscreen = !gCfg.fullscreen;
    fe_fullscreen();
    config_save(gCfgPath);
}

static void about(void)
{
    message("About " TRILOGY_NAME,
            TRILOGY_NAME " " TRILOGY_VERSION ": one menu for three native N64 ports.\n"
            "  Pok\xC3\xA9mon Stadium 0   Japan exclusive, played in English\n"
            "  Pok\xC3\xA9mon Stadium     USA, built from the decompilation\n"
            "  Pok\xC3\xA9mon Stadium 2   USA, statically recompiled\n\n"
            "Ports by Dan B. Cooper. Decompilations by Team Hippodrome and Pret.\n"
            "N64Recomp and N64ModernRuntime by Wiseguy and contributors.\n"
            "SDL by the SDL developers; stb_image by Sean Barrett.\n\n"
            "No game is included. The menu's letters, wallpaper and title cards are\n"
            "read from your own game files. Not affiliated with Nintendo, Game Freak,\n"
            "Creatures or The Pok\xC3\xA9mon Company. Licence: GPL-3.0-only.");
}

static void settings_activate(int item)
{
    char data[TRI_PATH];
    switch (item) {
    case S_PAKS: open_paks(-1); break;
    case S_CONTROLS: controls_open(); break;
    case S_FIND: find_game_files(); break;
    case S_SEARCH: start_search(NULL, 1, 1); break;
    case S_ROM0: case S_ROM1: case S_ROM2: browse_start(item - S_ROM0); break;
    case S_FULLSCREEN: toggle_fullscreen(); break;
    case S_WIDE: gCfg.widescreen = !gCfg.widescreen; config_save(gCfgPath); break;
    case S_SCALE: gCfg.scale_style = (gCfg.scale_style + 1) % 3; config_save(gCfgPath); break;
    case S_VOLUME: gCfg.volume = gCfg.volume >= 100 ? 0 : gCfg.volume + 10; config_save(gCfgPath); break;
    case S_SAVES:
#if defined(__ANDROID__)
        (void)data;
        if (android_select_save_folder(gData)) gImporting = 1;
#elif defined(__SWITCH__)
        {
            char msg[1400];
            (void)data;
            snprintf(msg, sizeof msg,
                     "Each game keeps its save and settings inside the trilogy folder:\n"
                     "  %s/saves/kyujo0/    Pok\xC3\xA9mon Stadium 0\n"
                     "  %s/saves/kyujo/     Pok\xC3\xA9mon Stadium\n"
                     "  %s/saves/kyujo2/    Pok\xC3\xA9mon Stadium 2\n\n"
                     "The Game Boy saves are the .sav files next to the Game Boy games.\n"
                     "Copy this folder to back them up.", gData, gData, gData);
            message("Where the saves are", msg);
        }
#else
        path_join(data, sizeof data, gData, "saves"); plat_mkdirs(data); plat_open_folder(data);
#endif
        break;
    case S_ABOUT: about(); break;
    case S_BACK: gScreen = SCR_HOME; break;
    case S_QUIT: gQuit = 1; break;
    }
}

typedef enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_FIND, K_SETTINGS, K_PLAY, K_PAKS } Key;

static void handle_key(Key k)
{
    if (k == K_NONE) return;
    switch (gScreen) {
    case SCR_HOME:
        if (k == K_LEFT) gSel = (gSel + GAME_COUNT - 1) % GAME_COUNT;
        else if (k == K_RIGHT) gSel = (gSel + 1) % GAME_COUNT;
        else if (k == K_OK || k == K_PLAY) launch(gSel);
        else if (k == K_FIND) find_game_files();
        else if (k == K_PAKS) open_paks(-1);
        else if (k == K_SETTINGS || k == K_DOWN) { gScreen = SCR_SETTINGS; gSetSel = 0; }
        else if (k == K_BACK) { gScreen = SCR_SETTINGS; gSetSel = S_QUIT; }
        break;
    case SCR_SETTINGS:
        if (k == K_UP) gSetSel = (gSetSel + S_COUNT - 1) % S_COUNT;
        else if (k == K_DOWN) gSetSel = (gSetSel + 1) % S_COUNT;
        else if (k == K_OK) settings_activate(gSetSel);
        else if ((k == K_LEFT || k == K_RIGHT) && gSetSel == S_FULLSCREEN) toggle_fullscreen();
        else if ((k == K_LEFT || k == K_RIGHT) && gSetSel == S_WIDE) settings_activate(S_WIDE);
        else if ((k == K_LEFT || k == K_RIGHT) && gSetSel == S_SCALE) { gCfg.scale_style = (gCfg.scale_style + (k == K_LEFT ? 2 : 1)) % 3; config_save(gCfgPath); }
        else if ((k == K_LEFT || k == K_RIGHT) && gSetSel == S_VOLUME) {
            gCfg.volume += k == K_LEFT ? -10 : 10;
            if (gCfg.volume < 0) gCfg.volume = 0;
            if (gCfg.volume > 100) gCfg.volume = 100;
            config_save(gCfgPath);
        }
        else if (k == K_BACK || k == K_SETTINGS) gScreen = SCR_HOME;
        break;
    case SCR_BROWSE: {
        int rows = browse_rows();
        if (k == K_UP) gBrowseSel = (gBrowseSel + rows - 1) % (rows ? rows : 1);
        else if (k == K_DOWN) gBrowseSel = (gBrowseSel + 1) % (rows ? rows : 1);
        else if (k == K_LEFT) gBrowseSel = gBrowseSel > 10 ? gBrowseSel - 10 : 0;
        else if (k == K_RIGHT) gBrowseSel = gBrowseSel + 10 < rows ? gBrowseSel + 10 : rows - 1;
        else if (k == K_OK) browse_activate();
        else if (k == K_BACK) { gScreen = gBrowseGb ? SCR_PAKPICK : SCR_SETTINGS; gLaunchAfterFind = -1; }
        break;
    }
    case SCR_MESSAGE:
        if (k == K_OK || k == K_BACK) {
            int find = gMsgFind && k == K_OK;
            if (gMsgFind && k == K_BACK) gLaunchAfterFind = -1;     /* "not now" */
            gMsgFind = 0;
            gScreen = gMsgReturn == SCR_MESSAGE ? SCR_HOME : gMsgReturn;
            if (find) find_game_files();
        }
        break;
    case SCR_PAKS:
        if (k == K_UP) { do gPakSel = (gPakSel + PK_ROWS - 1) % PK_ROWS; while (gPakSel == PK_AUTO && !gCartN); }
        else if (k == K_DOWN) { do gPakSel = (gPakSel + 1) % PK_ROWS; while (gPakSel == PK_AUTO && !gCartN); }
        else if (k == K_OK || k == K_PLAY) paks_activate(gPakSel);
        else if (k == K_BACK || k == K_PAKS) paks_finish();
        break;
    case SCR_CONTROLS:
        if (gCtlWait) break;
        if (k == K_UP) gCtlSel = (gCtlSel + ctl_rows() - 1) % ctl_rows();
        else if (k == K_DOWN) gCtlSel = (gCtlSel + 1) % ctl_rows();
        else if (k == K_LEFT || k == K_RIGHT) ctl_device_step(k == K_LEFT ? -1 : 1);
        else if (k == K_OK || k == K_PLAY) ctl_activate();
        else if (k == K_BACK) gScreen = SCR_SETTINGS;
        break;
    case SCR_PAKPICK: {
        int rows = pick_rows();
        if (k == K_UP) gPickSel = (gPickSel + rows - 1) % rows;
        else if (k == K_DOWN) gPickSel = (gPickSel + 1) % rows;
        else if (k == K_OK) pick_activate(gPickSel);
        else if (k == K_BACK) gScreen = SCR_PAKS;
        break;
    }
    }
}

/* ---- drawing ------------------------------------------------------------------------------------------------------ */
#define GOLD   0xFFE680u
#define WHITE  0xFFFFFFu
#define NAVY   0x04081Cu

static void panel(int x, int y, int w, int h)
{
    /* the games' own menu panel: dark blue glass with thin light edges */
    cv_round(&gCv, x, y, w, h, 6, NAVY, 160);
    cv_frame(&gCv, x, y, w, h, 2, WHITE, 110);
}

/* The help line in the words of what the player is using; with a touch screen the items are simply tapped. */
static const char *hint(const char *keys, const char *pad)
{
    if (gInput == IN_PAD || gInput == IN_CONSOLE) return pad;
    if (gInput == IN_TOUCH) return "";
    return keys;
}

static int is_searching(void)
{
#ifdef __ANDROID__
    return gSearchThread != NULL || gImporting != 0;
#else
    return gSearchThread != NULL;
#endif
}

static void draw_cartridge(int g, int x, int y, int w, int h, int selected)
{
    int lw = w - 24, lh = lw * 3 / 4, lx = x + 12, ly = y + 34, k;
    int ready = rom_ok(g) && gInstalled[g];
    /* drop shadow */
    cv_round(&gCv, x + 5, y + 9, w, h, 12, 0x000000, 90);
    /* the contacts at the bottom edge */
    cv_fill(&gCv, x + 22, y + h - 4, w - 44, 14, 0x1C1D22, 255);
    for (k = x + 26; k < x + w - 26; k += 7) cv_fill(&gCv, k, y + h + 1, 4, 8, 0xB89A4A, 255);
    /* the shell: dark grey plastic, lighter at the top */
    cv_vgrad(&gCv, x, y, w, h, 12, 0x5A5D68, 0x2B2D34, 255);
    cv_frame(&gCv, x + 1, y + 1, w - 2, 2, 1, 0xFFFFFF, 40);
    /* grip ridges */
    for (k = 0; k < 5; k++) {
        cv_fill(&gCv, x + 24, y + 7 + k * 4, w - 48, 2, 0x6C707E, 255);
        cv_fill(&gCv, x + 24, y + 9 + k * 4, w - 48, 1, 0x202228, 255);
    }
    /* the label recess and the label */
    cv_round(&gCv, lx - 4, ly - 4, lw + 8, lh + 8, 4, 0x15161A, 255);
    if (gCard[g].rgba) cv_image(&gCv, &gCard[g], lx, ly, lw, lh, 255);
    else {
        /* a blank paper label with the game's name written on it */
        cv_vgrad(&gCv, lx, ly, lw, lh, 2, 0xE8E4D8, 0xC9C3B2, 255);
        int ts = text_width(FONT_16, kGames[g].title) <= lw - 8 ? FONT_16 : FONT_12;
        text_center(&gCv, ts, lx + lw / 2, ly + lh / 2 - 26, kGames[g].title, 0x3A3A44, 0);
        text_center(&gCv, FONT_12, lx + lw / 2, ly + lh / 2 - 6, kGames[g].region, 0x5A5A64, 0);
        if (!rom_ok(g) && !gOtherVersion[g][0] && is_searching())
            text_center(&gCv, FONT_12, lx + lw / 2, ly + lh / 2 + 18, "searching...", 0x4A5A78, 0);
        else
            text_center(&gCv, FONT_12, lx + lw / 2, ly + lh / 2 + 18, "no game file yet", 0x8A3020, 0);
    }
    /* the game's short name, moulded into the plastic under the label */
    {
        const char *up = kGames[g].moulded;
        text_center(&gCv, FONT_12, x + w / 2 + 1, ly + lh + 12 + 1, up, 0x1A1B20, 0);
        text_center(&gCv, FONT_12, x + w / 2, ly + lh + 12, up, 0x8C90A0, 0);
    }
    if (!ready) cv_round(&gCv, x, y, w, h, 12, 0x000000, selected ? 60 : 110);
    else if (!selected) cv_round(&gCv, x, y, w, h, 12, 0x000000, 70);
    if (selected) {
        int a;
        for (a = 0; a < 4; a++) cv_frame(&gCv, x - 3 - a, y - 3 - a, w + 6 + 2 * a, h + 6 + 2 * a, 1, GOLD, 200 - a * 50);
    }
}

static void draw_status(int g, int cx, int y)
{
    const char *txt;
    uint32_t col;
    int w;
    if (!gInstalled[g]) { txt = "NOT INSTALLED"; col = 0xC07818; }
    else if (rom_ok(g)) { txt = "READY"; col = 0x2E9E48; }
    else if (gOtherVersion[g][0]) { txt = "OTHER VERSION"; col = 0xC07818; }
    else if (is_searching()) { txt = "SEARCHING..."; col = 0x3A5E96; }
    else { txt = "NO GAME FILE"; col = 0xB03A2E; }
    w = text_width(FONT_12, txt) + 22;
    cv_round(&gCv, cx - w / 2, y, w, 20, 9, col, 230);
    cv_frame(&gCv, cx - w / 2 + 2, y + 1, w - 4, 1, 1, 0xFFFFFF, 60);
    text_center(&gCv, FONT_12, cx, y + 4, txt, WHITE, 1);
}

static void draw_home(void)
{
    int W = gCv.w, cx = W / 2, g, cw = 180, ch = 200, gap = 22, y0 = 96;
    char line1[300], line2[300];
    /* header */
    panel(cx - 300, 12, 600, 62);
    text_center(&gCv, FONT_32, cx, 18, "POK\xC3\x89MON STADIUM TRILOGY", WHITE, 1);
    text_center(&gCv, FONT_12, cx, 54, "Choose a Game Pak", GOLD, 1);
    for (g = 0; g < GAME_COUNT; g++) {
        float target = g == gSel ? 1.f : 0.f;
        gRaise[g] += (target - gRaise[g]) * 0.25f;
    }
    for (g = 0; g < GAME_COUNT; g++) {
        int x = cx + (g - 1) * (cw + gap) - cw / 2;
        int lift = (int)(gRaise[g] * 12.f + (g == gSel ? sin(gTime * 3.0) * 2.0 : 0.0));
        draw_cartridge(g, x, y0 - lift, cw, ch, g == gSel);
        text_center(&gCv, FONT_16, x + cw / 2, y0 + ch + 18, kGames[g].title, g == gSel ? WHITE : 0xD8D8D8, 1);
        text_center(&gCv, FONT_12, x + cw / 2, y0 + ch + 37, kGames[g].region, g == gSel ? GOLD : 0xC8C0A0, 1);
        draw_status(g, x + cw / 2, y0 + ch + 54);
    }
    /* the cursor above the selected Game Pak */
    {
        int x = cx + (gSel - 1) * (cw + gap), y = y0 - 26 - (int)(sin(gTime * 4.0) * 3.0), i;
        for (i = 0; i < 9; i++) cv_fill(&gCv, x - 9 + i, y + i, 18 - 2 * i, 1, GOLD, 255);
    }
    /* what the selected game needs, and the buttons */
    panel(cx - 300, 386, 600, 84);
    if (!gInstalled[gSel]) {
        snprintf(line1, sizeof line1, "%s is not installed in this package.", kGames[gSel].title);
        snprintf(line2, sizeof line2, "Build it with the trilogy's build script; see BUILDING.md.");
    } else if (rom_ok(gSel)) {
        snprintf(line1, sizeof line1, "%s", path_base(gCfg.rom[gSel]));
        snprintf(line2, sizeof line2, "%s", gInput == IN_TOUCH ? "Tap again to play.  In the game, the Menu button opens its menu." :
#ifdef __SWITCH__
                 "Press A to play.  In the game, the - button opens its menu."
#else
                 hint("Press Enter to play.  In the game, F1 or Esc opens its menu.", "Press A to play.  In the game, the Back button opens its menu.")
#endif
                 );
    } else if (gOtherVersion[gSel][0]) {
        snprintf(line1, sizeof line1, "Found %s:", gOtherVersion[gSel]);
        snprintf(line2, sizeof line2, "this port needs %s.", kGames[gSel].needs);
#ifdef __ANDROID__
    } else if (gImporting) {
        snprintf(line1, sizeof line1, "Copying your game files%.*s", (int)(gTime * 3) % 4, "...");
        snprintf(line2, sizeof line2, "Choose the folder in the window Android shows.");
#endif
    } else if (gSearchThread) {
        snprintf(line1, sizeof line1, "Looking for your game files%.*s", (int)(gTime * 3) % 4, "...");
        snprintf(line2, sizeof line2, "%d checked so far.", SDL_AtomicGet(&gSearchFiles));
    } else {
        snprintf(line1, sizeof line1, "Needs your own copy of %s.", kGames[gSel].needs);
#if defined(__ANDROID__)
        snprintf(line2, sizeof line2, "Tap here to choose the folder that holds your game files.");
#elif defined(__SWITCH__)
        snprintf(line2, sizeof line2, "Put it in %s/roms, or press Y to find it.", gData);
#else
        snprintf(line2, sizeof line2, "%s",
                 hint("Press F2 to choose its folder, or drop the file on this window.", "Press Y to choose the folder that holds your game files."));
#endif
    }
    text_center(&gCv, FONT_16, cx, 396, line1, WHITE, 1);
    text_center(&gCv, FONT_12, cx, 420, line2, 0xE0E0E0, 1);
    text_center(&gCv, FONT_12, cx, 446,
                gInput == IN_TOUCH ? "Tap a Game Pak, tap it again to play     Back: settings" :
                hint("Enter Play     P Game Paks     F2 Find game files     Tab Settings     Esc Quit",
#ifdef __SWITCH__
                     "A Play     X Game Paks     Y Find game files     - Settings     B Quit"
#else
                     "A Play     X Game Paks     Y Find game files     Select Settings     B Quit"
#endif
                     ), GOLD, 1);
}

/* Cuts characters off the front ("...name.z64") until the text fits. */
static void shorten_left(char *v, int size, int maxw)
{
    while (strlen(v) > 6 && text_width(size, v) > maxw) {
        memmove(v + 3, v + 4, strlen(v + 4) + 1);
        memcpy(v, "...", 3);
    }
}

static void list_row(int x, int y, int w, int selected, const char *label, const char *value, int dim)
{
    if (selected) {
        cv_fill(&gCv, x, y - 3, w, 22, WHITE, 46);
        cv_triangle_right(&gCv, x + 4, y + 1, 12, GOLD);
    }
    text_draw(&gCv, FONT_16, x + 20, y, label, dim ? 0xA0A0A0 : WHITE, 1);
    if (value && value[0]) {
        char v[200];
        int maxw = w / 2 - 10;
        snprintf(v, sizeof v, "%s", value);
        /* shorten long values from the left, keeping the end of the name */
        shorten_left(v, FONT_16, maxw);
        text_draw(&gCv, FONT_16, x + w - 12 - text_width(FONT_16, v), y, v, selected ? GOLD : 0xD8D0A8, 1);
    }
}

static void draw_settings(void)
{
    int W = gCv.w, cx = W / 2, x = cx - 290, w = 580, y = 72, i;
    panel(cx - 306, 16, 612, 448);
    text_center(&gCv, FONT_24, cx, 26, "Settings", WHITE, 1);
    for (i = 0; i < S_COUNT; i++) {
        char label[160], value[TRI_PATH];
        int dim = 0;
        value[0] = 0;
        switch (i) {
        case S_FIND: snprintf(label, sizeof label, "Find game files..."); break;
        case S_SEARCH: snprintf(label, sizeof label, "Look again in the usual folders"); if (gSearchThread) snprintf(value, sizeof value, "searching..."); break;
        case S_ROM0: case S_ROM1: case S_ROM2: {
            int g = i - S_ROM0;
            snprintf(label, sizeof label, "%s", kGames[g].needs);
            snprintf(value, sizeof value, "%s", rom_ok(g) ? path_base(gCfg.rom[g]) : (gOtherVersion[g][0] ? "other version" : "not found"));
            break;
        }
        case S_FULLSCREEN: snprintf(label, sizeof label, "Full screen (launcher and games)"); snprintf(value, sizeof value, "%s", gCfg.fullscreen ? "On" : "Off"); break;
        case S_WIDE: snprintf(label, sizeof label, "Games: stretch the picture to fill"); snprintf(value, sizeof value, "%s", gCfg.widescreen ? "On" : "Off (4:3)"); break;
        case S_SCALE: { static const char *n[3] = { "Smooth", "Sharp", "Firm" }; snprintf(label, sizeof label, "Picture scaling (Stadium 2 on PC)"); snprintf(value, sizeof value, "%s", n[gCfg.scale_style]); break; }
        case S_VOLUME: snprintf(label, sizeof label, "Games: sound volume"); snprintf(value, sizeof value, "%d %%", gCfg.volume); break;
        case S_SAVES:
#if defined(__ANDROID__)
            snprintf(label, sizeof label, "Stadium saves folder");
            {
                char lbl[256];
                android_save_folder_label(lbl, sizeof lbl);
                snprintf(value, sizeof value, "%s", lbl[0] ? lbl : "App internal (change...)");
            }
#elif defined(__SWITCH__)
            snprintf(label, sizeof label, "Where the saves are");
#else
            snprintf(label, sizeof label, "Open the saves folder");
#endif
            break;
        case S_ABOUT: snprintf(label, sizeof label, "About " TRILOGY_NAME); break;
        case S_CONTROLS: snprintf(label, sizeof label, "Controls (keyboard and gamepads)"); snprintf(value, sizeof value, "all three games"); break;
        case S_PAKS: snprintf(label, sizeof label, "Game Paks (Game Boy cartridges)"); { int p, k = 0; for (p = 0; p < 4; p++) if (gCfg.pak_rom[p][0]) k++; snprintf(value, sizeof value, k ? "%d in use" : "none", k); } break;
        case S_BACK: snprintf(label, sizeof label, "Back to Stadium Selection"); break;
        case S_QUIT: snprintf(label, sizeof label, "Quit"); break;
        }
        list_row(x, y, w, i == gSetSel, label, value, dim);
        y += settings_gap(i);
    }
    text_center(&gCv, FONT_12, cx, 444, hint("Up/Down choose     Left/Right change     Enter select     Esc back",
                                             "Up/Down choose     Left/Right change     A select     B back"), GOLD, 1);
}

static void draw_browse(void)
{
    int W = gCv.w, cx = W / 2, x = cx - 290, w = 580, y = 90, rows = browse_rows(), visible = 14, r;
    char dir[TRI_PATH];
    panel(cx - 306, 16, 612, 448);
    text_center(&gCv, FONT_20, cx, 26, gBrowseGb ? "Choose a Game Boy cartridge" : gBrowseGame >= 0 ? kGames[gBrowseGame].needs : "Find your game files", WHITE, 1);
    snprintf(dir, sizeof dir, "%s", gBrowseDir[0] ? gBrowseDir : "Computer");
    shorten_left(dir, FONT_12, w - 20);
    text_center(&gCv, FONT_12, cx, 58, dir, GOLD, 1);
    if (gBrowseSel < gBrowseTop) gBrowseTop = gBrowseSel;
    if (gBrowseSel >= gBrowseTop + visible) gBrowseTop = gBrowseSel - visible + 1;
    for (r = gBrowseTop; r < rows && r < gBrowseTop + visible; r++) {
        int e = r - browse_has_use() - browse_has_up();
        char label[300], value[32] = "";
        if (browse_has_use() && r == 0) snprintf(label, sizeof label, "[ Search this folder ]");
        else if (browse_has_up() && r == browse_has_use()) snprintf(label, sizeof label, "..  (up one folder)");
        else if (gEnt[e].is_dir) snprintf(label, sizeof label, "%s/", gEnt[e].name);
        else { snprintf(label, sizeof label, "%s", gEnt[e].name); snprintf(value, sizeof value, "%u MB", (unsigned)(gEnt[e].size >> 20)); }
        while (strlen(label) > 6 && text_width(FONT_16, label) > w - 110) { label[strlen(label) - 4] = 0; strcat(label, "..."); }
        list_row(x, y, w, r == gBrowseSel, label, value, 0);
        y += 24;
    }
    if (!gEntN) text_center(&gCv, FONT_12, cx, y + 8, "(no folders or N64 game files here)", 0xC0C0C0, 1);
    text_center(&gCv, FONT_12, cx, 440, hint("Enter open / choose     Esc back", "A open / choose     B back"), GOLD, 1);
}

static void draw_message(void)
{
    int W = gCv.w, cx = W / 2, lines = 1, y, h;
    const char *p;
    for (p = gMsg; *p; p++) if (*p == '\n') lines++;
    h = 96 + lines * 18;
    if (h > 440) h = 440;
    y = 240 - h / 2;
    cv_fill(&gCv, 0, 0, W, 480, 0x000000, 110);
    panel(cx - 300, y, 600, h);
    text_center(&gCv, FONT_24, cx, y + 12, gMsgTitle, WHITE, 1);
    {
        char buf[1600], *line, *save;
        int ty = y + 48;
        snprintf(buf, sizeof buf, "%s", gMsg);
        for (line = buf; line; line = save) {
            save = strchr(line, '\n');
            if (save) *save++ = 0;
            text_draw(&gCv, FONT_12, cx - 280, ty, line, 0xF0F0F0, 1);
            ty += 18;
        }
    }
    {
        int bw = gMsgFind ? 180 : 120, bx = cx - bw / 2, by = y + h - 36;
        cv_round(&gCv, bx, by, bw, 26, 8, 0x2C4A9A, 240);
        cv_frame(&gCv, bx, by, bw, 26, 1, GOLD, 200);
        text_center(&gCv, FONT_16, cx, by + 5, gMsgFind ? "Choose folder" : "OK", WHITE, 1);
    }
}

static void draw_paks(void)
{
    int W = gCv.w, cx = W / 2, x = cx - 290, w = 580, y = 84, r, any = 0;
    char value[TRI_PATH], line[300];
    panel(cx - 306, 16, 612, 448);
    text_center(&gCv, FONT_24, cx, 26, gCfg.pak_setup_done ? "Game Paks" : "Game Pak Setup", WHITE, 1);
    text_center(&gCv, FONT_12, cx, 56, "Game Boy cartridges in the Transfer Paks, for all three games", GOLD, 1);
    for (r = 0; r < 4; r++) if (gCfg.pak_rom[r][0]) any = 1;
    for (r = 0; r < PK_ROWS; r++) {
        char label[120];
        if (r < 4) { snprintf(label, sizeof label, "Controller %d", r + 1); snprintf(value, sizeof value, "%s", pak_label(r)); }
        else if (r == PK_AUTO) {
            if (!gCartN) continue;
            snprintf(label, sizeof label, any ? "Fill the empty Transfer Paks" : "Put my Game Boy games in automatically");
            snprintf(value, sizeof value, "%d found", gCartN);
        } else {
            if (gPakLaunch >= 0) snprintf(label, sizeof label, "Start %s", kGames[gPakLaunch].title);
            else snprintf(label, sizeof label, "Done");
            value[0] = 0;
        }
        list_row(x, y, w, r == gPakSel, label, value, 0);
        y += r == 3 ? 36 : 26;
    }
    /* what the selected Transfer Pak holds, and where it works */
    y = 290;
    if (gPakSel < 4 && gCfg.pak_rom[gPakSel][0]) {
        int gen1 = 0;
        char save[TRI_PATH], *dot;
        const char *name = gb_cart_name(gCfg.pak_rom[gPakSel], &gen1);
        snprintf(line, sizeof line, "%s", path_base(gCfg.pak_rom[gPakSel]));
        text_center(&gCv, FONT_12, cx, y, line, WHITE, 1);
        snprintf(save, sizeof save, "%s", gCfg.pak_save[gPakSel][0] ? gCfg.pak_save[gPakSel] : gCfg.pak_rom[gPakSel]);
        if (!gCfg.pak_save[gPakSel][0] && (dot = strrchr(save, '.')) != NULL) strcpy(dot, ".sav");
        snprintf(line, sizeof line, plat_is_file(save) ? "Save: %s" : "No save file %s yet: the cartridge starts empty", path_base(save));
        text_center(&gCv, FONT_12, cx, y + 20, line, 0xE0E0E0, 1);
        snprintf(line, sizeof line, name && gen1 ? "Works in all three games." : "Works in Pok\xC3\xA9mon Stadium 2 only (Stadium 0 and Stadium read Red, Blue, Yellow, Green).");
        text_center(&gCv, FONT_12, cx, y + 40, line, gen1 ? 0xA8E0A0 : 0xF0D080, 1);
    } else if (!gCartN) {
        text_center(&gCv, FONT_12, cx, y, "No Pok\xC3\xA9mon Game Boy games were found in your game folders.", WHITE, 1);
        text_center(&gCv, FONT_12, cx, y + 20, "Choose a controller to pick one from another folder, or go on without.", 0xE0E0E0, 1);
    }
    text_center(&gCv, FONT_12, cx, 376, gCfg.pak_setup_done ? "The cartridges are set up here once; every game gets them when it starts."
                : "Set up once for all three games; change them later with P (X on a gamepad) or in Settings.", 0xD8D0A8, 1);
    text_center(&gCv, FONT_12, cx, 394, "A change made in a game's own menu comes back here too.", 0xD8D0A8, 1);
    text_center(&gCv, FONT_12, cx, 440, hint("Up/Down choose     Enter select     Esc done", "Up/Down choose     A select     B done"), GOLD, 1);
}

static void draw_pakpick(void)
{
    int W = gCv.w, cx = W / 2, x = cx - 290, w = 580, y = 84, rows = pick_rows(), visible = 12, r;
    char title[64];
    panel(cx - 306, 16, 612, 448);
    snprintf(title, sizeof title, "Controller %d: Transfer Pak", gPakPort + 1);
    text_center(&gCv, FONT_24, cx, 26, title, WHITE, 1);
    text_center(&gCv, FONT_12, cx, 56, "Choose the Game Boy cartridge", GOLD, 1);
    if (gPickSel < gPickTop) gPickTop = gPickSel;
    if (gPickSel >= gPickTop + visible) gPickTop = gPickSel - visible + 1;
    for (r = gPickTop; r < rows && r < gPickTop + visible; r++) {
        char label[TRI_PATH + 64], value[64] = "";
        if (r == 0) snprintf(label, sizeof label, "Empty (no cartridge)");
        else if (r <= gCartN) {
            const Cart *c = &gCarts[r - 1];
            snprintf(label, sizeof label, "%s  -  %s", c->name, path_base(c->path));
            snprintf(value, sizeof value, "%s%s", c->gen1 ? "" : "Stadium 2  ", c->has_save ? "save" : "no save");
        } else snprintf(label, sizeof label, "Look in another folder...");
        while (strlen(label) > 6 && text_width(FONT_16, label) > w - 150) { label[strlen(label) - 4] = 0; strcat(label, "..."); }
        list_row(x, y, w, r == gPickSel, label, value, 0);
        y += 26;
    }
    text_center(&gCv, FONT_12, cx, 440, hint("Up/Down choose     Enter put it in     Esc back", "Up/Down choose     A put it in     B back"), GOLD, 1);
}

static void draw_controls(void)
{
    int W = gCv.w, cx = W / 2, x = cx - 290, w = 580, y = 82, rows = ctl_rows(), visible = 15, r;
    char *text = controls_text(), dev[160] = "Keyboard", key[32];
    panel(cx - 306, 16, 612, 448);
    text_center(&gCv, FONT_24, cx, 26, "Controls", WHITE, 1);
    text_center(&gCv, FONT_12, cx, 56, "The same in all three games; a game reads them when it starts", GOLD, 1);
    if (gCtlDev && text) { snprintf(key, sizeof key, "profile%d_name", gCtlDev); cfg_get(text, key, dev, sizeof dev); }
    if (gCtlSel < gCtlTop) gCtlTop = gCtlSel;
    if (gCtlSel >= gCtlTop + visible) gCtlTop = gCtlSel - visible + 1;
    for (r = gCtlTop; r < rows && r < gCtlTop + visible; r++) {
        char label[160], value[200] = "";
        if (r == CTL_DEVICE) {
            char *hash = strstr(dev, " #");                 /* the games' letters have no '#': "PS4 Controller #1" is shown as "PS4 Controller 1" */
            if (hash) memmove(hash + 1, hash + 2, strlen(hash + 2) + 1);
            snprintf(label, sizeof label, "Device (Left/Right)");
            snprintf(value, sizeof value, "%s", dev);
        }
        else if (r == ctl_row_reset()) snprintf(label, sizeof label, "Use the first layout for this device");
        else if (r == ctl_row_back()) snprintf(label, sizeof label, "Back");
        else {
            snprintf(label, sizeof label, "N64 %s", kPadActLabel[r - 1]);
            if (gCtlWait && r == gCtlSel) snprintf(value, sizeof value, gCtlDev ? "press a button..." : "press a key...");
            else if (text) ctl_value(text, r - 1, value, sizeof value);
        }
        list_row(x, y, w, r == gCtlSel, label, value, 0);
        y += r == CTL_DEVICE ? 26 : 22;
    }
    free(text);
    if (gCtlNote[0]) text_center(&gCv, FONT_12, cx, 420, gCtlNote, 0xF0D080, 1);
    text_center(&gCv, FONT_12, cx, 440, gCtlWait ? hint("Press the new key     Esc cancel", "Press the new button     (Esc on the keyboard cancels)")
                : hint("Up/Down choose     Left/Right device     Enter change     Esc back", "Up/Down choose     Left/Right device     A change     B back"), GOLD, 1);
}

static void draw_frame(void)
{
    skin_background(&gCv, (int)(gTime * 10.0));
    switch (gScreen) {
    case SCR_HOME: draw_home(); break;
    case SCR_SETTINGS: draw_settings(); break;
    case SCR_BROWSE: draw_browse(); break;
    case SCR_PAKS: draw_paks(); break;
    case SCR_PAKPICK: draw_pakpick(); break;
    case SCR_CONTROLS: draw_controls(); break;
    case SCR_MESSAGE:
        if (gMsgReturn == SCR_SETTINGS) draw_settings(); else if (gMsgReturn == SCR_BROWSE) draw_browse();
        else if (gMsgReturn == SCR_PAKS) draw_paks(); else if (gMsgReturn == SCR_PAKPICK) draw_pakpick(); else draw_home();
        draw_message();
        break;
    }
}

/* ---- window and picture --------------------------------------------------------------------------------------------- */
#ifndef __SWITCH__
static void fit_canvas(void)
{
    int ww = 640, wh = 480, w;
    SDL_GetRendererOutputSize(gRen, &ww, &wh);
    if (wh <= 0) wh = 1;
    w = (int)(480.0 * ww / wh + 0.5);
    if (w < 640) w = 640;
    if (w > 1200) w = 1200;
    if (w == gTexW && gCv.rgb) return;
    free(gCv.rgb);
    gCv.w = w; gCv.h = 480;
    gCv.rgb = (uint8_t *)calloc((size_t)w * 480, 3);
    if (gTex) SDL_DestroyTexture(gTex);
    gTex = SDL_CreateTexture(gRen, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, w, 480);
    gTexW = w;
}

static void present(void)
{
    int ww, wh;
    SDL_Rect dst;
    fit_canvas();
    draw_frame();
    SDL_UpdateTexture(gTex, NULL, gCv.rgb, gCv.w * 3);
    SDL_GetRendererOutputSize(gRen, &ww, &wh);
    /* keep the canvas's shape: it is only narrower than the window when the window is taller than 4:3 */
    dst.w = ww; dst.h = ww * 480 / gCv.w;
    if (dst.h > wh) { dst.h = wh; dst.w = wh * gCv.w / 480; }
    dst.x = (ww - dst.w) / 2; dst.y = (wh - dst.h) / 2;
    SDL_SetRenderDrawColor(gRen, 0, 0, 0, 255);
    SDL_RenderClear(gRen);
    SDL_RenderCopy(gRen, gTex, NULL, &dst);
    SDL_RenderPresent(gRen);
}

static void to_canvas(int wx, int wy, int *cx, int *cy)
{
    int ww, wh, ow, oh, dw, dh;
    SDL_GetWindowSize(gWin, &ww, &wh);
    SDL_GetRendererOutputSize(gRen, &ow, &oh);
    if (ww <= 0 || wh <= 0) { *cx = *cy = -1; return; }
    wx = wx * ow / ww; wy = wy * oh / wh;                      /* high-DPI windows */
    dw = ow; dh = ow * 480 / gCv.w;
    if (dh > oh) { dh = oh; dw = oh * gCv.w / 480; }
    *cx = (wx - (ow - dw) / 2) * gCv.w / (dw ? dw : 1);
    *cy = (wy - (oh - dh) / 2) * 480 / (dh ? dh : 1);
}

#else
static void to_canvas(int wx, int wy, int *cx, int *cy)        /* the Switch's touch screen is 1280 x 720 */
{
    *cx = wx * 853 / 1280;
    *cy = wy * 480 / 720;
}
#endif

static void mouse(int wx, int wy, int click)
{
    int x, y, cx;
    to_canvas(wx, wy, &x, &y);
    cx = gCv.w / 2;
    if (gScreen == SCR_HOME) {
        int g;
        for (g = 0; g < GAME_COUNT; g++) {
            int gx = cx + (g - 1) * 202 - 90;
            if (x >= gx && x < gx + 180 && y >= 70 && y < 380) {
                if (click && g == gSel) launch(g);
                gSel = g;
                return;
            }
        }
        if (click && y >= 380) {                               /* the panel under the Game Paks: what it says it does */
            if (rom_ok(gSel) && gInstalled[gSel]) launch(gSel);
            else if (!rom_ok(gSel)) { gLaunchAfterFind = gSel; find_game_files(); }
        }
    } else if (gScreen == SCR_SETTINGS) {
        int i, ry = 72;
        for (i = 0; i < S_COUNT; i++) {
            if (y >= ry - 3 && y < ry + 19 && x >= cx - 290 && x < cx + 290) {
                gSetSel = i;
                if (click) settings_activate(i);
                return;
            }
            ry += settings_gap(i);
        }
    } else if (gScreen == SCR_BROWSE) {
        int r = gBrowseTop + (y - 87) / 24;
        if (y >= 87 && r < browse_rows() && r < gBrowseTop + 14 && x >= cx - 290 && x < cx + 290) {
            if (click && r == gBrowseSel) browse_activate();
            else gBrowseSel = r;
        }
    } else if (gScreen == SCR_PAKS) {
        int r, ry = 84;
        for (r = 0; r < PK_ROWS; r++) {
            if (r == PK_AUTO && !gCartN) continue;
            if (y >= ry - 3 && y < ry + 19 && x >= cx - 290 && x < cx + 290) { gPakSel = r; if (click) paks_activate(r); return; }
            ry += r == 3 ? 36 : 26;
        }
    } else if (gScreen == SCR_PAKPICK) {
        int r = gPickTop + (y - 81) / 26;
        if (y >= 81 && r < pick_rows() && r < gPickTop + 12 && x >= cx - 290 && x < cx + 290) {
            if (click && r == gPickSel) pick_activate(r);
            else gPickSel = r;
        }
    } else if (gScreen == SCR_CONTROLS && !gCtlWait) {
        int r, ry = 82;
        for (r = gCtlTop; r < ctl_rows() && r < gCtlTop + 15; r++) {
            if (y >= ry - 3 && y < ry + 19 && x >= cx - 290 && x < cx + 290) {
                if (click && r == CTL_DEVICE) ctl_device_step(x < cx ? -1 : 1);
                else if (click && r == gCtlSel) ctl_activate();
                gCtlSel = r;
                return;
            }
            ry += r == CTL_DEVICE ? 26 : 22;
        }
    } else if (gScreen == SCR_MESSAGE && click) {
        handle_key(K_OK);
    }
}

/* ---- data folder -------------------------------------------------------------------------------------------------- */
static int writable_dir(const char *dir)
{
    char p[TRI_PATH];
    FILE *f;
    path_join(p, sizeof p, dir, ".kyujo-trilogy-write-test");
    f = fopen(p, "wb");
    if (!f) return 0;
    fclose(f);
    remove(p);
    return 1;
}

static void choose_data_dir(void)
{
    const char *env = getenv("KYUJO_TRILOGY_HOME");
#if defined(__SWITCH__)
    snprintf(gData, sizeof gData, "%s", plat_exe_dir());                 /* sdmc:/switch/kyujo_trilogy */
#elif defined(__ANDROID__)
    snprintf(gData, sizeof gData, "%s", SDL_AndroidGetInternalStoragePath() ? SDL_AndroidGetInternalStoragePath() : ".");
#else
    const char *appimage = getenv("APPIMAGE");
    if (env && env[0]) snprintf(gData, sizeof gData, "%s", env);
    else if (appimage && appimage[0]) {
        const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        if (xdg && xdg[0]) path_join(gData, sizeof gData, xdg, "KyujoTrilogy");
        else { char share[TRI_PATH]; path_join(share, sizeof share, home ? home : ".", ".local/share"); path_join(gData, sizeof gData, share, "KyujoTrilogy"); }
    } else if (writable_dir(plat_exe_dir())) snprintf(gData, sizeof gData, "%s", plat_exe_dir());
    else {
        char *pref = SDL_GetPrefPath("KyujoTrilogy", "KyujoTrilogy");
        snprintf(gData, sizeof gData, "%s", pref ? pref : ".");
        SDL_free(pref);
    }
#endif
#if defined(__SWITCH__) || defined(__ANDROID__)
    if (env && env[0]) snprintf(gData, sizeof gData, "%s", env);
    (void)writable_dir;
#endif
    plat_mkdirs(gData);
    path_join(gCfgPath, sizeof gCfgPath, gData, "trilogy.cfg");
    {
        char roms[TRI_PATH], readme[TRI_PATH];
        FILE *f;
        path_join(roms, sizeof roms, gData, "roms");
        plat_mkdirs(roms);
        path_join(readme, sizeof readme, roms, "PUT-YOUR-GAME-FILES-HERE.txt");
        if (!plat_is_file(readme) && (f = fopen(readme, "w")) != NULL) {
            fputs("Put your own game files in this folder (or anywhere: the launcher can look for them).\n\n"
                  "  Pokemon Stadium (Japan)      for Pokemon Stadium 0\n"
                  "  Pokemon Stadium (USA)        for Pokemon Stadium\n"
                  "  Pokemon Stadium 2 (USA)      for Pokemon Stadium 2\n"
                  "  Pokemon Game Boy games (.gb, .gbc) and their .sav files, for the Transfer Pak (Game Paks)\n\n"
                  ".z64, .n64 and .v64 files work. They are only read, never changed or copied anywhere else.\n", f);
            fclose(f);
        }
    }
    {
        const char *games = getenv("KYUJO_TRILOGY_GAMES");
        if (games && games[0]) snprintf(gGamesDir, sizeof gGamesDir, "%s", games);
        else path_join(gGamesDir, sizeof gGamesDir, plat_exe_dir(), "games");
    }
}

/* ---- a game session: this program runs one of its games ------------------------------------------------------------------ */
/* desktop: TRILOGY_GAME=<id> (the menu sets it for the session; the game's own restarts keep it, so the game's command line is its usual one);
 * Android and the Switch: --game <id> first on the command line. Returns the game, and leaves argc/argv as the game expects them. */
static void trilogy_setenv(const char *k, const char *v)
{
#ifdef _WIN32
    _putenv_s(k, v);
#else
    setenv(k, v, 1);
#endif
}

static TrilogyMain session_game(int *argc, char ***argv, int *err_out)
{
    const char *id = NULL;
    TrilogyMain fn = NULL;
    int g = -1;
    *err_out = 0;
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    id = getenv("TRILOGY_GAME");
#endif
    if ((!id || !id[0]) && *argc >= 3 && !strcmp((*argv)[1], "--game")) {
        id = (*argv)[2];
        (*argv)[2] = (*argv)[0];               /* the program's name stays argv[0] */
        *argv += 2;
        *argc -= 2;
    }
    if (*argc >= 3 && !strcmp((*argv)[1], "--quit-file")) {     /* Android: where "Quit Stadium Trilogy" leaves its file */
        trilogy_setenv("KYUJO_TRILOGY_QUIT_FILE", (*argv)[2]);
        (*argv)[2] = (*argv)[0];
        *argv += 2;
        *argc -= 2;
    }
    if (!id || !id[0]) return NULL;
    if (!strcmp(id, "kyujo")) { g = GAME_KYUJO; fn = trilogy_kyujo_module(0);
#ifdef __ANDROID__
        trilogy_set_kyujo_rev(0);
#endif
    } else if (!strcmp(id, "kyujo_rev1")) { g = GAME_KYUJO; fn = trilogy_kyujo_module(1);
#ifdef __ANDROID__
        trilogy_set_kyujo_rev(1);
#endif
    } else if (!strcmp(id, "kyujo_rev2")) { g = GAME_KYUJO; fn = trilogy_kyujo_module(2);
#ifdef __ANDROID__
        trilogy_set_kyujo_rev(2);
#endif
    } else {
        int i;
        for (i = 0; i < GAME_COUNT; i++) if (!strcmp(id, kGames[i].id)) { g = i; fn = trilogy_module(i); break; }
    }
    if (fn) {
#ifdef __SWITCH__
        char marker[TRI_PATH], qhost[TRI_PATH], qgame[TRI_PATH];
        path_join(marker, sizeof marker, plat_exe_dir(), "return-to-menu.txt");
        path_join(qhost, sizeof qhost, plat_exe_dir(), "quit-trilogy.txt");
        to_game(g, qhost, qgame, sizeof qgame);
        trilogy_setenv("KYUJO_NO_SETUP_PAGE", "1");
        trilogy_setenv("KYUJO_TRILOGY_GAME", id);
        trilogy_setenv("KYUJO_TRILOGY_RETURN_FILE", marker);
        trilogy_setenv("KYUJO_TRILOGY_QUIT_FILE", qgame);
#endif
        return fn;
    }
    fprintf(stderr, "Pokemon Stadium Trilogy: no game '%s' in this program\n", id);
    *err_out = 1;
    return NULL;
}

/* ---- start-up and one step, the same on every system ---------------------------------------------------------------- */
static void app_start(void)
{
    choose_data_dir();
    if (plat_is_file(gCfgPath)) config_load(gCfgPath);
    else {
        /* first start: the package's own first-start settings (where the game files were when it was built) */
        char dflt[TRI_PATH];
        path_join(dflt, sizeof dflt, plat_exe_dir(), "trilogy-default.cfg");
        config_load(dflt);
        config_save(gCfgPath);
    }
    gSel = gCfg.last_game;
#ifdef __ANDROID__
    android_init_save_folder(gData);
#endif
#ifdef __SWITCH__
    collect_last_launch();                     /* back from a game: what it changed */
#endif
    refresh_installed();
    load_look();
}

static void start_first_search(void)
{
    int missing = 0, g;
    for (g = 0; g < GAME_COUNT; g++) if (!rom_ok(g)) missing++;
    if (missing) start_search(NULL, !gCfg.searched_home, 0);    /* the usual folders the first time, the remembered ones afterwards */
}

/* Everything that is not input: the search, the pending --play, the game that ends, the Android file import. */
/* The first look for the game files found none of the three: ask for their folder, as the games themselves did at their first start. */
static void ask_for_game_files(void)
{
    static int asked;
    int g, found = 0;
    if (asked || gSearchThread || gPlayOnly || gPlayPending >= 0 || gScreen != SCR_HOME) return;
    asked = 1;
    for (g = 0; g < GAME_COUNT; g++) found += rom_ok(g);
    if (found) return;
    message("Welcome to Pok\xC3\xA9mon Stadium Trilogy",
            "Where are your game files?\n\n"
            "Choose the folder that holds your copies of\n"
            "Pok\xC3\xA9mon Stadium 0, Pok\xC3\xA9mon Stadium and Pok\xC3\xA9mon Stadium 2\n"
            "(.z64 files). Game Boy games and their saves in the\n"
            "same folder are found too.\n\n"
#ifdef __ANDROID__
            "Tap to choose the folder.\n(Later: Settings > Find game files.)"
#else
            "Enter (or A, or a click): choose the folder.\n"
            "Esc: later (F2, or Settings > Find game files)."
#endif
            );
    gMsgFind = 1;
}

/* The first start: after the game files, the Game Boy Game Paks, once (the Game Boy games are looked for next to the game files). Not on the first
 * game: setting up is one go at the start. */
static void first_pak_setup(void)
{
    static int shown;
    int g, any = 0;
    if (shown || gCfg.pak_setup_done || gPlayOnly || gPlayPending >= 0 || gSearchThread || gScreen != SCR_HOME || gChild) return;
    for (g = 0; g < GAME_COUNT; g++) any |= rom_ok(g);
    if (!any) return;
    shown = 1;
    open_paks(-1);
}

static void app_step(void)
{
#ifndef __SWITCH__
    if (gCtlWait && SDL_GetTicks() - gCtlWaitStart > 8000) { gCtlWait = 0; snprintf(gCtlNote, sizeof gCtlNote, "Nothing was pressed; the button stays as it was."); }
#endif
    finish_search();
    ask_for_game_files();
    first_pak_setup();
    if (gPlayPending >= 0 && (!gSearchThread || rom_ok(gPlayPending))) {
        int g = gPlayPending;
        gPlayPending = -1;
        launch(g);                             /* without a file or program it says why, and the launcher stays open */
    }
    child_poll();
#ifdef __ANDROID__
    {
        int count = 0;
        char msg[512];
        if (android_import_poll(&count, msg, sizeof msg)) {
            gImporting = 0;
            if (count > 0) { char roms[TRI_PATH]; path_join(roms, sizeof roms, gData, "roms"); start_search(roms, 0, 1); }
            else if (msg[0]) message((strstr(msg, "save") || strstr(msg, "Save")) ? "Stadium saves" : "Game files", msg);
        }
    }
#endif
}

#ifndef __SWITCH__
/* ==== SDL: Linux, Windows, Android ======================================================================================== */
static int screenshot(const char *path)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(gCv.rgb, gCv.w, gCv.h, 24, gCv.w * 3, SDL_PIXELFORMAT_RGB24);
    int r = s ? SDL_SaveBMP(s, path) : -1;
    if (s) SDL_FreeSurface(s);
    return r;
}

static Key key_from_sdl(SDL_Keycode k, Uint16 mod)
{
    switch (k) {
    case SDLK_LEFT: case SDLK_a: return K_LEFT;
    case SDLK_RIGHT: case SDLK_d: return K_RIGHT;
    case SDLK_UP: case SDLK_w: return K_UP;
    case SDLK_DOWN: case SDLK_s: return K_DOWN;
    case SDLK_RETURN: if (mod & KMOD_ALT) return K_NONE; /* fall through */
    case SDLK_KP_ENTER: case SDLK_SPACE: case SDLK_x: return K_OK;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_z: case SDLK_AC_BACK: return K_BACK;
    case SDLK_F2: case SDLK_o: return K_FIND;
    case SDLK_TAB: return K_SETTINGS;
    case SDLK_p: case SDLK_F3: return K_PAKS;
    default: return K_NONE;
    }
}

static Key key_from_pad(Uint8 b, SDL_JoystickID which)
{
    /* a Nintendo pad reports its buttons by their labels (SDL's default), so its A is already the right face button */
    if (pad_is_nintendo(which)) { if (b == SDL_CONTROLLER_BUTTON_A) return K_OK; if (b == SDL_CONTROLLER_BUTTON_B) return K_BACK; }
    switch (b) {
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return K_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return K_RIGHT;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return K_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return K_DOWN;
    /* the Nintendo way, as in the games: the right face button (A on an N64 or Switch pad, B on an Xbox pad, circle on a PlayStation pad) chooses,
     * the bottom one (B / A / cross) goes back */
    case SDL_CONTROLLER_BUTTON_B: return K_OK;
    case SDL_CONTROLLER_BUTTON_A: return K_BACK;
    case SDL_CONTROLLER_BUTTON_Y: return K_FIND;
    case SDL_CONTROLLER_BUTTON_X: return K_PAKS;
    case SDL_CONTROLLER_BUTTON_BACK: return K_SETTINGS;
    case SDL_CONTROLLER_BUTTON_START: return K_PLAY;
    default: return K_NONE;
    }
}

int main(int argc, char **argv)
{
    const char *shot = NULL;
    int i, shot_screen = SCR_HOME, shot_sel = -1, no_search = 0, play = -1, win_w = 960, win_h = 720;
    Uint32 last = 0;
    static int stick_held[8];

#ifdef _WIN32
    _fmode = _O_BINARY;                        /* open() and fopen() never translate line ends, in the launcher or in a game */
    {
        void trilogy_win_timing_init(void);
        trilogy_win_timing_init();             /* the 1 ms timer tick for the menu and the games (win_timing.c) */
    }
#endif
    {
        int err = 0;
        TrilogyMain fn = session_game(&argc, &argv, &err);
#ifdef __ANDROID__
        /* every game plays in landscape: Pokemon Stadium 2's resizable window would otherwise let SDL replace the screen's landscape setting
         * with "any orientation" (a phone held upright showed it in portrait) */
        if (fn) SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
        /* and the phone's motion sensor is no controller: SDL would make it one, and it took controller 1 from the touch controls in Stadium 2 */
        if (fn) SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
#endif
        if (fn) return fn(argc, argv);
        if (err) return 2;
    }

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--screen") && i + 1 < argc) {
            const char *s = argv[++i];
            shot_screen = !strcmp(s, "settings") ? SCR_SETTINGS : !strcmp(s, "browse") ? SCR_BROWSE : !strcmp(s, "about") ? SCR_MESSAGE
                        : !strcmp(s, "paks") ? SCR_PAKS : !strcmp(s, "pakpick") ? SCR_PAKPICK : !strcmp(s, "controls") ? SCR_CONTROLS
                        : !strcmp(s, "welcome") ? -1 : SCR_HOME;
        } else if (!strcmp(argv[i], "--select") && i + 1 < argc) shot_sel = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-search")) no_search = 1;
#ifdef __ANDROID__
        else if (!strcmp(argv[i], "--libdir") && i + 1 < argc) android_set_libdir(argv[++i]);
#endif
        else if (!strcmp(argv[i], "--play") && i + 1 < argc) {
            int g;
            for (g = 0; g < GAME_COUNT; g++) if (!strcmp(argv[i + 1], kGames[g].id)) play = g;
            if (play < 0) { fprintf(stderr, "--play: kyujo, kyujo0 or kyujo2\n"); return 2; }
            i++;
        }
        else if (!strcmp(argv[i], "--version")) { printf("Pokemon Stadium Trilogy %s\n", TRILOGY_VERSION); return 0; }
        else if (argv[i][0] != '-') { /* a file or folder given on the command line: used like a dropped one, below */ }
        else { fprintf(stderr, "usage: %s [game file or folder] [--play kyujo|kyujo0|kyujo2] [--screenshot out.bmp [--screen home|settings|browse|about|paks|pakpick|controls|welcome] [--select N]]\n", argv[0]); return 2; }
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    gInput = IN_TOUCH;
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "Pokemon Stadium Trilogy: SDL could not start: %s\n", SDL_GetError());
        return 1;
    }
    app_start();
    for (i = 1; i < argc; i++)
        if (argv[i][0] != '-' && (i == 1 || (strcmp(argv[i - 1], "--screenshot") && strcmp(argv[i - 1], "--screen") && strcmp(argv[i - 1], "--select")
                                             && strcmp(argv[i - 1], "--play") && strcmp(argv[i - 1], "--libdir"))))
            use_dropped_or_picked(argv[i]);

#ifndef __ANDROID__
    {
        /* a 4:3 window three quarters as tall as the screen, or the player's last saved windowed size */
        SDL_DisplayMode dm;
        if (SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.h > 0) {
            win_h = dm.h * 3 / 4;
            if (win_h < 480) win_h = 480;
            win_w = win_h * 4 / 3;
            if (win_w > dm.w) { win_w = dm.w; win_h = win_w * 3 / 4; }
        }
        if (gCfg.win_w >= 640 && gCfg.win_h >= 480) { win_w = gCfg.win_w; win_h = gCfg.win_h; }
        gWinW = win_w; gWinH = win_h;
    }
#endif
    gWin = SDL_CreateWindow(TRILOGY_NAME, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (shot ? SDL_WINDOW_HIDDEN : 0) |
#ifdef __ANDROID__
                            SDL_WINDOW_FULLSCREEN
#else
                            (gCfg.fullscreen && !shot ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)
#endif
                            );
    if (!gWin) { fprintf(stderr, "Pokemon Stadium Trilogy: no window: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowMinimumSize(gWin, 640, 480);
    if (!shot) { SDL_RaiseWindow(gWin); plat_focus_process_window(); }
    {
        SDL_Surface *icon = SDL_CreateRGBSurfaceWithFormatFrom((void *)kIcon64, 64, 64, 32, 64 * 4, SDL_PIXELFORMAT_RGBA32);
        if (icon) { SDL_SetWindowIcon(gWin, icon); SDL_FreeSurface(icon); }
    }
    gRen = SDL_CreateRenderer(gWin, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!gRen) gRen = SDL_CreateRenderer(gWin, -1, SDL_RENDERER_SOFTWARE);
    if (!gRen) { fprintf(stderr, "Pokemon Stadium Trilogy: no renderer: %s\n", SDL_GetError()); return 1; }

    if (shot) {
        int g;
        for (g = 0; g < GAME_COUNT; g++) gRaise[g] = g == (shot_sel >= 0 ? shot_sel : gSel) ? 1.f : 0.f;
        if (shot_sel >= 0 && shot_sel < GAME_COUNT) gSel = shot_sel;
        gScreen = shot_screen < 0 ? SCR_HOME : (Screen)shot_screen;
        if (gScreen == SCR_BROWSE) browse_start(-1);
        if (gScreen == SCR_MESSAGE) { gScreen = SCR_HOME; about(); }
        if (shot_screen < 0) ask_for_game_files();       /* --screen welcome: the first-start question (when no game file is known) */
        if (gScreen == SCR_SETTINGS && shot_sel >= 0) gSetSel = shot_sel;
        if (gScreen == SCR_CONTROLS) { controls_open(); if (shot_sel >= 0) { gCtlDev = shot_sel / 100; gCtlSel = shot_sel % 100; } }
        if (gScreen == SCR_PAKS || gScreen == SCR_PAKPICK) { Screen s = gScreen; open_paks(-1); gScreen = s; if (shot_sel >= 0) gPakSel = gPakPort = shot_sel; }
        fit_canvas();
        draw_frame();
        return screenshot(shot) == 0 ? 0 : 1;
    }

    if (play >= 0) {
        gSel = play;
        gPlayOnly = 1;
        gPlayPending = play;                   /* started below, once its file is known (or the search has ended) */
    }
    if (!no_search) start_first_search();

    while (!gQuit) {
        SDL_Event ev;
        Uint32 now = SDL_GetTicks();
        int wait = gChild ? 250 : 15;
        if (SDL_WaitEventTimeout(&ev, wait)) {
            do {
                switch (ev.type) {
                case SDL_QUIT:
                    /* with a game running the window is hidden: this is the system asking the launcher to end (SIGTERM, log out) */
                    if (gChild) plat_child_stop(gChild);
                    gQuit = 1;
                    break;
#if !defined(__SWITCH__) && !defined(__ANDROID__)
                case SDL_WINDOWEVENT:
                    if (!gChild && (ev.window.event == SDL_WINDOWEVENT_MOVED || ev.window.event == SDL_WINDOWEVENT_RESIZED || ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
                        fe_remember_windowed();
                    break;
#endif
                case SDL_KEYDOWN:
                    if (gChild) break;
                    if (gScreen == SCR_CONTROLS && ctl_wait_event(&ev)) break;
#ifdef __ANDROID__
                    if (ev.key.keysym.sym == SDLK_AC_BACK) { handle_key(gScreen == SCR_HOME ? K_SETTINGS : K_BACK); break; }
#endif
                    gInput = IN_KEYS;
                    if (ev.key.keysym.sym == SDLK_F11 || (ev.key.keysym.sym == SDLK_RETURN && (ev.key.keysym.mod & KMOD_ALT))) toggle_fullscreen();
                    else handle_key(key_from_sdl(ev.key.keysym.sym, ev.key.keysym.mod));
                    break;
                case SDL_CONTROLLERDEVICEADDED: pad_added(ev.cdevice.which); break;
                case SDL_CONTROLLERDEVICEREMOVED: pad_removed(ev.cdevice.which); break;
                case SDL_CONTROLLERBUTTONDOWN:
                    if (gChild) break;
                    gInput = IN_PAD;
                    if (gScreen == SCR_CONTROLS && ctl_wait_event(&ev)) break;
                    handle_key(key_from_pad(ev.cbutton.button, ev.cbutton.which));
                    break;
                case SDL_CONTROLLERAXISMOTION: {
                    /* the left stick moves like the D-pad: one step each time it is pushed past half way */
                    int axis = ev.caxis.axis, v = ev.caxis.value;
                    if (gChild) break;
                    if (gScreen == SCR_CONTROLS && gCtlWait) { ctl_wait_event(&ev); break; }
                    if (axis > 1) break;
                    if (v > 16000 && stick_held[axis * 2] == 0) { stick_held[axis * 2] = 1; gInput = IN_PAD; handle_key(axis == 0 ? K_RIGHT : K_DOWN); }
                    else if (v < -16000 && stick_held[axis * 2 + 1] == 0) { stick_held[axis * 2 + 1] = 1; gInput = IN_PAD; handle_key(axis == 0 ? K_LEFT : K_UP); }
                    if (v < 8000) stick_held[axis * 2] = 0;
                    if (v > -8000) stick_held[axis * 2 + 1] = 0;
                    break;
                }
                case SDL_MOUSEMOTION:
                    if (ev.motion.which == SDL_TOUCH_MOUSEID) break;           /* a finger moving does not select */
                    if (!gChild && (ev.motion.xrel || ev.motion.yrel)) { gInput = IN_MOUSE; mouse(ev.motion.x, ev.motion.y, 0); }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (!gChild && ev.button.button == SDL_BUTTON_LEFT) {
                        gInput = ev.button.which == SDL_TOUCH_MOUSEID ? IN_TOUCH : IN_MOUSE;
                        mouse(ev.button.x, ev.button.y, 1);
                    }
                    else if (!gChild && ev.button.button == SDL_BUTTON_RIGHT) handle_key(K_BACK);
                    break;
                case SDL_MOUSEWHEEL:
                    if (!gChild) handle_key(ev.wheel.y > 0 ? K_UP : K_DOWN);
                    break;
                case SDL_DROPFILE:
                    if (!gChild && ev.drop.file) use_dropped_or_picked(ev.drop.file);
                    SDL_free(ev.drop.file);
                    break;
                }
            } while (SDL_PollEvent(&ev));
        }
        app_step();
#ifdef __ANDROID__
        if (!gChild && !gQuit) {
            static int prev_tmask;
            static Uint32 held_since, last_rep;
            int tmask = android_touch_mask();
            int tdown = tmask & ~prev_tmask;
            prev_tmask = tmask;
            if (tdown) gInput = IN_PAD;
            if (tdown & TRI_TB_LEFT) handle_key(K_LEFT);
            if (tdown & TRI_TB_RIGHT) handle_key(K_RIGHT);
            if (tdown & TRI_TB_UP) handle_key(K_UP);
            if (tdown & TRI_TB_DOWN) handle_key(K_DOWN);
            if (tdown & TRI_TB_A) handle_key(K_OK);
            if (tdown & TRI_TB_B) handle_key(K_BACK);
            if (tdown & TRI_TB_X) handle_key(K_PAKS);
            if (tdown & TRI_TB_Y) handle_key(K_FIND);
            if (tdown & TRI_TB_START) handle_key(K_PLAY);
            if (tdown & TRI_TB_MENU) handle_key(K_SETTINGS);
            if (tmask & (TRI_TB_UP | TRI_TB_DOWN)) {
                if (tdown & (TRI_TB_UP | TRI_TB_DOWN)) held_since = last_rep = now;
                else if (now - held_since > 400 && now - last_rep > 110) {
                    handle_key((tmask & TRI_TB_UP) ? K_UP : K_DOWN);
                    last_rep = now;
                }
            }
        }
#endif
        if (gChild && !gQuit) continue;
        if (last == 0) last = now;
        gTime += (now - last) / 1000.0;
        last = now;
        present();
    }
    config_save(gCfgPath);
    SDL_Quit();
    return 0;
}

#else
/* ==== Nintendo Switch: the frame buffer and the Joy-Cons, without SDL (compat.h says why) ================================== */
#define FB_W 1280
#define FB_H 720
static Framebuffer gFb;

static void fit_canvas(void)
{
    if (gCv.rgb) return;
    gCv.w = 853; gCv.h = 480;                                   /* 480 high, as wide as 16:9 */
    gCv.rgb = (uint8_t *)calloc((size_t)gCv.w * 480, 3);
}

/* the canvas, 1.5 times larger, into the frame buffer (bilinear; the source steps are worked out once) */
static void present(void)
{
    static int sx0[FB_W], sfx[FB_W], sy0[FB_H], sfy[FB_H], ready;
    u32 stride;
    u8 *fb;
    int x, y;
    fit_canvas();
    draw_frame();
    if (!ready) {
        for (x = 0; x < FB_W; x++) { int s = (int)(((2 * x + 1) * gCv.w * 256LL) / (2 * FB_W)) - 128; if (s < 0) s = 0; sx0[x] = s >> 8; sfx[x] = s & 255; if (sx0[x] >= gCv.w - 1) { sx0[x] = gCv.w - 2; sfx[x] = 255; } }
        for (y = 0; y < FB_H; y++) { int s = (int)(((2 * y + 1) * 480 * 256LL) / (2 * FB_H)) - 128; if (s < 0) s = 0; sy0[y] = s >> 8; sfy[y] = s & 255; if (sy0[y] >= 479) { sy0[y] = 478; sfy[y] = 255; } }
        ready = 1;
    }
    fb = (u8 *)framebufferBegin(&gFb, &stride);
    for (y = 0; y < FB_H; y++) {
        const uint8_t *r0 = gCv.rgb + (size_t)sy0[y] * gCv.w * 3, *r1 = r0 + (size_t)gCv.w * 3;
        u32 *out = (u32 *)(fb + (size_t)y * stride);
        int fy = sfy[y];
        for (x = 0; x < FB_W; x++) {
            const uint8_t *a = r0 + sx0[x] * 3, *b = r1 + sx0[x] * 3;
            int fx = sfx[x], c, px[3];
            for (c = 0; c < 3; c++) {
                int t = a[c] + (((a[c + 3] - a[c]) * fx) >> 8), u = b[c] + (((b[c + 3] - b[c]) * fx) >> 8);
                px[c] = t + (((u - t) * fy) >> 8);
            }
            out[x] = 0xFF000000u | (u32)px[2] << 16 | (u32)px[1] << 8 | (u32)px[0];   /* RGBA8888 in memory: R first */
        }
    }
    framebufferEnd(&gFb);
}

static void switch_leave_menu(void)
{
    if (gSearchThread) { SDL_WaitThread(gSearchThread, NULL); gSearchThread = NULL; }
    framebufferClose(&gFb);
}

int main(int argc, char **argv)
{
    PadState pad;
    u64 held_since = 0, last_repeat = 0, prev_touch = 0;
    Uint32 last = 0;
    AppletType type = appletGetAppletType();

    switch_set_self(argc > 0 ? argv[0] : NULL);
    {
        int err = 0;
        TrilogyMain fn = session_game(&argc, &argv, &err);    /* a game started again by itself (Restart loads this program with --game) */
        if (fn) return fn(argc, argv);
        if (err) return 2;
    }
    framebufferCreate(&gFb, nwindowGetDefault(), FB_W, FB_H, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&gFb);
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    gInput = IN_CONSOLE;
    app_start();
    if (type != AppletType_Application && type != AppletType_SystemApplication)
        message("Started in applet mode",
                "The trilogy was opened from the Album (applet mode), which leaves the games\n"
                "little memory: Pok\xC3\xA9mon Stadium 2 needs the full amount.\n\n"
                "Open the Homebrew Menu by holding R while you start any game (title\n"
                "takeover), then start the trilogy from there.");
    start_first_search();

    while (!gQuit && appletMainLoop()) {
        u64 down, held, now_ns = armTicksToNs(armGetSystemTick());
        Uint32 now = SDL_GetTicks();
        HidTouchScreenState ts = {0};
        padUpdate(&pad);
        down = padGetButtonsDown(&pad);
        held = padGetButtons(&pad);
        if (down) gInput = IN_CONSOLE;
        if (down & (HidNpadButton_AnyLeft)) handle_key(K_LEFT);
        if (down & (HidNpadButton_AnyRight)) handle_key(K_RIGHT);
        if (down & (HidNpadButton_AnyUp)) handle_key(K_UP);
        if (down & (HidNpadButton_AnyDown)) handle_key(K_DOWN);
        if (down & HidNpadButton_A) handle_key(K_OK);
        if (down & HidNpadButton_B) handle_key(K_BACK);
        if (down & HidNpadButton_X) handle_key(K_PAKS);
        if (down & HidNpadButton_Y) handle_key(K_FIND);
        if (down & HidNpadButton_Plus) handle_key(K_PLAY);
        if (down & HidNpadButton_Minus) handle_key(K_SETTINGS);
        /* holding up or down walks through a list */
        if (held & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) {
            if (down & (HidNpadButton_AnyUp | HidNpadButton_AnyDown)) held_since = last_repeat = now_ns;
            else if (now_ns - held_since > 400000000ULL && now_ns - last_repeat > 110000000ULL) {
                handle_key(held & HidNpadButton_AnyUp ? K_UP : K_DOWN);
                last_repeat = now_ns;
            }
        }
        /* the touch screen: a tap is a click at that place of the picture */
        if (hidGetTouchScreenStates(&ts, 1) && ts.count > 0) {
            if (!prev_touch) {
                gInput = IN_TOUCH;
                mouse((int)ts.touches[0].x, (int)ts.touches[0].y, 1);
            }
            prev_touch = 1;
        } else prev_touch = 0;
        app_step();
        if (last == 0) last = now;
        gTime += (now - last) / 1000.0;
        last = now;
        if (!gQuit) present();
    }
    config_save(gCfgPath);
    if (gSearchThread) { SDL_WaitThread(gSearchThread, NULL); gSearchThread = NULL; }
    framebufferClose(&gFb);
    return 0;
}
#endif
