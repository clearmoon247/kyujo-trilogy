/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * trilogy.h - shared declarations of the Pokemon Stadium Trilogy launcher.
 *
 * The launcher shows the three games as Game Paks, finds the player's own game files, keeps the one Game Boy
 * Transfer Pak set-up that all three games use, and starts the chosen game's own program (the ports Kyujo0, Kyujo and
 * Kyujo2) with the right file and data folder. It contains
 * no game code and no game data: the font, the Game Pak Check wallpaper and the title cards are read from the player's
 * game files every time it starts.
 */
#ifndef TRILOGY_H
#define TRILOGY_H

#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

#define TRILOGY_VERSION "0.9.0"
#define TRILOGY_NAME "Pok\xC3\xA9mon Stadium Trilogy"
#define TRI_PATH 1024

/* ---- the three games, in their order on the screen (left to right) ---------------------------------------------- */
enum { GAME_KYUJO0 = 0, GAME_KYUJO, GAME_KYUJO2, GAME_COUNT };

typedef struct GameInfo {
    const char *id;            /* "kyujo", "kyujo0", "kyujo2": folder names under games/ and data/ */
    const char *title;         /* UTF-8, shown on the Game Pak */
    const char *moulded;       /* the short name moulded into the cartridge's plastic */
    const char *region;        /* the line under the title */
    const char *needs;         /* which game file it needs, in words */
    const char *exe;           /* the game's own program name in its project (for reference) */
    const char *cfg;           /* the game's own settings file in its data folder */
    const char *sha1;          /* the one supported dump (byte order .z64) */
    uint32_t size;
} GameInfo;
extern const GameInfo kGames[GAME_COUNT];

/* ---- the games built into this program (modules.c) ---------------------------------------------------------------------- */
typedef int (*TrilogyMain)(int argc, char **argv);
TrilogyMain trilogy_module(int game);                       /* NULL when that game is not built in */
TrilogyMain trilogy_kyujo_module(int rev);                  /* Pokemon Stadium (USA): rev 0, 1 or 2 */
#ifdef __ANDROID__
void trilogy_set_kyujo_rev(int rev);                        /* selects which Stadium (USA) revision receives JNI callbacks */
#endif
const char *plat_self_exe(void);                            /* this program's own file */

/* ---- images ---------------------------------------------------------------------------------------------------- */
typedef struct Image { int w, h; uint8_t *rgba; } Image;     /* rgba: w*h*4 bytes, top row first */
void image_free(Image *im);

/* ---- the drawing surface --------------------------------------------------------------------------------------- */
/* Everything is drawn on a canvas 480 pixels high and as wide as the window's shape asks (at least 640): the same
 * coordinates as the games' own hi-res menus. The canvas is then scaled to the window. */
typedef struct Canvas { uint8_t *rgb; int w, h; } Canvas;
void cv_blend(Canvas *cv, int x, int y, uint32_t rgb, int alpha);
void cv_fill(Canvas *cv, int x, int y, int w, int h, uint32_t rgb, int alpha);
void cv_round(Canvas *cv, int x, int y, int w, int h, int r, uint32_t rgb, int alpha);        /* filled, rounded corners */
void cv_vgrad(Canvas *cv, int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom, int alpha);
void cv_frame(Canvas *cv, int x, int y, int w, int h, int t, uint32_t rgb, int alpha);       /* outline t pixels thick */
/* An image scaled into (x, y, w, h) with bilinear filtering; alpha 0..255 multiplies the image's own alpha. */
void cv_image(Canvas *cv, const Image *im, int x, int y, int w, int h, int alpha);
void cv_triangle_right(Canvas *cv, int x, int y, int size, uint32_t rgb);                    /* the menus' cursor */

/* ---- the look: font and wallpaper (skin.c) --------------------------------------------------------------------- */
enum { FONT_10 = 0, FONT_12, FONT_16, FONT_20, FONT_24, FONT_32, FONT_SIZES };
/* Reads the font and the Game Pak Check wallpaper from a Pokemon Stadium (USA) file. Returns 1 if they were read; with
 * 0 (or before it is called) the launcher uses its own plain font and wallpaper. */
int skin_load_from_rom(const char *path);
int skin_from_game(void);                                   /* 1 while the game's own look is in use */
int text_width(int size, const char *utf8);
int text_height(int size);
void text_draw(Canvas *cv, int size, int x, int y, const char *utf8, uint32_t rgb, int shadow);
void text_center(Canvas *cv, int size, int cx, int y, const char *utf8, uint32_t rgb, int shadow);
void skin_background(Canvas *cv, int scroll);              /* fills the whole canvas */

/* ---- reading game files (romfile.c) ---------------------------------------------------------------------------- */
typedef struct RomFile { FILE *f; int swap; uint32_t size; } RomFile;     /* swap: 0 .z64, 1 .v64 (16-bit), 2 .n64 (32-bit) */
int rom_open(RomFile *r, const char *path);
int rom_read(RomFile *r, uint32_t offset, void *out, uint32_t n);         /* in .z64 byte order; returns 1 on success */
void rom_close(RomFile *r);
/* Decompresses a "PERS-SZP" asset at `offset` (Yay0 inside). Returns a malloc'ed buffer, or NULL. */
uint8_t *rom_pers_szp(RomFile *r, uint32_t offset, uint32_t max_in, uint32_t *out_size);
int rom_stadium_revision(RomFile *r);                       /* Pokemon Stadium (USA): 0 first release, 1 Rev 1, 2 Rev 2 (header byte 0x3F) */
int rom_kyujo_revision(const char *path);                   /* same, by file path (0, 1 or 2) */

/* What a file is (romdb.c). */
typedef enum { ROM_NOT_N64 = 0, ROM_UNKNOWN, ROM_SUPPORTED, ROM_OTHER_VERSION } RomKind;
typedef struct RomIdent {
    RomKind kind;
    int game;                  /* GAME_* when ROM_SUPPORTED; the game it is a version of for ROM_OTHER_VERSION; -1 otherwise */
    const char *name;          /* a short name of what was recognised ("Pokemon Stadium (USA) Rev 1") or NULL */
} RomIdent;
RomIdent rom_identify(const char *path);
/* Game Boy cartridges: the name of a Pokemon cartridge from its header ("Pok\xC3\xA9mon Red"), or NULL for another
 * file; gen1 says whether the first Stadium games can use it (Red, Blue, Yellow, Green; Stadium 2 takes them all). */
const char *gb_cart_name(const char *path, int *gen1);
int gb_name_plausible(const char *name);                    /* .gb / .gbc */
int rom_name_plausible(const char *name);                   /* .z64 / .n64 / .v64, any case */
void sha1_buffer(const void *data, size_t n, char hex[41]);

/* ---- title cards (titlecard.c) --------------------------------------------------------------------------------- */
/* The game's title screen picture, read from its file. Returns 1 and fills `out` (caller frees), or 0. */
int titlecard_load(int game, const char *rom_path, Image *out);

/* ---- settings (config.c) --------------------------------------------------------------------------------------- */
#define ROM_DIRS 8
typedef struct Config {
    char rom[GAME_COUNT][TRI_PATH];       /* the file used for each game ("" = not found yet) */
    char rom_dirs[ROM_DIRS][TRI_PATH];    /* folders searched at every start */
    int fullscreen;
    int last_game;
    int searched_home;                    /* the one-time search of the usual folders was done */
    char pak_rom[4][TRI_PATH];            /* the Game Boy cartridge in the Transfer Pak of controller 1..4, for all three games */
    char pak_save[4][TRI_PATH];           /* its save ("" = the ROM's name with .sav, which is what the games use too) */
    int pak_setup_done;                   /* the Game Pak Setup page was shown once (before the first game) */
    /* the options the three games share, given to each game when it starts (and taken back from it when it ends) */
    int widescreen;                       /* 1: the games' picture is stretched to fill the window */
    int scale_style;                      /* picture scaling: 0 smooth, 1 sharp, 2 firm */
    int volume;                           /* sound volume, percent 0..100 */
    int pad_layout;                       /* 2: the gamepads in controls.cfg use the Nintendo layout (right button A, bottom button B), done once */
    int cheats_on;                        /* bit per game: its cheats were switched on once (the default in all three; the player may switch them off) */
    int wide_default;                     /* 1: the platform's default widescreen choice has been applied once (handhelds start widescreen) */
    int win_w, win_h;                     /* last windowed size on desktop (0 = platform default) */
} Config;
extern Config gCfg;
void config_load(const char *path);
void config_save(const char *path);
void config_add_rom_dir(const char *dir);

/* ---- the system (platform.c) ----------------------------------------------------------------------------------- */
const char *plat_exe_dir(void);                             /* the folder of the launcher program */
const char *plat_sep(void);
void path_join(char *out, size_t n, const char *a, const char *b);
const char *path_base(const char *p);
void path_parent(const char *p, char *out, size_t n);
int plat_is_dir(const char *p);
int plat_is_file(const char *p);
int plat_mkdirs(const char *p);
typedef struct DirEntry { char name[256]; int is_dir; uint64_t size; } DirEntry;
int plat_list_dir(const char *dir, DirEntry *out, int max);   /* sorted, directories first; -1 if unreadable. "" on Windows = drives */
void plat_home_dirs(char out[][TRI_PATH], int *n, int max);  /* Downloads, Documents, Desktop, home ... that exist */
/* Starts the program with arguments (argv[0] is the program) and environment additions ("NAME=value"); waits for it
 * to end. Returns its exit code, or -1 if it could not be started (`why` explains). */
typedef struct Child Child;
Child *plat_spawn(const char *const *argv, const char *const *env_add, const char *workdir, const char *log_path,
                  char *why, size_t why_n);       /* log_path: stdout/stderr go there (POSIX; NULL keeps them) */
int plat_child_done(Child *c, int *exit_code);               /* non-blocking: 1 when it has ended */
int plat_child_window_ready(Child *c);                       /* non-blocking: 1 once the child has a visible window (and brings it to front on Windows) */
unsigned long plat_current_pid(void);                        /* current process id (for Windows foreground handback) */
void plat_focus_process_window(void);                        /* brings this process's visible top-level window to the foreground on Windows */
void plat_child_stop(Child *c);                              /* asks the game to end (Linux: SIGTERM to its group); frees nothing */
int plat_pick_folder(char *out, size_t n);                   /* the system's own folder dialog; 0 if none or cancelled */
void plat_open_folder(const char *dir);                      /* shows a folder in the file manager */

#ifdef __ANDROID__
/* android.c: the launcher's Java activity */
#define TRI_TB_UP     (1 << 0)
#define TRI_TB_DOWN   (1 << 1)
#define TRI_TB_LEFT   (1 << 2)
#define TRI_TB_RIGHT  (1 << 3)
#define TRI_TB_A      (1 << 4)
#define TRI_TB_B      (1 << 5)
#define TRI_TB_X      (1 << 6)
#define TRI_TB_Y      (1 << 7)
#define TRI_TB_START  (1 << 8)
#define TRI_TB_MENU   (1 << 9)
int android_start_game(const char *id, const char *const *args, int n);
int android_game_ended(int *restart);
int android_import_start(const char *dest);
int android_import_poll(int *count, char *msg, size_t n);
int android_export_saves(const char *src);
int android_select_save_folder(const char *data_root);
void android_init_save_folder(const char *data_root);
void android_save_folder_label(char *out, size_t n);
void android_set_libdir(const char *dir);
const char *android_libdir(void);
int android_touch_mask(void);
#endif
#ifdef __SWITCH__
void switch_set_self(const char *argv0);        /* the launcher's own .nro, from argv[0] */
const char *switch_self(void);
#endif

#endif
