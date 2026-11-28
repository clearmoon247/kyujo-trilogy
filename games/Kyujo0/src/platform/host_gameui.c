/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_gameui.c - the game's own letters and the Game Pak Check page's background, read from the player's ROM, for the menus.
 *
 * The menus (host_menu.c) should look like the game: the same font, and the background of the game's Game Pak Check page (the page with the
 * pak icons and the party list; tiled "the game" logo in olive and gold). Nothing of that is stored in this program: both are read from
 * the ROM that is loaded anyway, the first time the menu needs them.
 *
 * Both live inside Yay0 compressed ROM assets ("PERS-SZP": a header whose first fields are the header size at +8 and the decompressed
 * size at +0x10, then the Yay0 data at +header size; decompressed with the game's own Yay0_Decompress).
 *
 *   Font       ROM archive `fonts` (rom.yaml 0x3BA190). Six files, one per letter size, each such an asset.
 *              Decompressed, a file is   0x00..0x8F  the advance width of each of the 144 glyph slots (one byte each)
 *                                        0x90..      the glyph bitmaps: slot n at 0x90 + n*W*H, W*H bytes, 8-bit "IA": high nibble = intensity,
 *                                                    low nibble = alpha.
 *              (src/graphics_textures.c: Font_LoadSet, Font_DrawChar.) The sizes (W x H) of the six files are those of Font_LoadSizes:
 *              10 high, 12, 16, 20, 24 and 32 (the first two only 16 wide, then 16, 24, 24, 32).
 *              Which slot a character code uses is the game's own table, reached through the game's function Font_MapGlyphCode.
 *              Drawing follows Font_DrawChar: a glyph is shown `advance` pixels wide (not its whole cell), and the next one starts
 *              advance-2 pixels further (sizes 16 and up), so that the outlines of neighbours overlap.
 *   Background The Game Pak Check page (src/fragments/transfer_pak_check, PakUi_DrawMenuBackdrop) fills the whole 640x480 picture with one
 *              128x64 texture, 4-bit intensity ("I4", 2 pixels per byte, high nibble first), repeated, with the colour combiner
 *                 colour = (ENV - PRIM) * texel + PRIM,   PRIM = (120,100,40), ENV = (180,180,100)
 *              (gDPSetCombineLERP(ENVIRONMENT, PRIMITIVE, TEXEL0, PRIMITIVE, ...), gDPSetPrimColor 120,100,40, gDPSetEnvColor 180,180,100).
 *              The texture is at offset 0xF780 of the asset `menu_select_ui` (ROM 0x4EB0C0, the game's segment 3: D_300F780).
 *              A 4-bit intensity i is the 8-bit value i*17, as the RDP expands it.
 * HOST-side file. The two game-side functions it calls (Yay0_Decompress, Font_MapGlyphCode) are pure functions of their arguments.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "host_ui.h"

/* Game-side (compiled through the big-endian rewrite, see tests/native/yay0): called with plain byte buffers. */
extern void Yay0_Decompress(void *src, void *dst);
extern int Font_GetGlyphIndex(unsigned short code);          /* the game's own mapping from ASCII / JIS codes to glyph slots (model_renderer.c) */

#define FONTS_ROM_START 0x2B2C80u            /* Kyujo0: the archive Font_Init opens (D_002B2C80 .. D_002E0BE0), six files, one per size */
#define FONTS_ROM_END   0x2E0BE0u
#define MENU_SELECT_ROM_START 0x4EB0C0u        /* menu_select_ui */
#define MENU_SELECT_ROM_END   0x5046B0u
#define BG_TEXTURE_OFFSET     0xF780u          /* D_300F780 */

#define GLYPH_SLOTS 257                    /* Kyujo0: 256 glyphs and one more bitmap; no advance table in the file (the game draws every glyph in a fixed cell) */
#define HEADER_BYTES 0u

static const struct { int w, h; } kSets[HUI_SIZES] = { {16, 10}, {16, 12}, {16, 16}, {24, 20}, {24, 24}, {32, 32} };

typedef struct Font {
    unsigned char *file;                   /* the decompressed file, or NULL if it could not be read */
    unsigned size;
} Font;

static Font sFont[HUI_SIZES];
static int sFontTried;
static unsigned char *sBg;                 /* 640 x 480 x 3 */
static int sBgTried;

static unsigned be32(const unsigned char *p) { return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }
static unsigned be16(const unsigned char *p) { return ((unsigned)p[0] << 8) | p[1]; }

/* ---- drawing on a canvas ----------------------------------------------------------------------------------------------------------- */

void host_canvas_blend(HostCanvas *cv, int x, int y, unsigned rgb, unsigned alpha)
{
    unsigned fx = cv->fx ? cv->fx : 65536u, fy = cv->fy ? cv->fy : 65536u;
    long px0, px1, py0, py1, px, py;
    unsigned inv;
    if (x < 0 || y < 0 || alpha == 0) return;
    if (alpha > 255) alpha = 255;
    inv = 255 - alpha;
    px0 = (long)(((unsigned long long)x * fx) >> 16);
    px1 = (long)(((unsigned long long)(x + 1) * fx) >> 16);
    py0 = (long)(((unsigned long long)y * fy) >> 16);
    py1 = (long)(((unsigned long long)(y + 1) * fy) >> 16);
    if (px1 <= px0) px1 = px0 + 1;                                 /* a shrunk picture still shows every drawing pixel, once or overlapped */
    if (py1 <= py0) py1 = py0 + 1;
    for (py = py0; py < py1 && py < cv->h; py++) {
        for (px = px0; px < px1 && px < cv->w; px++) {
            unsigned char *p = cv->rgb + ((size_t)py * (size_t)cv->w + (size_t)px) * 3u;
            p[0] = (unsigned char)((p[0] * inv + (rgb >> 16 & 255) * alpha + 127) / 255);
            p[1] = (unsigned char)((p[1] * inv + (rgb >> 8 & 255) * alpha + 127) / 255);
            p[2] = (unsigned char)((p[2] * inv + (rgb & 255) * alpha + 127) / 255);
        }
    }
}

void host_canvas_fill(HostCanvas *cv, int x, int y, int w, int h, unsigned rgb, unsigned alpha)
{
    int i, j;
    for (j = 0; j < h; j++) for (i = 0; i < w; i++) host_canvas_blend(cv, x + i, y + j, rgb, alpha);
}

/* ---- font ------------------------------------------------------------------------------------------------------------------------- */

/* Decompresses the "PERS-SZP" asset at ROM offset `start` (at most `max_size` bytes long). Returns a new buffer (caller frees) and its size, or NULL. */
static unsigned char *load_pers(unsigned start, unsigned max_size, unsigned min_out, unsigned *out_size)
{
    const unsigned char *rom = host_rom_data(), *p;
    unsigned header, out;
    unsigned char *src, *dst;
    if (!rom || start + 0x20 > host_rom_size() || start + max_size > host_rom_size()) return NULL;
    p = rom + start;
    if (memcmp(p, "PERS-SZP", 8) != 0) return NULL;
    header = be32(p + 8);                                          /* PERSSZP: header size, decompressed sizes (+0xC, +0x10) */
    out = be32(p + 0x10);
    if (header >= max_size || out < min_out || out > (1u << 20)) return NULL;
    if (be32(p + 0x14) != 0) return NULL;                          /* the game patches pointers into some assets; these have none, so this is not what we expect */
    if (memcmp(p + header, "Yay0", 4) != 0) return NULL;
    src = (unsigned char *)malloc(max_size - header);              /* a private copy: the decompressor reads 32-bit words */
    dst = (unsigned char *)malloc(out);
    if (!src || !dst) { free(src); free(dst); return NULL; }
    memcpy(src, p + header, max_size - header);
    Yay0_Decompress(src, dst);
    free(src);
    *out_size = out;
    return dst;
}

static void load_fonts(void)
{
    const unsigned char *rom = host_rom_data();
    const unsigned char *ar;
    unsigned n, i;
    if (sFontTried) return;
    sFontTried = 1;
    if (!rom || host_rom_size() < FONTS_ROM_END) return;
    ar = rom + FONTS_ROM_START;                                    /* BinArchive: 16-byte header (file count at +12), then 16 bytes per file */
    n = be32(ar + 12);
    if (n < HUI_SIZES) return;
    for (i = 0; i < HUI_SIZES; i++) {
        unsigned off = be32(ar + 16 + 16 * i), size = be32(ar + 20 + 16 * i);
        if (off + size > FONTS_ROM_END - FONTS_ROM_START) continue;
        sFont[i].file = load_pers(FONTS_ROM_START + off, size, HEADER_BYTES + (unsigned)(GLYPH_SLOTS * kSets[i].w * kSets[i].h), &sFont[i].size);
    }
}

int host_gameui_font_ok(int size)
{
    load_fonts();
    return size >= 0 && size < HUI_SIZES && sFont[size].file != NULL;
}

int host_text_height(int size) { return size >= 0 && size < HUI_SIZES ? kSets[size].h : 0; }

/* The game's font is the Japanese one: its ASCII codes hold other signs where ASCII has punctuation. The menu shows file names and paths, so these are
 * measured on the game's font (an ASCII test page): [ ] are the corner brackets, \ and @ are the female sign, $ the male sign, ^ an arrow, # _ ` | < > are
 * empty or odd. They are shown as the nearest sign that the font does have (the path separator \ as /); the underscore is drawn as a line below. */
static unsigned char shown(unsigned char c)
{
    switch (c) {
    case '\\': return '/';
    case '[': case '{': case '<': return '(';
    case ']': case '}': case '>': return ')';
    case '@': return '*';
    case '$': return 'S';
    case '#': return '+';
    case '^': return '-';
    case '`': return '\'';
    case '|': return 'I';
    case ';': return ',';
    default: return c;
    }
}

static int glyph_slot(unsigned char c)
{
    int slot = Font_GetGlyphIndex(shown(c));
    return slot >= 0 && slot < 256 ? slot : 0;
}

/* The game's font has no advance widths (every glyph sits centred in a fixed cell), but the Latin letters are drawn narrower than the cell. The host
 * menu is in Latin letters, so a glyph is cut to the columns that have ink, plus a gap; a space is a third of the cell. */
typedef struct { signed char first, last; } Ink;
static Ink ink_of(int size, unsigned char c)
{
    int w = kSets[size].w, h = kSets[size].h, slot, x, y;
    Ink k;
    const unsigned char *bm;
    static Ink cache[HUI_SIZES][256];
    static unsigned char have[HUI_SIZES][256];
    if (c == ' ') { k.first = 0; k.last = (signed char)(h / 3); return k; }
    if (c == '_') c = 'n';                                                        /* drawn as a line, as wide as an n (host_text_draw) */
    slot = glyph_slot(c);
    if (have[size][slot]) return cache[size][slot];
    bm = sFont[size].file + HEADER_BYTES + (unsigned)slot * (unsigned)w * (unsigned)h;
    k.first = (signed char)w; k.last = 0;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) if ((bm[y * w + x] & 15) >= 6) { if (x < k.first) k.first = (signed char)x; if (x + 1 > k.last) k.last = (signed char)(x + 1); }
    if (k.first >= k.last) { k.first = 0; k.last = (signed char)(w / 2); }
    cache[size][slot] = k; have[size][slot] = 1;
    return k;
}

static int advance(int size, unsigned char c)
{
    Ink k = ink_of(size, c);
    return k.last - k.first + 1;
}

int host_text_width(int size, const char *s)
{
    int x = 0, widest = 0;
    if (!host_gameui_font_ok(size)) return 0;
    for (; *s; s++) {
        if (*s == '\n') { if (x > widest) widest = x; x = 0; continue; }
        x += advance(size, (unsigned char)*s);
    }
    return x > widest ? x : widest;
}

void host_text_draw(HostCanvas *cv, int size, int x, int y, const char *s, unsigned rgb, int shadow)
{
    int x0 = x;
    if (!host_gameui_font_ok(size)) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        int adv, slot, gx, gy;
        Ink k0;
        const unsigned char *bm;
        if (c == '\n') { x = x0; y += kSets[size].h + 2; continue; }
        slot = glyph_slot(c);
        adv = advance(size, c);
        if (c == '_') {                                               /* the font's underscore is empty: a two-pixel line on the baseline */
            int lx, ly;
            for (ly = kSets[size].h - 3; ly < kSets[size].h - 1; ly++)
                for (lx = 0; lx < adv - 1; lx++) {
                    if (shadow) host_canvas_blend(cv, x + lx + 1, y + ly + 1, 0x000000u, 128);
                    host_canvas_blend(cv, x + lx, y + ly, rgb, 255);
                }
            x += adv;
            continue;
        }
        bm = sFont[size].file + HEADER_BYTES + (unsigned)slot * kSets[size].w * kSets[size].h;
        k0 = ink_of(size, c);
        for (gy = 0; gy < kSets[size].h; gy++) {
            for (gx = k0.first; gx < k0.last && gx < kSets[size].w; gx++) {
                unsigned v = bm[gy * kSets[size].w + gx], inten = v >> 4, alpha = v & 15;
                if (alpha == 0) continue;
                if (shadow) host_canvas_blend(cv, x + gx - k0.first + 1, y + gy + 1, 0x000000u, alpha * 17 / 2);       /* a soft dark edge, half as strong */
                host_canvas_blend(cv, x + gx - k0.first, y + gy, ((rgb >> 16 & 255) * inten / 15) << 16 | ((rgb >> 8 & 255) * inten / 15) << 8 | ((rgb & 255) * inten / 15), alpha * 17);
            }
        }
        x += adv;
    }
}

/* ---- background ---------------------------------------------------------------------------------------------------------------- */

const unsigned char *host_gameui_background(void)
{
    /* Kyujo0: the texture of the game's own Game Pak page is not located yet, so the wallpaper is generated: the olive and gold of that page as a
     * diagonal lattice (period 128 x 64, the size the window layer tiles). */
    static const int prim[3] = {120, 100, 40}, env[3] = {180, 180, 100};
    int x, y, c;
    if (sBgTried) return sBg;
    sBgTried = 1;
    sBg = (unsigned char *)malloc((size_t)HUI_W * HUI_H * 3);
    if (!sBg) return NULL;
    for (y = 0; y < HUI_H; y++) {
        for (x = 0; x < HUI_W; x++) {
            int u = (x & 127), v = (y & 63) * 2, d = ((u + v) & 127), t = d < 64 ? d : 127 - d;      /* 0..63 triangle wave */
            t = 40 + t * 3;                                                                          /* 40..229 */
            for (c = 0; c < 3; c++) sBg[((size_t)y * HUI_W + x) * 3 + c] = (unsigned char)(prim[c] + (env[c] - prim[c]) * t / 255);
        }
    }
    return sBg;
}
