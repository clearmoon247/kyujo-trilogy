/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * romfile.c - reading the player's N64 game files: byte order, SHA-1, Yay0 assets, and which game a file is.
 *
 * N64 files come in three byte orders, told apart by the first word: .z64 80 37 12 40 (the cartridge's own order),
 * .v64 37 80 40 12 (every 16-bit pair swapped) and .n64 40 12 37 80 (every 32-bit word reversed). Everything here reads
 * in .z64 order, whatever the file's order is, and the supported dumps are known by the SHA-1 of their .z64 form, the
 * same check the three games make themselves.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "trilogy.h"

/* Pokemon Stadium (USA) revisions: all three (first release, Rev 1, Rev 2) can be built into the same binary and chosen at runtime. */
static const struct { const char *sha1; int rev; int enabled; const char *name; } kKyujoRevs[3] = {
    { "ed7bef5a306f88c0a6e96b15e71fee2ef32058f3", 0,
#if defined(TRILOGY_WITH_KYUJO) || (!defined(TRILOGY_WITH_KYUJO) && !defined(TRILOGY_WITH_KYUJO_REV1) && !defined(TRILOGY_WITH_KYUJO_REV2))
      1,
#else
      0,
#endif
      "Pok\xC3\xA9mon Stadium (USA)" },
    { "488bb6d112427823d77fcecdd9297fd86875263d", 1,
#if defined(TRILOGY_WITH_KYUJO_REV1) || (!defined(TRILOGY_WITH_KYUJO) && !defined(TRILOGY_WITH_KYUJO_REV1) && !defined(TRILOGY_WITH_KYUJO_REV2))
      1,
#else
      0,
#endif
      "Pok\xC3\xA9mon Stadium (USA, Rev 1)" },
    { "0d3b1d740c6ee6da6923550bf24ad827262fd8c0", 2,
#if defined(TRILOGY_WITH_KYUJO_REV2) || (!defined(TRILOGY_WITH_KYUJO) && !defined(TRILOGY_WITH_KYUJO_REV1) && !defined(TRILOGY_WITH_KYUJO_REV2))
      1,
#else
      0,
#endif
      "Pok\xC3\xA9mon Stadium (USA, Rev 2)" },
};

#define KYUJO_SHA1 "ed7bef5a306f88c0a6e96b15e71fee2ef32058f3"
#define KYUJO_NEEDS "Pok\xC3\xA9mon Stadium (USA)"

const GameInfo kGames[GAME_COUNT] = {
    { "kyujo0", "Pok\xC3\xA9mon Stadium 0", "STADIUM 0", "Japan Exclusive - USA Release", "Pok\xC3\xA9mon Stadium (Japan)",
      "kyujo0", "kyujo0.cfg", "8bc8d2ff7df25b26bd0c353d2adfe83e4e3a7a87", 16u << 20 },
    { "kyujo",  "Pok\xC3\xA9mon Stadium",   "STADIUM",   "USA",                 KYUJO_NEEDS,
      "kyujo",  "kyujo.cfg",  KYUJO_SHA1, 32u << 20 },
    { "kyujo2", "Pok\xC3\xA9mon Stadium 2", "STADIUM 2", "USA",                 "Pok\xC3\xA9mon Stadium 2 (USA)",
      "Kyujo2", "Kyujo2.cfg", "d8343e69a7dc63b869cf6361d87cde64444281d3", 64u << 20 },
};

/* Dumps that are a version of one of the games but not the one its port is made from: named, so the message can say so. */
static const struct { const char *sha1; int game; const char *name; } kOther[] = {
    { "ed7bef5a306f88c0a6e96b15e71fee2ef32058f3", GAME_KYUJO,  "Pok\xC3\xA9mon Stadium (USA), first release" },    /* (the built release matches first) */
    { "488bb6d112427823d77fcecdd9297fd86875263d", GAME_KYUJO,  "Pok\xC3\xA9mon Stadium (USA) Rev 1" },
    { "0d3b1d740c6ee6da6923550bf24ad827262fd8c0", GAME_KYUJO,  "Pok\xC3\xA9mon Stadium (USA) Rev 2" },
    { "05682e60b13479ca1c54656e5a5b1ee6d099c1a4", GAME_KYUJO2, "Pok\xC3\xA9mon Stadium Kin Gin (Japan)" },
};

/* ---- SHA-1 (FIPS 180-4) ----------------------------------------------------------------------------------------- */
typedef struct Sha1 { uint32_t h[5]; uint64_t len; uint8_t buf[64]; unsigned fill; } Sha1;
#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
static void sha1_block(Sha1 *s, const uint8_t *p)
{
    uint32_t w[80], a, b, c, d, e, t;
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4];
    for (i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(Sha1 *s)
{
    static const uint32_t h0[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    memcpy(s->h, h0, sizeof h0); s->len = 0; s->fill = 0;
}
static void sha1_update(Sha1 *s, const uint8_t *p, size_t n)
{
    s->len += n;
    if (s->fill) {
        while (n && s->fill < 64) { s->buf[s->fill++] = *p++; n--; }
        if (s->fill == 64) { sha1_block(s, s->buf); s->fill = 0; }
    }
    while (n >= 64) { sha1_block(s, p); p += 64; n -= 64; }
    if (n) { memcpy(s->buf, p, n); s->fill = (unsigned)n; }      /* here fill is 0 and n < 64 */
}
static void sha1_final(Sha1 *s, char hex[41])
{
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, zero = 0, lenb[8];
    int i;
    sha1_update(s, &pad, 1);
    while (s->fill != 56) sha1_update(s, &zero, 1);
    for (i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_update(s, lenb, 8);
    for (i = 0; i < 20; i++) {
        unsigned b = (unsigned)(s->h[i / 4] >> (24 - 8 * (i % 4)) & 255);
        hex[i * 2] = "0123456789abcdef"[b >> 4];
        hex[i * 2 + 1] = "0123456789abcdef"[b & 15];
    }
    hex[40] = 0;
}
void sha1_buffer(const void *data, size_t n, char hex[41])
{
    Sha1 s; sha1_init(&s); sha1_update(&s, (const uint8_t *)data, n); sha1_final(&s, hex);
}

/* ---- byte order ------------------------------------------------------------------------------------------------- */
static void to_z64(uint8_t *p, size_t n, int swap)
{
    size_t i;
    if (swap == 1) for (i = 0; i + 1 < n; i += 2) { uint8_t t = p[i]; p[i] = p[i + 1]; p[i + 1] = t; }
    else if (swap == 2) for (i = 0; i + 3 < n; i += 4) { uint8_t t = p[i]; p[i] = p[i + 3]; p[i + 3] = t; t = p[i + 1]; p[i + 1] = p[i + 2]; p[i + 2] = t; }
}

int rom_open(RomFile *r, const char *path)
{
    uint8_t m[4];
    long sz;
    memset(r, 0, sizeof *r);
    r->f = fopen(path, "rb");
    if (!r->f) return 0;
    if (fread(m, 1, 4, r->f) != 4 || fseek(r->f, 0, SEEK_END) != 0 || (sz = ftell(r->f)) <= 0) { rom_close(r); return 0; }
    r->size = (uint32_t)sz;
    if (m[0] == 0x80 && m[1] == 0x37) r->swap = 0;
    else if (m[0] == 0x37 && m[1] == 0x80) r->swap = 1;
    else if (m[0] == 0x40 && m[1] == 0x12) r->swap = 2;
    else { rom_close(r); return 0; }
    return 1;
}

int rom_read(RomFile *r, uint32_t offset, void *out, uint32_t n)
{
    /* Reads whole words around the range, so the byte swapping lines up with the file's own words. */
    uint32_t a = offset & ~3u, e = (offset + n + 3) & ~3u;
    uint8_t *tmp;
    if (!r->f || e > r->size || offset + n < offset) return 0;
    tmp = (uint8_t *)malloc(e - a);
    if (!tmp) return 0;
    if (fseek(r->f, (long)a, SEEK_SET) != 0 || fread(tmp, 1, e - a, r->f) != e - a) { free(tmp); return 0; }
    to_z64(tmp, e - a, r->swap);
    memcpy(out, tmp + (offset - a), n);
    free(tmp);
    return 1;
}

void rom_close(RomFile *r)
{
    if (r->f) fclose(r->f);
    r->f = NULL;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* Yay0: a bit stream of "copy one byte" / "copy from earlier output" commands (the games' own Yay0_Decompress). */
static int yay0(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t out)
{
    uint32_t links, lits, pos = 16, done = 0, mask = 0;
    int bits = 0;
    if (n < 16 || memcmp(src, "Yay0", 4) != 0) return 0;
    links = be32(src + 8); lits = be32(src + 12);
    while (done < out) {
        if (!bits) { if (pos + 4 > n) return 0; mask = be32(src + pos); pos += 4; bits = 32; }
        if (mask & 0x80000000u) {
            if (lits >= n) return 0;
            dst[done++] = src[lits++];
        } else {
            uint32_t pair, count, dist, k;
            if (links + 2 > n) return 0;
            pair = (uint32_t)src[links] << 8 | src[links + 1]; links += 2;
            count = pair >> 12;
            if (!count) { if (lits >= n) return 0; count = src[lits++] + 16u; }
            dist = (pair & 0xFFFu) + 1;
            if (dist > done) return 0;
            for (k = 0; k < count + 2 && done < out; k++, done++) dst[done] = dst[done - dist];
        }
        mask <<= 1; bits--;
    }
    return 1;
}

uint8_t *rom_pers_szp(RomFile *r, uint32_t offset, uint32_t max_in, uint32_t *out_size)
{
    uint8_t head[0x18], *src, *dst;
    uint32_t hsize, out;
    if (!rom_read(r, offset, head, sizeof head) || memcmp(head, "PERS-SZP", 8) != 0) return NULL;
    hsize = be32(head + 8); out = be32(head + 0x10);
    if (hsize >= max_in || out == 0 || out > (8u << 20)) return NULL;
    if (offset + max_in > r->size) max_in = r->size - offset;
    src = (uint8_t *)malloc(max_in - hsize);
    dst = (uint8_t *)malloc(out);
    if (!src || !dst || !rom_read(r, offset + hsize, src, max_in - hsize) || !yay0(src, max_in - hsize, dst, out)) {
        free(src); free(dst); return NULL;
    }
    free(src);
    *out_size = out;
    return dst;
}

/* Which release a Pokemon Stadium (USA) file is: the header's version byte (0x3F) is 0, 1 or 2. */
int rom_stadium_revision(RomFile *r)
{
    uint8_t v = 0;
    if (!rom_read(r, 0x3F, &v, 1) || v > 2) v = 0;
    return v;
}

int rom_kyujo_revision(const char *path)
{
    RomFile r;
    int rev;
    if (!path || !path[0] || !rom_open(&r, path)) return 0;
    rev = rom_stadium_revision(&r);
    rom_close(&r);
    return rev;
}

/* ---- which game a file is ---------------------------------------------------------------------------------------- */
int rom_name_plausible(const char *name)
{
    size_t n = strlen(name);
    char e[5];
    int i;
    if (n < 5) return 0;
    for (i = 0; i < 4; i++) e[i] = (char)tolower((unsigned char)name[n - 4 + i]);
    e[4] = 0;
    return strcmp(e, ".z64") == 0 || strcmp(e, ".n64") == 0 || strcmp(e, ".v64") == 0;
}

RomIdent rom_identify(const char *path)
{
    RomIdent id = { ROM_NOT_N64, -1, NULL };
    RomFile r;
    uint8_t *buf;
    char hex[41];
    Sha1 s;
    uint32_t off;
    int i;
    if (!rom_open(&r, path)) return id;
    id.kind = ROM_UNKNOWN;
    /* Only the three sizes the games come in are read at all: a big file of another size is not hashed for nothing. */
    if (r.size != (16u << 20) && r.size != (32u << 20) && r.size != (64u << 20)) { rom_close(&r); return id; }
    /* Only the Stadium games are hashed: the header's game code (0x3B, four letters) says which game a file is, so the other N64 games in
     * the player's folders are passed over at once (a folder of other ports' game files took 17 seconds to look through at the first start).
     * Pokemon Stadium (USA, every revision) NPOE, Pokemon Stadium (Japan) CPSJ, Pokemon Stadium 2 (USA) NP3E, Kin Gin (Japan) NP3J. */
    {
        uint8_t hdr[64];
        static const char *const kCodes[] = { "NPOE", "CPSJ", "NP3E", "NP3J" };
        int k, known = 0;
        if (!rom_read(&r, 0, hdr, sizeof hdr)) { rom_close(&r); return id; }
        for (k = 0; k < (int)(sizeof kCodes / sizeof kCodes[0]); k++) if (memcmp(hdr + 0x3B, kCodes[k], 4) == 0) known = 1;
        if (!known) { rom_close(&r); return id; }
    }
    /* hashed 1 MiB at a time (in .z64 order), so that a 64 MiB file does not need 64 MiB of memory (the Switch, phones) */
    buf = (uint8_t *)malloc(1u << 20);
    if (!buf) { rom_close(&r); return id; }
    sha1_init(&s);
    for (off = 0; off < r.size; off += 1u << 20) {
        if (!rom_read(&r, off, buf, 1u << 20)) { free(buf); rom_close(&r); return id; }
        sha1_update(&s, buf, 1u << 20);
    }
    free(buf);
    rom_close(&r);
    sha1_final(&s, hex);
    for (i = 0; i < 3; i++) {
        if (strcmp(hex, kKyujoRevs[i].sha1) == 0) {
            id.game = GAME_KYUJO;
            id.name = kKyujoRevs[i].name;
            id.kind = kKyujoRevs[i].enabled ? ROM_SUPPORTED : ROM_OTHER_VERSION;
            return id;
        }
    }
    for (i = 0; i < GAME_COUNT; i++)
        if (i != GAME_KYUJO && strcmp(hex, kGames[i].sha1) == 0) { id.kind = ROM_SUPPORTED; id.game = i; id.name = kGames[i].needs; return id; }
    for (i = 0; i < (int)(sizeof kOther / sizeof kOther[0]); i++)
        if (strcmp(hex, kOther[i].sha1) == 0) { id.kind = ROM_OTHER_VERSION; id.game = kOther[i].game; id.name = kOther[i].name; return id; }
    return id;
}

/* ---- Game Boy cartridges ---------------------------------------------------------------------------------------- */
int gb_name_plausible(const char *name)
{
    size_t n = strlen(name);
    return (n > 3 && (name[n - 3] == '.') && tolower((unsigned char)name[n - 2]) == 'g' && tolower((unsigned char)name[n - 1]) == 'b')
        || (n > 4 && name[n - 4] == '.' && tolower((unsigned char)name[n - 3]) == 'g' && tolower((unsigned char)name[n - 2]) == 'b'
            && tolower((unsigned char)name[n - 1]) == 'c');
}

const char *gb_cart_name(const char *path, int *gen1)
{
    /* the title in the cartridge header, 0x134..0x143 (the same field the games check) */
    static const struct { const char *title; const char *name; int gen1; } kCarts[] = {
        { "POKEMON RED", "Pok\xC3\xA9mon Red", 1 },       { "POKEMON BLUE", "Pok\xC3\xA9mon Blue", 1 },
        { "POKEMON YELLOW", "Pok\xC3\xA9mon Yellow", 1 }, { "POKEMON GREEN", "Pok\xC3\xA9mon Green", 1 },
        { "POKEMON_GLD", "Pok\xC3\xA9mon Gold", 0 },      { "POKEMON_SLV", "Pok\xC3\xA9mon Silver", 0 },
        { "PM_CRYSTAL", "Pok\xC3\xA9mon Crystal", 0 },
    };
    char t[17] = {0};
    FILE *f = fopen(path, "rb");
    size_t i;
    if (gen1) *gen1 = 0;
    if (!f) return NULL;
    if (fseek(f, 0x134, SEEK_SET) != 0 || fread(t, 1, 16, f) != 16) { fclose(f); return NULL; }
    fclose(f);
    for (i = 0; i < sizeof kCarts / sizeof kCarts[0]; i++) {
        size_t n = strlen(kCarts[i].title);
        /* the first-generation titles are padded with zeros; Gold, Silver and Crystal carry a game code after theirs */
        if (strncmp(t, kCarts[i].title, n) == 0 && (!kCarts[i].gen1 || t[n] == 0)) {
            if (gen1) *gen1 = kCarts[i].gen1;
            return kCarts[i].name;
        }
    }
    return NULL;
}

void image_free(Image *im)
{
    free(im->rgba);
    im->rgba = NULL;
    im->w = im->h = 0;
}
