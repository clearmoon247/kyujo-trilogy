/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * titlecard.c - each game's title screen picture, read from the player's own file, for the label of its Game Pak.
 *
 * Where they are (all in .z64 byte order, in the one dump each game supports; every read is checked for its magic):
 *   Pokemon Stadium (USA)    The title screen (decomp src/fragments/title_screen, Title_LoadAssets) draws file 0 of the
 *                            archive `backgrounds` (ROM 0x3CB130; Rev 1 0x3CB1D0, Rev 2 0x3CB6D0) full screen. The file is a "PRESJPEG" asset: a 16-byte
 *                            header (header size at +8, decoded size at +12) and a plain baseline JPEG, 320x240.
 *   Pokemon Stadium (Japan)  The same kind of picture, one PRESJPEG at ROM 0x2E2B90 (it carries its own logo).
 *   Pokemon Stadium 2 (USA)  The backdrop is file 0 of the archive at ROM 0x1E70000 (a PRESJPEG without the logo). The
 *                            logo is drawn over it: a PERS-SZP asset at ROM 0x1C50370 that decompresses to a 16-byte
 *                            header (width 0x178 at +8, height 0xC6 at +10) and 376x198 RGBA5551 texels. On the title
 *                            screen it sits at (126, 24) of the 640x480 picture (measured on a captured frame; every
 *                            logo texel matches the frame exactly there).
 * The JPEG data is decoded with stb_image (public domain).
 */
#include <stdlib.h>
#include <string.h>

#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"

#include "trilogy.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* A PRESJPEG asset at `offset`, at most `max` bytes, decoded to RGBA. */
static int load_presjpeg(RomFile *r, uint32_t offset, uint32_t max, Image *out)
{
    uint8_t head[16], *buf;
    uint32_t hsize;
    int w, h, comp;
    unsigned char *px;
    if (!rom_read(r, offset, head, 16) || memcmp(head, "PRESJPEG", 8) != 0) return 0;
    hsize = be32(head + 8);
    if (hsize < 16 || hsize > 256) return 0;
    if (offset + max > r->size) max = r->size - offset;
    buf = (uint8_t *)malloc(max);
    if (!buf || !rom_read(r, offset, buf, max)) { free(buf); return 0; }
    px = stbi_load_from_memory(buf + hsize, (int)(max - hsize), &w, &h, &comp, 4);
    free(buf);
    if (!px) return 0;
    out->w = w; out->h = h; out->rgba = px;    /* stb_image allocates with malloc */
    return 1;
}

/* The first file of a BinArchive (16-byte header, then 16 bytes per file: offset from the archive, size). */
static int archive_file(RomFile *r, uint32_t archive, uint32_t index, uint32_t *offset, uint32_t *size)
{
    uint8_t head[16], ent[16];
    if (!rom_read(r, archive, head, 16) || be32(head + 12) <= index || be32(head + 12) > 4096) return 0;
    if (!rom_read(r, archive + 16 + 16 * index, ent, 16)) return 0;
    *offset = archive + be32(ent);
    *size = be32(ent + 4);
    return *size > 0 && *offset + *size <= r->size;
}

static int stadium2_card(RomFile *r, Image *out)
{
    Image back = {0, 0, NULL};
    uint32_t off, size, logo_size;
    uint8_t *logo;
    int lw, lh, x, y;
    if (!archive_file(r, 0x1E70000u, 0, &off, &size) || !load_presjpeg(r, off, size, &back)) return 0;
    /* the picture is shown 640x480 on the console: double the backdrop, then lay the logo over it texel for texel */
    out->w = 640; out->h = 480;
    out->rgba = (uint8_t *)malloc(640 * 480 * 4);
    if (!out->rgba) { image_free(&back); return 0; }
    {
        Canvas cv;
        uint8_t *rgb = (uint8_t *)calloc(640 * 480, 3);
        if (!rgb) { image_free(&back); image_free(out); return 0; }
        cv.rgb = rgb; cv.w = 640; cv.h = 480;
        cv_image(&cv, &back, 0, 0, 640, 480, 255);
        for (y = 0; y < 640 * 480; y++) {
            out->rgba[y * 4] = rgb[y * 3]; out->rgba[y * 4 + 1] = rgb[y * 3 + 1]; out->rgba[y * 4 + 2] = rgb[y * 3 + 2];
            out->rgba[y * 4 + 3] = 255;
        }
        free(rgb);
    }
    image_free(&back);
    logo = rom_pers_szp(r, 0x1C50370u, 0x40000u, &logo_size);
    if (!logo) return 1;                             /* the backdrop alone is still the right picture */
    lw = logo[8] << 8 | logo[9]; lh = logo[10] << 8 | logo[11];
    if (lw > 0 && lh > 0 && lw <= 640 && lh <= 480 && (uint32_t)(16 + lw * lh * 2) <= logo_size) {
        for (y = 0; y < lh; y++)
            for (x = 0; x < lw; x++) {
                const uint8_t *t = logo + 16 + (size_t)(y * lw + x) * 2;
                unsigned v = (unsigned)t[0] << 8 | t[1];
                int dx = 126 + x, dy = 24 + y;
                uint8_t *d;
                if (!(v & 1) || dx >= 640 || dy >= 480) continue;
                d = out->rgba + ((size_t)dy * 640 + dx) * 4;
                d[0] = (uint8_t)((v >> 11 & 31) * 255 / 31);
                d[1] = (uint8_t)((v >> 6 & 31) * 255 / 31);
                d[2] = (uint8_t)((v >> 1 & 31) * 255 / 31);
            }
    }
    free(logo);
    return 1;
}

int titlecard_load(int game, const char *rom_path, Image *out)
{
    RomFile r;
    int ok = 0;
    uint32_t off, size;
    memset(out, 0, sizeof *out);
    if (!rom_path || !rom_path[0] || !rom_open(&r, rom_path)) return 0;
    switch (game) {
    case GAME_KYUJO:
    {   /* the `backgrounds` archive of the first release, Rev 1, Rev 2 (decomp yamls/us*, see skin.c) */
        static const uint32_t kBackgrounds[3] = { 0x3CB130u, 0x3CB1D0u, 0x3CB6D0u };
        ok = archive_file(&r, kBackgrounds[rom_stadium_revision(&r)], 0, &off, &size) && load_presjpeg(&r, off, size, out);
    }
        break;
    case GAME_KYUJO0:
        ok = load_presjpeg(&r, 0x2E2B90u, 0x20000u, out);
        break;
    case GAME_KYUJO2:
        ok = stadium2_card(&r, out);
        break;
    }
    rom_close(&r);
    return ok;
}
