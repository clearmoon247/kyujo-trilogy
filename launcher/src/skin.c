/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * skin.c - the launcher's look: the game's own letters and its Game Pak Check wallpaper, read from the player's
 * Pokemon Stadium (USA) file, as Kyujo's own menus do (Kyujo src/platform/host_gameui.c documents both formats).
 *
 *   Font       ROM archive at 0x3BA190 (BinArchive: file count at +12, then 16 bytes per file: offset, size). Six files,
 *              one per letter size, each a PERS-SZP/Yay0 asset: 0x90 bytes of advance widths (one per glyph slot), then
 *              the bitmaps, W*H bytes each, "IA" nibbles (intensity high, alpha low). Cells: 16x10, 16x12, 16x16, 24x20,
 *              24x24, 32x32. The character code -> slot table is 192 bytes at ROM 0x70250 (codes 0x20..0x7F, then
 *              0xA0..0xFF), the same table Kyujo2 reads for its menus.
 *   Wallpaper  128x64 I4 texture at offset 0xF780 of the asset at ROM 0x4EB0C0 (menu_select_ui), tiled over the screen
 *              with colour = PRIM + (ENV - PRIM) * texel, PRIM (120,100,40), ENV (180,180,100).
 *
 * The offsets are the first release's; Rev 1 and Rev 2 (header byte 0x3F = 1 / 2) keep the same files at other offsets, taken from the
 * decomp's layouts (yamls/us_rev1, us_rev2: the segments fonts, backgrounds, menu_select_ui; the character table moved with the code in Rev 2
 * and has one entry changed there, so each release's own table is read).
 *
 * Nothing of this is stored in the launcher. Without that file, a plain built-in 5x7 font and a plain wallpaper in
 * the same colours are used instead (both drawn by this program's authors; not taken from any game).
 */
#include <stdlib.h>
#include <string.h>

#include "trilogy.h"

/* per release of Pokemon Stadium (USA): first release, Rev 1, Rev 2 */
static const struct { uint32_t fonts, fonts_end, glyphs, menu_ui, menu_ui_end; } kSkinAt[3] = {
    { 0x3BA190u, 0x3CB130u, 0x70250u, 0x4EB0C0u, 0x5046B0u },
    { 0x3BA230u, 0x3CB1D0u, 0x70250u, 0x4ED630u, 0x5058F0u },
    { 0x3BA730u, 0x3CB6D0u, 0x70390u, 0x4EDB30u, 0x505DF0u },
};
static int sRev;
#define FONTS_ROM      kSkinAt[sRev].fonts
#define FONTS_ROM_END  kSkinAt[sRev].fonts_end
#define GLYPH_TABLE    kSkinAt[sRev].glyphs
#define MENU_UI_ROM    kSkinAt[sRev].menu_ui
#define MENU_UI_END    kSkinAt[sRev].menu_ui_end

#define BG_TEX_OFFSET  0xF780u
#define GLYPH_SLOTS    145
#define FONT_HEADER    0x90u

static const struct { int w, h; } kCell[FONT_SIZES] = { {16, 10}, {16, 12}, {16, 16}, {24, 20}, {24, 24}, {32, 32} };

static uint8_t *sFont[FONT_SIZES];
static uint8_t sGlyphTable[192];
static uint8_t sTile[128 * 64];      /* the wallpaper texture, 0..255 per texel */
static int sGameFont, sGameTile;

int skin_from_game(void) { return sGameFont; }

int skin_load_from_rom(const char *path)
{
    RomFile r;
    uint8_t head[16], ent[16];
    uint32_t n, i, sz;
    uint8_t *ui;
    if (sGameFont && sGameTile) return 1;
    if (!rom_open(&r, path)) return 0;
    sRev = rom_stadium_revision(&r);
    if (!sGameFont && rom_read(&r, FONTS_ROM, head, 16) && rom_read(&r, GLYPH_TABLE, sGlyphTable, sizeof sGlyphTable)) {
        n = (uint32_t)head[12] << 24 | (uint32_t)head[13] << 16 | (uint32_t)head[14] << 8 | head[15];
        if (n >= FONT_SIZES && n < 64) {
            int ok = 1;
            for (i = 0; i < FONT_SIZES; i++) {
                uint32_t off, size;
                if (!rom_read(&r, FONTS_ROM + 16 + 16 * i, ent, 16)) { ok = 0; break; }
                off = (uint32_t)ent[0] << 24 | (uint32_t)ent[1] << 16 | (uint32_t)ent[2] << 8 | ent[3];
                size = (uint32_t)ent[4] << 24 | (uint32_t)ent[5] << 16 | (uint32_t)ent[6] << 8 | ent[7];
                if (off + size > FONTS_ROM_END - FONTS_ROM) { ok = 0; break; }
                sFont[i] = rom_pers_szp(&r, FONTS_ROM + off, size, &sz);
                if (!sFont[i] || sz < FONT_HEADER + (uint32_t)(GLYPH_SLOTS * kCell[i].w * kCell[i].h)) { ok = 0; break; }
            }
            if (!ok) for (i = 0; i < FONT_SIZES; i++) { free(sFont[i]); sFont[i] = NULL; }
            sGameFont = ok;
        }
    }
    if (!sGameTile && (ui = rom_pers_szp(&r, MENU_UI_ROM, MENU_UI_END - MENU_UI_ROM, &sz)) != NULL) {
        if (sz >= BG_TEX_OFFSET + 128 * 64 / 2) {
            for (i = 0; i < 128 * 64; i++) {
                uint8_t b = ui[BG_TEX_OFFSET + i / 2];
                sTile[i] = (uint8_t)(((i & 1) ? (b & 15) : (b >> 4)) * 17);
            }
            sGameTile = 1;
        }
        free(ui);
    }
    rom_close(&r);
    return sGameFont && sGameTile;
}

/* ---- UTF-8 to the games' 8-bit codes (Latin-1) ------------------------------------------------------------------- */
static const char *next_code(const char *s, unsigned *code)
{
    unsigned char c = (unsigned char)*s;
    if (c < 0x80) { *code = c; return s + 1; }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) { *code = (c & 0x1Fu) << 6 | (s[1] & 0x3Fu); return s + 2; }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *code = (c & 0x0Fu) << 12 | (s[1] & 0x3Fu) << 6 | (s[2] & 0x3Fu); return s + 3;
    }
    *code = '?';
    while (*++s && ((unsigned char)*s & 0xC0) == 0x80) {}
    return s;
}
static unsigned latin1(unsigned code)
{
    if (code < 0x100) return code;
    if (code == 0x2026) return '.';            /* ellipsis */
    if (code == 0x2013 || code == 0x2014) return '-';
    if (code == 0x2019) return '\'';
    return '?';
}

/* ---- the built-in 5x7 font (fallback) ---------------------------------------------------------------------------- */
static const uint8_t kMini[95][7] = {
    {0,0,0,0,0,0,0},{4,4,4,4,0,0,4},{10,10,10,0,0,0,0},{10,10,31,10,31,10,10},{4,15,20,14,5,30,4},{24,25,2,4,8,19,3},
    {12,18,20,8,21,18,13},{12,4,8,0,0,0,0},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},{0,4,21,14,21,4,0},{0,4,4,31,4,4,0},
    {0,0,0,0,12,4,8},{0,0,0,31,0,0,0},{0,0,0,0,0,12,12},{0,1,2,4,8,16,0},{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},
    {14,17,1,2,4,8,31},{31,2,4,2,1,17,14},{2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{6,8,16,30,17,17,14},{31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14},{14,17,17,15,1,2,12},{0,12,12,0,12,12,0},{0,12,12,0,12,4,8},{2,4,8,16,8,4,2},{0,0,31,0,31,0,0},
    {8,4,2,1,2,4,8},{14,17,1,2,4,0,4},{14,17,1,13,21,21,14},{14,17,17,17,31,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
    {28,18,17,17,17,18,28},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},
    {17,17,25,21,19,17,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},
    {17,17,10,4,10,17,17},{17,17,17,10,4,4,4},{31,1,2,4,8,16,31},{14,8,8,8,8,8,14},{0,16,8,4,2,1,0},{14,2,2,2,2,2,14},
    {4,10,17,0,0,0,0},{0,0,0,0,0,0,31},{8,4,2,0,0,0,0},{0,0,14,1,15,17,15},{16,16,22,25,17,17,30},{0,0,14,16,16,17,14},
    {1,1,13,19,17,17,15},{0,0,14,17,31,16,14},{6,9,8,28,8,8,8},{0,15,17,17,15,1,14},{16,16,22,25,17,17,17},{4,0,12,4,4,4,14},
    {2,0,6,2,2,18,12},{16,16,18,20,24,20,18},{12,4,4,4,4,4,14},{0,0,26,21,21,17,17},{0,0,22,25,17,17,17},{0,0,14,17,17,17,14},
    {0,0,30,17,30,16,16},{0,0,13,19,15,1,1},{0,0,22,25,16,16,16},{0,0,14,16,14,1,30},{8,8,28,8,8,9,6},{0,0,17,17,17,19,13},
    {0,0,17,17,17,10,4},{0,0,17,17,21,21,10},{0,0,17,10,4,10,17},{0,0,17,17,15,1,14},{0,0,31,2,4,8,31},{2,4,4,8,4,4,2},
    {4,4,4,4,4,4,4},{8,4,4,2,4,4,8},{0,0,8,21,2,0,0},
};
static const uint8_t kMiniEAcute[7] = {2,4,14,17,31,16,14};
static const uint8_t kMiniEAcuteCap[7] = {4,31,16,30,16,16,31};      /* É (the title POKÉMON STADIUM TRILOGY before the game font is known) */
static const uint8_t kMiniDot[7] = {0,0,0,12,12,0,0};

static const uint8_t *mini_glyph(unsigned c)
{
    if (c >= 32 && c < 127) return kMini[c - 32];
    if (c == 0xE9) return kMiniEAcute;
    if (c == 0xC9) return kMiniEAcuteCap;
    if (c == 0xB7) return kMiniDot;
    return kMini['?' - 32];
}
/* The 5x7 glyphs are drawn about 62 % of the line height tall (the game font's capitals are about that), sampled
 * nearest-neighbour, so every size keeps the same proportions. Sizes in 1/16 pixel. */
static int mini_px16(int size)
{
    int p = text_height(size) * 16 * 62 / 100 / 7;
    return p < 24 ? 16 : (p & ~7);          /* small: exactly 1:1 (no skipped rows); larger: half-pixel steps */
}
static int mini_advance(int size) { return (6 * mini_px16(size) + 8) / 16; }

/* ---- text -------------------------------------------------------------------------------------------------------- */
int text_height(int size) { return size >= 0 && size < FONT_SIZES ? kCell[size].h : 16; }

static int game_slot(unsigned c)
{
    int slot = 0;
    if (c >= 0xA0 && c < 0x100) slot = sGlyphTable[0x60 + c - 0xA0];
    else if (c >= 0x20 && c < 0x80) slot = sGlyphTable[c - 0x20];
    return slot < GLYPH_SLOTS ? slot : 0;
}

int text_width(int size, const char *s)
{
    int x = 0, widest = 0;
    unsigned code;
    while (*s) {
        s = next_code(s, &code);
        code = latin1(code);
        if (code == '\n') { if (x > widest) widest = x; x = 0; continue; }
        if (sGameFont) x += sFont[size][game_slot(code == '_' ? 'n' : code)] - (size >= FONT_16 ? 2 : 1);
        else x += mini_advance(size);
    }
    return x > widest ? x : widest;
}

static void mini_char(Canvas *cv, int size, int x, int y, unsigned code, uint32_t rgb, int shadow)
{
    const uint8_t *g = mini_glyph(code);
    int p = mini_px16(size), gw = (5 * p + 8) / 16, gh = (7 * p + 8) / 16, top = y + (text_height(size) - gh) / 2, i, j;
    for (j = 0; j < gh; j++)
        for (i = 0; i < gw; i++) {
            int r = j * 16 / p, c = i * 16 / p;
            if (r > 6 || c > 4 || !(g[r] & (16 >> c))) continue;
            if (shadow) cv_blend(cv, x + i + 1, top + j + 1, 0x000000, 150);
            cv_blend(cv, x + i, top + j, rgb, 255);
        }
}

void text_draw(Canvas *cv, int size, int x, int y, const char *s, uint32_t rgb, int shadow)
{
    int x0 = x;
    unsigned code;
    if (size < 0 || size >= FONT_SIZES) size = FONT_16;
    while (*s) {
        s = next_code(s, &code);
        code = latin1(code);
        if (code == '\n') { x = x0; y += text_height(size) + 2; continue; }
        if (!sGameFont) { mini_char(cv, size, x, y, code, rgb, shadow); x += mini_advance(size); continue; }
        if (code == '_') {
            /* the game's font has no underscore (its slot is blank): drawn as a line on the baseline, as wide as an "n" */
            int adv = sFont[size][game_slot('n')] - (size >= FONT_16 ? 2 : 1), t = size >= FONT_16 ? 2 : 1, by = y + kCell[size].h * 4 / 5;
            if (shadow) cv_fill(cv, x + 1, by + 1, adv, t, 0x000000, 128);
            cv_fill(cv, x, by, adv, t, rgb, 255);
            x += adv;
            continue;
        }
        {
            int slot = game_slot(code), w = kCell[size].w, h = kCell[size].h, adv = sFont[size][slot], gx, gy;
            const uint8_t *bm = sFont[size] + FONT_HEADER + (size_t)slot * w * h;
            for (gy = 0; gy < h; gy++)
                for (gx = 0; gx < adv && gx < w; gx++) {
                    unsigned v = bm[gy * w + gx], inten = v >> 4, alpha = v & 15;
                    if (!alpha) continue;
                    if (shadow) cv_blend(cv, x + gx + 1, y + gy + 1, 0x000000, (int)(alpha * 17 / 2));
                    cv_blend(cv, x + gx, y + gy,
                             ((rgb >> 16 & 255) * inten / 15) << 16 | ((rgb >> 8 & 255) * inten / 15) << 8 | ((rgb & 255) * inten / 15),
                             (int)(alpha * 17));
                }
            x += adv - (size >= FONT_16 ? 2 : 1);
        }
    }
}

void text_center(Canvas *cv, int size, int cx, int y, const char *s, uint32_t rgb, int shadow)
{
    text_draw(cv, size, cx - text_width(size, s) / 2, y, s, rgb, shadow);
}

/* ---- wallpaper --------------------------------------------------------------------------------------------------- */
void skin_background(Canvas *cv, int scroll)
{
    static const int prim[3] = {120, 100, 40}, env[3] = {180, 180, 100};
    int x, y, c;
    for (y = 0; y < cv->h; y++) {
        uint8_t *p = cv->rgb + (size_t)y * cv->w * 3;
        for (x = 0; x < cv->w; x++, p += 3) {
            int t;
            unsigned tx = (unsigned)(x + scroll) & 127, ty = (unsigned)(y + scroll / 2) & 63;
            if (sGameTile) t = sTile[ty * 128 + tx];
            else {
                /* plain stand-in: soft diagonal bands in the same two colours */
                int d = (int)((tx + ty * 2) & 63);
                t = d < 32 ? d * 4 : (63 - d) * 4;
                t = 60 + t / 2;
            }
            for (c = 0; c < 3; c++) p[c] = (uint8_t)(prim[c] + (env[c] - prim[c]) * t / 255);
        }
    }
}
