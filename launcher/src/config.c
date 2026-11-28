/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * config.c - the launcher's settings file, trilogy.cfg: one "key=value" per line, readable and editable by hand.
 *
 *   rom_kyujo=<file>   rom_kyujo0=<file>   rom_kyujo2=<file>     the game file used for each game
 *   rom_dir=<folder>                                               searched for game files at every start (repeatable)
 *   fullscreen=0|1     last_game=kyujo0|kyujo|kyujo2      searched_home=0|1
 *   game_widescreen=0|1  game_scale_style=0..2  game_volume=0..100            the options the three games share
 *   pak1_rom= .. pak4_rom=, pak1_save= .. pak4_save=, pak_setup_done=0|1   the Transfer Paks all three games use
 *   pad_layout=2  cheats_on=<bits>                                 changes made once to the games' shared settings (see main.c)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trilogy.h"

Config gCfg;

static void chomp(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = 0;
}

void config_add_rom_dir(const char *dir)
{
    int i;
    if (!dir || !dir[0]) return;
    for (i = 0; i < ROM_DIRS; i++) if (strcmp(gCfg.rom_dirs[i], dir) == 0) return;
    for (i = 0; i < ROM_DIRS; i++) if (!gCfg.rom_dirs[i][0]) { snprintf(gCfg.rom_dirs[i], TRI_PATH, "%s", dir); return; }
    memmove(gCfg.rom_dirs[0], gCfg.rom_dirs[1], sizeof gCfg.rom_dirs[0] * (ROM_DIRS - 1));   /* full: forget the oldest */
    snprintf(gCfg.rom_dirs[ROM_DIRS - 1], TRI_PATH, "%s", dir);
}

void config_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[TRI_PATH + 64];
    memset(&gCfg, 0, sizeof gCfg);
    gCfg.last_game = GAME_KYUJO;                      /* the centre Game Pak */
    gCfg.volume = 100;
    gCfg.widescreen = 1;                              /* widescreen by default on all platforms (player may switch back to 4:3 in Settings) */
#if !defined(__ANDROID__) && !defined(__SWITCH__)
    gCfg.fullscreen = 1;                              /* Linux and Windows start full screen by default (player may switch to windowed in Settings or F11/Alt+Enter) */
#endif
    if (!f) {
        gCfg.wide_default = 1;
        return;
    }
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        int g;
        chomp(line);
        if (!eq || line[0] == '#') continue;
        *eq = 0;
        for (g = 0; g < GAME_COUNT; g++) {
            char key[32];
            snprintf(key, sizeof key, "rom_%s", kGames[g].id);
            if (strcmp(line, key) == 0) snprintf(gCfg.rom[g], TRI_PATH, "%s", eq + 1);
        }
        if (strcmp(line, "rom_dir") == 0) config_add_rom_dir(eq + 1);
        else if (strcmp(line, "fullscreen") == 0) gCfg.fullscreen = atoi(eq + 1) != 0;
        else if (strcmp(line, "last_game") == 0) {               /* the game's id (0.1.0 wrote a number: ignored) */
            for (g = 0; g < GAME_COUNT; g++) if (!strcmp(eq + 1, kGames[g].id)) gCfg.last_game = g;
        }
        else if (strcmp(line, "searched_home") == 0) gCfg.searched_home = atoi(eq + 1) != 0;
        else if (strcmp(line, "pak_setup_done") == 0) gCfg.pak_setup_done = atoi(eq + 1) != 0;
        else if (strcmp(line, "pad_layout") == 0) gCfg.pad_layout = atoi(eq + 1);
        else if (strcmp(line, "cheats_on") == 0) gCfg.cheats_on = atoi(eq + 1);
        else if (strcmp(line, "wide_default") == 0) gCfg.wide_default = atoi(eq + 1) != 0;
        else if (strcmp(line, "win_w") == 0) { g = atoi(eq + 1); if (g >= 640 && g <= 7680) gCfg.win_w = g; }
        else if (strcmp(line, "win_h") == 0) { g = atoi(eq + 1); if (g >= 480 && g <= 4320) gCfg.win_h = g; }
        else if (strcmp(line, "game_widescreen") == 0) gCfg.widescreen = atoi(eq + 1) != 0;
        else if (strcmp(line, "game_scale_style") == 0) { g = atoi(eq + 1); gCfg.scale_style = g >= 0 && g <= 2 ? g : 0; }
        else if (strcmp(line, "game_volume") == 0) { g = atoi(eq + 1); gCfg.volume = g < 0 ? 0 : g > 100 ? 100 : g; }
        else if (!strncmp(line, "pak", 3) && line[3] >= '1' && line[3] <= '4' && line[4] == '_') {
            int p = line[3] - '1';
            if (!strcmp(line + 5, "rom")) snprintf(gCfg.pak_rom[p], TRI_PATH, "%s", eq + 1);
            else if (!strcmp(line + 5, "save")) snprintf(gCfg.pak_save[p], TRI_PATH, "%s", eq + 1);
        }
    }
    fclose(f);
    if (!gCfg.wide_default) {
        gCfg.widescreen = 1;
#if !defined(__ANDROID__) && !defined(__SWITCH__)
        gCfg.fullscreen = 1;
#endif
        gCfg.wide_default = 1;
    }
}

void config_save(const char *path)
{
    char tmp[TRI_PATH + 8];
    FILE *f;
    int i;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# Pok\xC3\xA9mon Stadium Trilogy settings (written by the launcher; safe to edit while it is closed)\n");
    for (i = 0; i < GAME_COUNT; i++) fprintf(f, "rom_%s=%s\n", kGames[i].id, gCfg.rom[i]);
    for (i = 0; i < ROM_DIRS; i++) if (gCfg.rom_dirs[i][0]) fprintf(f, "rom_dir=%s\n", gCfg.rom_dirs[i]);
    fprintf(f, "fullscreen=%d\nlast_game=%s\nsearched_home=%d\n", gCfg.fullscreen, kGames[gCfg.last_game].id, gCfg.searched_home);
    fprintf(f, "# Options given to all three games (fullscreen above is shared too)\ngame_widescreen=%d\ngame_scale_style=%d\ngame_volume=%d\n",
            gCfg.widescreen, gCfg.scale_style, gCfg.volume);
    fprintf(f, "# Game Boy cartridges in the Transfer Paks of controllers 1-4, given to all three games (save empty = <rom>.sav)\npak_setup_done=%d\n", gCfg.pak_setup_done);
    for (i = 0; i < 4; i++) fprintf(f, "pak%d_rom=%s\npak%d_save=%s\n", i + 1, gCfg.pak_rom[i], i + 1, gCfg.pak_save[i]);
    fprintf(f, "# Done once to the games' shared settings: the Nintendo button layout for gamepads, cheats switched on (bit per game)\npad_layout=%d\ncheats_on=%d\nwide_default=%d\n",
            gCfg.pad_layout, gCfg.cheats_on, gCfg.wide_default);
    if (gCfg.win_w >= 640 && gCfg.win_h >= 480) fprintf(f, "win_w=%d\nwin_h=%d\n", gCfg.win_w, gCfg.win_h);
    if (fclose(f) != 0) { remove(tmp); return; }
    remove(path);                       /* Windows: rename does not replace */
    rename(tmp, path);
}
