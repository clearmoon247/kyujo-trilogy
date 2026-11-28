/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_loc.c - the English text of the Japanese original (setting language=en).
 *
 * The game has no translation mechanism. Everything it writes goes through Font_Printf / Font_PrintfToDisplayList (port patch 0016): a format string
 * plus arguments, formatted by _Printf into a buffer. Those two functions call HostLocFormat with the format string, and the callback that _Printf uses
 * to copy each piece calls HostLocChunk, so a name or a Pokedex entry passed as "%s" is replaced as a whole string too. Both look the bytes up by their
 * MD5 in the table kyujo0-en.loc (next to the program; KYUJO_LOC names another file). A string without an entry is left as it is.
 *
 * The table is a text file (CSV, UTF-8) made by the translation tool (loctool.py) from the human, official and machine translation lists:
 *     id,md5,addr,src,basis,en
 * `src` is human, nintendo or ai: the program knows which strings are still machine translations. Settings (kyujo0.cfg):
 *     language=en|ja   loc_mark=1   puts "[AI]" in front of every machine-translated string, so it can be found on screen
 *     loc_log=1        writes every string used for the first time to the log: its source, its id
 * The table is assets/kyujo0-en.loc in the repository. The build scripts and the Windows setup carry it inside the program (--bundle-loc); a file of that name
 * next to the program is used instead when there is one (so a player can correct or extend it). The program's own code contains no game text.
 *
 * Also here: the proportional width of Latin letters. The game's font has no advance table, every glyph advances a whole cell (the Japanese
 * layout). While the table is on, a Latin glyph is drawn shifted left by its empty left margin and advances by its ink width (HostLocGlyph).
 * HOST-side file (C library only).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "platform.h"
#include "host_ui.h"

/* ---- MD5 (RFC 1321) ------------------------------------------------------------------------------------------------------------------ */
static unsigned rol(unsigned x, int c) { return (x << c) | (x >> (32 - c)); }
static void md5_block(unsigned st[4], const unsigned char *p)
{
    static const unsigned char S[64] = { 7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
                                         4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21 };
    static unsigned K[64];
    static int init;
    unsigned w[16], a = st[0], b = st[1], c = st[2], d = st[3];
    int i;
    if (!init) {
        static const unsigned T[64] = {
            0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
            0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
            0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
            0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391 };
        memcpy(K, T, sizeof K);
        init = 1;
    }
    for (i = 0; i < 16; i++) w[i] = (unsigned)p[i * 4] | (unsigned)p[i * 4 + 1] << 8 | (unsigned)p[i * 4 + 2] << 16 | (unsigned)p[i * 4 + 3] << 24;
    for (i = 0; i < 64; i++) {
        unsigned f, g, t;
        if (i < 16) { f = (b & c) | (~b & d); g = (unsigned)i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (unsigned)(5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (unsigned)(3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (unsigned)(7 * i) & 15; }
        t = d; d = c; c = b;
        b = b + rol(a + f + K[i] + w[g], S[i]);
        a = t;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}
static void md5(const unsigned char *data, unsigned n, unsigned char out[16])
{
    unsigned st[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    unsigned char tail[128];
    unsigned i, rest = n & 63, full = n - rest, padlen;
    unsigned long long bits = (unsigned long long)n * 8;
    for (i = 0; i < full; i += 64) md5_block(st, data + i);
    memcpy(tail, data + full, rest);
    tail[rest] = 0x80;
    padlen = rest < 56 ? 64 : 128;
    memset(tail + rest + 1, 0, padlen - rest - 1);
    for (i = 0; i < 8; i++) tail[padlen - 8 + i] = (unsigned char)(bits >> (8 * i));
    md5_block(st, tail);
    if (padlen == 128) md5_block(st, tail + 64);
    for (i = 0; i < 4; i++) { out[i * 4] = (unsigned char)st[i]; out[i * 4 + 1] = (unsigned char)(st[i] >> 8); out[i * 4 + 2] = (unsigned char)(st[i] >> 16); out[i * 4 + 3] = (unsigned char)(st[i] >> 24); }
}

/* ---- the table ---------------------------------------------------------------------------------------------------------------------- */
enum { SRC_HUMAN, SRC_NINTENDO, SRC_AI, SRC_OTHER };
typedef struct LocEntry {
    unsigned char key[16];
    char *text;
    unsigned short len;
    unsigned char src, logged;
    char *id;
    unsigned addr;                       /* the first address (console form) the Japanese text has in the game, 0 when the table does not say */
} LocEntry;

typedef struct AddrRef { unsigned addr, idx; } AddrRef;
static AddrRef *sA;                      /* every address the table lists for a text, sorted: tells two rows with the same Japanese bytes apart (Ghost / Haunter) */
static unsigned sAN, sACap;
static LocEntry *sE;
static unsigned sN, sCap;
static unsigned *sHash;                  /* open addressing; value = entry index + 1 */
static unsigned sHashSize;
static int sSpacingReq;                   /* the extra letter spacing the game asked for with the font set that is active now (Japanese labels use 12) */
static int sState;                       /* 0 not yet tried, 1 table in use, -1 off */
static int sLoaded;                      /* the table is in memory (it stays there while the language is switched to Japanese and back) */

/* The English table carried inside the program: generated by tools/native/build_native.py (the table of --bundle-loc, or none, and then only the file
 * next to the program is looked for). */
extern const unsigned char *kyujo_embedded_loc(unsigned long *size);
static int sLog, sMark;
static unsigned sUsed[4];

static unsigned key_hash(const unsigned char *k) { return (unsigned)k[0] | (unsigned)k[1] << 8 | (unsigned)k[2] << 16 | (unsigned)k[3] << 24; }

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* UTF-8 text to the game's text: ASCII as it is, a few symbols as their JIS (EUC-JP) codes; letters the font does not have are replaced. */
static char *to_game(const char *s, const char *prefix)
{
    size_t n = strlen(s) * 3 + strlen(prefix) + 1;
    char *out = (char *)malloc(n), *o = out;
    strcpy(o, prefix); o += strlen(prefix);
    while (*s) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x80) { *o++ = (char)c; s++; continue; }
        {
            unsigned cp, len;
            if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
            else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
            else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
            else { s++; continue; }
            { unsigned i; for (i = 1; i < len && (s[i] & 0xC0) == 0x80; i++) cp = (cp << 6) | ((unsigned char)s[i] & 0x3F); s += i; }
            switch (cp) {
            case 0x2642: *o++ = (char)0xA1; *o++ = (char)0xE9; break;       /* male sign */
            case 0x2640: *o++ = (char)0xA1; *o++ = (char)0xEA; break;       /* female sign */
            case 0xD7:   *o++ = (char)0xA1; *o++ = (char)0xDF; break;       /* multiplication sign */
            case 0xE9: *o++ = 'e'; break;                                    /* e acute: the font has no accented e, a plain e is shown (an earlier carrier glyph showed as an ankh in some fonts) */
            case 0xE8: case 0xEA: *o++ = 'e'; break;                          /* the game's font has no other accented letters */
            case 0x2013: case 0x2014: *o++ = '-'; break;
            case 0x2018: case 0x2019: *o++ = '\''; break;
            case 0x201C: case 0x201D: *o++ = '"'; break;
            case 0x2026: *o++ = '.'; *o++ = '.'; *o++ = '.'; break;
            default: *o++ = '?'; break;
            }
        }
    }
    *o = 0;
    return out;
}

static void add_addrs(unsigned idx, const char *list)
{
    const char *q = list;
    while (*q) {
        char *e2;
        unsigned long v;
        while (*q == ' ' || *q == ';' || *q == ',') q++;
        if (!*q) break;
        v = strtoul(q, &e2, 16);
        if (e2 == q) break;
        if (v >= 0x80000000ul) {
            if (sAN == sACap) { sACap = sACap ? sACap * 2 : 4096; sA = (AddrRef *)realloc(sA, sACap * sizeof *sA); }
            sA[sAN].addr = (unsigned)v; sA[sAN].idx = idx; sAN++;
        }
        q = e2;
    }
}

static int addr_cmp(const void *a, const void *b)
{
    const AddrRef *x = (const AddrRef *)a, *y = (const AddrRef *)b;
    return x->addr < y->addr ? -1 : x->addr > y->addr ? 1 : x->idx < y->idx ? -1 : x->idx > y->idx;
}

/* The row the table gives for this exact place in the game when the same Japanese bytes have more than one row; else `e` as it is. */
extern unsigned int HostP2I(const void *p);
static LocEntry *by_address(const char *p, LocEntry *e)
{
    unsigned lo = 0, hi = sAN, a;
    if (!e || !sAN) return e;
    a = HostP2I(p);
    while (lo < hi) { unsigned m = (lo + hi) / 2; if (sA[m].addr < a) lo = m + 1; else hi = m; }
    if (lo < sAN && sA[lo].addr == a && memcmp(sE[sA[lo].idx].key, e->key, 16) == 0) return &sE[sA[lo].idx];
    return e;
}

static const char sEntryPokemonTitle[] = "BATTLE_MODE_CHOOSE_ENTRY_POKEMON";

static void add_entry(const unsigned char *key, const char *id, int src, const char *en, unsigned addr)
{
    LocEntry *e;
    if (sN == sCap) { sCap = sCap ? sCap * 2 : 2048; sE = (LocEntry *)realloc(sE, sCap * sizeof *sE); }
    e = &sE[sN++];
    memcpy(e->key, key, 16);
    e->src = (unsigned char)src; e->logged = 0;
    e->text = to_game(en, src == SRC_AI && sMark ? "[AI]" : "");
    e->len = (unsigned short)strlen(e->text);
    if (strcmp(id, sEntryPokemonTitle) == 0) {
        /* This title is followed by a separate "Choosing" panel. Drop the table's right padding. */
        while (e->len && e->text[e->len - 1] == ' ') e->len--;
        e->text[e->len] = 0;
    }
    e->id = (char *)malloc(strlen(id) + 1); strcpy(e->id, id);
    e->addr = addr;
}

static void build_hash(void)
{
    unsigned i;
    sHashSize = 1; while (sHashSize < sN * 2 + 16) sHashSize <<= 1;
    sHash = (unsigned *)calloc(sHashSize, sizeof *sHash);
    for (i = 0; i < sN; i++) {
        unsigned h = key_hash(sE[i].key) & (sHashSize - 1);
        while (sHash[h]) {
            if (memcmp(sE[sHash[h] - 1].key, sE[i].key, 16) == 0) {            /* the first row of two with the same bytes wins, except that a MOVE NAME beats a Pokedex category:
                                                                                 * a move's name appears at addresses the table does not list (copies in other overlays) and was then
                                                                                 * drawn as the category with the same Japanese word (Thunder as "Lightning") */
                if (strstr(sE[i].id, "_MOVE_NAME") && strstr(sE[sHash[h] - 1].id, "_CATEGORY")) sHash[h] = i + 1;
                break;
            }
            h = (h + 1) & (sHashSize - 1);
        }
        if (!sHash[h]) sHash[h] = i + 1;
    }
}

static LocEntry *find_bytes(const char *s, unsigned n)
{
    unsigned char key[16];
    unsigned h;
    md5((const unsigned char *)s, n, key);
    h = key_hash(key) & (sHashSize - 1);
    while (sHash[h]) {
        LocEntry *e = &sE[sHash[h] - 1];
        if (memcmp(e->key, key, 16) == 0) return e;
        h = (h + 1) & (sHashSize - 1);
    }
    return NULL;
}

/* A CSV field reader: RFC 4180 (quoted fields, "" for a quote, line breaks inside quotes). Returns the next field in `buf`, sets *eol when the row ended. */
static int csv_next(const char **pp, const char *end, char **buf, size_t *cap, int *eol)
{
    const char *p = *pp;
    size_t n = 0;
    *eol = 0;
    if (p >= end) return 0;
#define PUT(ch) do { if (n + 2 > *cap) { *cap = *cap ? *cap * 2 : 256; *buf = (char *)realloc(*buf, *cap); } (*buf)[n++] = (char)(ch); } while (0)
    if (*p == '"') {
        p++;
        while (p < end) {
            if (*p == '"') { if (p + 1 < end && p[1] == '"') { PUT('"'); p += 2; continue; } p++; break; }
            PUT(*p); p++;
        }
    } else {
        while (p < end && *p != ',' && *p != '\n' && *p != '\r') { PUT(*p); p++; }
    }
    if (p < end && *p == ',') p++;
    else { while (p < end && (*p == '\r' || *p == '\n')) { p++; *eol = 1; } if (p >= end) *eol = 1; }
#undef PUT
    if (!*buf) { *buf = (char *)malloc(1); *cap = 1; }
    (*buf)[n] = 0;
    *pp = p;
    return 1;
}

static void loc_init(void)
{
    HostSettings *s = host_settings();
    char path[512], *data = NULL, *field = NULL;
    size_t cap = 0, size = 0;
    const char *p, *end, *env;
    FILE *f;
    int col[8], ncol = 0, c, eol, row = 0, loaded = 0;
    char *vals[8];
    enum { C_ID, C_MD5, C_SRC, C_EN, C_ADDR, C_N };
    sState = -1;
    env = getenv("KYUJO_LANG");
    if (env && *env) { if (strcmp(env, "ja") == 0) s->language = 0; else if (strcmp(env, "en") == 0) s->language = 1; }
    if (!s->language) return;
    sMark = s->loc_mark; sLog = s->loc_log;
    env = getenv("KYUJO_LOC");
    if (env && *env) snprintf(path, sizeof path, "%s", env); else host_app_path(path, sizeof path, "kyujo0-en.loc");
    f = fopen(path, "rb");
    if (f) {                                                                   /* a file next to the program wins over the built-in table */
        fseek(f, 0, SEEK_END); size = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
        data = (char *)malloc(size + 1);
        if (!data || fread(data, 1, size, f) != size) { fclose(f); free(data); return; }
        fclose(f);
    } else {
        unsigned long esize = 0;
        const unsigned char *emb = kyujo_embedded_loc(&esize);
        if (!emb || !esize) { host_log("loc: no English text table (kyujo0-en.loc), the game stays Japanese"); return; }
        size = (size_t)esize;
        data = (char *)malloc(size + 1);
        if (!data) return;
        memcpy(data, emb, size);
        snprintf(path, sizeof path, "%s", "the table built into the program");
    }
    data[size] = 0;
    p = data; end = data + size;
    if (size >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    for (c = 0; c < 8; c++) { col[c] = -1; vals[c] = NULL; }
    /* header: id,md5,addr,src,basis,en */
    for (;;) {
        if (!csv_next(&p, end, &field, &cap, &eol)) break;
        if (strcmp(field, "id") == 0) col[C_ID] = ncol;
        else if (strcmp(field, "md5") == 0) col[C_MD5] = ncol;
        else if (strcmp(field, "addr") == 0) col[C_ADDR] = ncol;
        else if (strcmp(field, "src") == 0) col[C_SRC] = ncol;
        else if (strcmp(field, "en") == 0) col[C_EN] = ncol;
        ncol++;
        if (eol) break;
    }
    if (col[C_ID] < 0 || col[C_MD5] < 0 || col[C_SRC] < 0 || col[C_EN] < 0) { host_log("loc: kyujo0-en.loc has no id/md5/src/en columns, ignored"); free(data); free(field); return; }
    {
        int i = 0, have_id = 0;
        char idbuf[128] = "", srcbuf[16] = "", md5buf[40] = "", addrbuf[512] = "";
        char *en = NULL; size_t encap = 0;
        for (;;) {
            if (!csv_next(&p, end, &field, &cap, &eol)) break;
            if (i == col[C_ID]) snprintf(idbuf, sizeof idbuf, "%s", field), have_id = 1;
            else if (i == col[C_MD5]) snprintf(md5buf, sizeof md5buf, "%s", field);
            else if (i == col[C_SRC]) snprintf(srcbuf, sizeof srcbuf, "%s", field);
            else if (i == col[C_ADDR]) snprintf(addrbuf, sizeof addrbuf, "%s", field);
            else if (i == col[C_EN]) { size_t l = strlen(field) + 1; if (l > encap) { encap = l; en = (char *)realloc(en, encap); } memcpy(en, field, l); }
            i++;
            if (eol) {
                if (have_id && strlen(md5buf) == 32 && en && *en) {
                    unsigned char key[16]; int k, ok = 1;
                    for (k = 0; k < 16; k++) { int hi = hexv(md5buf[2 * k]), lo = hexv(md5buf[2 * k + 1]); if (hi < 0 || lo < 0) { ok = 0; break; } key[k] = (unsigned char)(hi * 16 + lo); }
                    if (ok) {
                        add_entry(key, idbuf, strcmp(srcbuf, "human") == 0 ? SRC_HUMAN : strcmp(srcbuf, "nintendo") == 0 ? SRC_NINTENDO : strcmp(srcbuf, "ai") == 0 ? SRC_AI : SRC_OTHER, en, (unsigned)strtoul(addrbuf, NULL, 16));
                        add_addrs(sN - 1, addrbuf);
                        loaded++;
                    }
                }
                row++; i = 0; have_id = 0; idbuf[0] = srcbuf[0] = md5buf[0] = addrbuf[0] = 0; if (en) en[0] = 0;
            }
        }
        free(en);
    }
    free(data); free(field);
    if (!sN) { host_log("loc: the English text table is empty"); return; }
    build_hash();
    if (sAN) qsort(sA, sAN, sizeof *sA, addr_cmp);
    sState = 1;
    sLoaded = 1;
    { char m[160]; snprintf(m, sizeof m, "loc: English text on: %u strings from %s%s%s", sN, path, sMark ? ", machine translations marked [AI]" : "", sLog ? ", logging used strings" : ""); host_log(m); }
}

static int on(void) { if (!sState) loc_init(); return sState > 0; }

/* The Options menu switches the language while the game runs: English needs the table (loaded the first time it is wanted), Japanese just stops using it.
 * Text the game has already built stays as it is until its screen is drawn again. Returns 1 when English is now in use. */
int host_loc_set_language(int english)
{
    HostSettings *s = host_settings();
    s->language = english ? 1 : 0;
    if (!english) { sState = -1; return 0; }
    if (sLoaded) { sState = 1; return 1; }
    sState = 0;
    loc_init();
    if (sState <= 0) s->language = 0;                                           /* there is no table: stay Japanese */
    return sState > 0;
}

/* 1 when an English table exists (built in, or the file next to the program): the Options menu offers the language switch only then. */
int host_loc_available(void)
{
    char path[512];
    FILE *f;
    unsigned long n = 0;
    if (sLoaded) return 1;
    if (kyujo_embedded_loc(&n) && n) return 1;
    host_app_path(path, sizeof path, "kyujo0-en.loc");
    f = fopen(path, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

int host_loc_active(void) { return on(); }

extern void *HostI2P(unsigned int a);
/* The Japanese name (EUC-JP, as the game holds it) of the Pokemon whose English name, reduced to capital letters and digits, is `norm`: used by
 * host_gbintl.c so that a nickname that is only the species' own English name (what an English cartridge stores for a Pokemon that was never renamed)
 * is shown as the species name, which the table then turns into the full English name. Returns the length written to `jp` (0 = none). */
int HostLocSpeciesJp(const char *norm, unsigned char *jp, int cap)
{
    unsigned i;
    if (!on() || !norm || !norm[0]) return 0;
    for (i = 0; i < sN; i++) {
        const LocEntry *e = &sE[i];
        size_t n = strlen(e->id);
        char t[64];
        int k = 0, j;
        const unsigned char *src;
        if (!e->addr || n <= 5 || strcmp(e->id + n - 5, "_NAME") != 0 || strstr(e->id, "_MOVE_NAME") || strstr(e->id, "_ITEM_NAME")) continue;
        for (j = 0; e->text[j] && k < 62; j++) {
            unsigned char c = (unsigned char)e->text[j];
            if (c == 0xA1 && (unsigned char)e->text[j + 1] == 0xE9) { t[k++] = 'M'; j++; continue; }      /* the male and female signs (NIDORAN) */
            if (c == 0xA1 && (unsigned char)e->text[j + 1] == 0xEA) { t[k++] = 'F'; j++; continue; }
            if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) t[k++] = (char)c;
        }
        t[k] = 0;
        if (strcmp(t, norm) != 0) continue;
        src = (const unsigned char *)HostI2P(e->addr);
        for (j = 0; src[j] && j < cap - 1; j++) jp[j] = src[j];
        jp[j] = 0;
        return j;
    }
    return 0;
}

static void note_use(LocEntry *e)
{
    if (e->logged) return;
    e->logged = 1;
    sUsed[e->src]++;
    if (sLog) { char m[200]; snprintf(m, sizeof m, "loc: %s %s", e->src == SRC_HUMAN ? "human   " : e->src == SRC_NINTENDO ? "nintendo" : e->src == SRC_AI ? "ai      " : "other   ", e->id); host_log(m); }
}

/* The game's own variables are big-endian (the port reverses every multi-byte load and store of the decomp code), so a number written through a pointer
 * that the game passed, or read from one, goes through these two. Plain bytes (text, glyph texels) need nothing. */
static unsigned be32(unsigned v) { return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24); }

/* ---- the hooks called by the game code (port patch 0016) -------------------------------------------------------------------------------- */
static char *sBuf;
static int sBufSize, sTouched;
static char sChunkJp[260];                 /* the Japanese bytes of the first whole-string argument that was replaced while formatting; sChunkCount counts them */
static int sChunkN, sChunkCount;

/* Gather prompts of the List page's row popup: the game joins a name (a species, or "same type") and a suffix at run time ("<name>をあつめる" = gather,
 * "<name>をかいじょする" = ungather), so the whole text is not in the table; the pieces are. Returns the English text (static buffer) or NULL. */
static const char *compose_gather(const char *data, unsigned n)
{
    static char out[160];
    /* The game's text is EUC-JP: 2 bytes per kana. */
    static const char kGather[] = "\xA4\xF2\xA4\xA2\xA4\xC4\xA4\xE1\xA4\xEB";                                   /* をあつめる */
    static const char kUngather[] = "\xA4\xF2\xA4\xAB\xA4\xA4\xA4\xB8\xA4\xE7\xA4\xB9\xA4\xEB";              /* をかいじょする */
    static const char kSameType[] = "\xA4\xAA\xA4\xCA\xA4\xB8\xA5\xBF\xA5\xA4\xA5\xD7";                     /* おなじタイプ */
    unsigned suf_gather = (unsigned)sizeof kGather - 1, suf_un = (unsigned)sizeof kUngather - 1, pl, sl;
    int un;
    const char *name; char pre[130];
    LocEntry *e;
    if (n > 130) return NULL;
    if (n > suf_gather && memcmp(data + n - suf_gather, kGather, suf_gather) == 0) { un = 0; sl = suf_gather; }
    else if (n > suf_un && memcmp(data + n - suf_un, kUngather, suf_un) == 0) { un = 1; sl = suf_un; }
    else return NULL;
    pl = n - sl;
    memcpy(pre, data, pl); pre[pl] = 0;
    if (pl == sizeof kSameType - 1 && memcmp(pre, kSameType, pl) == 0) name = "same type";
    else { e = find_bytes(pre, pl); if (!e) return NULL; note_use(e); name = e->text; }
    snprintf(out, sizeof out, "%s %s", un ? "Ungather" : "Gather", name);
    if (getenv("KYUJO_LOC_DEBUG")) { static int ng; if (ng++ < 20) { char m[200]; snprintf(m, sizeof m, "loc: gather prompt -> %s", out); host_log(m); } }
    return out;
}

/* Development aid (KYUJO_LOC_MISS=1): the distinct texts that have no English entry: hex bytes, then the text. */
static void log_miss(const char *kind, const char *text)
{
    static unsigned seen[512]; unsigned hsh = 5381; size_t i;
    if (!getenv("KYUJO_LOC_MISS") || !text[0]) return;
    for (i = 0; text[i]; i++) hsh = hsh * 33 + (unsigned char)text[i];
    if (seen[hsh & 511] != hsh) {
        char m[260]; size_t k;
        seen[hsh & 511] = hsh;
        k = (size_t)snprintf(m, sizeof m, "loc: miss %s ", kind);
        for (i = 0; text[i] && i < 48; i++) k += (size_t)snprintf(m + k, sizeof m - k, "%02X", (unsigned char)text[i]);
        snprintf(m + k, sizeof m - k, "  %.40s", text);
        host_log(m);
    }
}

const char *HostLocFormat(const char *fmt, char *buffer, int size);
static char sOverride[160];
static int is_species_id(const char *id)
{
    size_t n = strlen(id);
    if (strncmp(id, "NICKNAME_", 9) == 0 && strcmp(id, "NICKNAME_POKESTA") != 0) return 1;      /* the default nicknames of the rental teams are the species' names */
    return n > 5 && strcmp(id + n - 5, "_NAME") == 0 && !strstr(id, "_MOVE_NAME") && !strstr(id, "_ITEM_NAME") && !strstr(id, "_TYPE_NAME") && !strstr(id, "_STATUS_NAME") && strcmp(id, "BATTLE_MODE_NAME") != 0;
}
static int sSpeciesStrict;
static int sMoveName;                      /* the text just formatted is the name of a move (key ..._MOVE_NAME) */
static int sForceName;                     /* HostLocNameField: the next text is a Pokemon's name from a cartridge or a team, whether or not it is in the table */
static int sSpeciesName;                  /* the text just formatted is the name of a Pokemon (key NAME_...): its field holds five kana (HostLocLayout) */
void HostLocOverride(const char *text) { if (on() && text && strlen(text) < sizeof sOverride) strcpy(sOverride, text); }

/* Battle messages and captions (BattleMessage_ShowForSide, ActivePokemon_ShowCaption) are revealed one character a frame from a 64-byte buffer, so the
 * partial text is never a text of the table. HostLocBattleMessage translates the finished message in place (once, when it is built); the reveal then runs on
 * the English text, and HostLocBattleText (called by the box that draws the revealed part) lets HostLocLayout wrap the WHOLE English text to the box, so that a
 * word does not jump to the next line while it is revealed. */
static char sBattleFull[128];
static int sBattleW;
int HostLocBattleMessage(char *text, int cap)
{
    char tmp[300];
    const char *r;
    size_t n;
    if (!on() || !text || !text[0] || cap < 8) return 0;
    r = HostLocFormat(text, tmp, sizeof tmp);
    if (!sTouched || r == text) { sTouched = 0; return 0; }
    n = strlen(r);
    if (n > (size_t)cap - 1) {                       /* too long for the buffer: cut at the last space that fits */
        n = (size_t)cap - 1;
        while (n > 8 && r[n] != ' ') n--;
    }
    memcpy(text, r, n); text[n] = 0;
    sTouched = 0;
    return 1;
}

/* A battle message is built from a template of the table and its arguments (names of Pokemon and moves, which are table texts too): the formatters ask for
 * the English template and the English argument. A text that is not in the table is returned as it is (log: KYUJO_LOC_MISS). */
const char *HostLocBattleText2(const char *s, const char *kind)
{
    LocEntry *e;
    if (!on() || !s || !s[0]) return s;
    e = find_bytes(s, (unsigned)strlen(s));
    if (!e) { log_miss(kind, s); return s; }
    note_use(e);
    return e->text;
}

/* shown = the part revealed so far, full = the whole text, width = the box's text width in pixels; both English. Returns 1 when the draw is taken over. */
int HostLocBattleText(const char *shown, const char *full, int width)
{
    size_t i;
    if (!on() || !shown || !full || !shown[0] || strlen(full) >= sizeof sBattleFull || strlen(shown) >= sizeof sOverride) return 0;
    for (i = 0; full[i]; i++) if ((unsigned char)full[i] >= 0x80) return 0;        /* a Japanese text: drawn as it is */
    strcpy(sBattleFull, full); sBattleW = width;
    strcpy(sOverride, shown);
    return 1;
}

const char *HostLocFormat(const char *fmt, char *buffer, int size)
{
    LocEntry *e;
    sTouched = 0; sBuf = NULL; sBufSize = 0; sChunkN = 0; sChunkCount = 0; sSpeciesName = 0; sSpeciesStrict = 0; sMoveName = 0;
    if (!on() || !fmt) return fmt;
    if (sOverride[0]) {                  /* the next text is given directly by the caller (HostLocOverride) */
        static char ov[160];
        memcpy(ov, sOverride, sizeof ov); sOverride[0] = 0;
        memset(buffer, 0, (size_t)size);
        sBuf = buffer; sBufSize = size; sTouched = 1;
        return ov;
    }
    memset(buffer, 0, (size_t)size);
    sBuf = buffer; sBufSize = size;
    e = by_address(fmt, find_bytes(fmt, (unsigned)strlen(fmt)));
    if (!e && (unsigned char)fmt[0] < 0x20 && fmt[0] && fmt[0] != '\n') {
        /* a text that starts with control bytes (the VS panels put a tab, which centres the text, in front of a nickname): the rest is looked up */
        static char tb[300]; unsigned nctl = 0, rest;
        while (fmt[nctl] && (unsigned char)fmt[nctl] < 0x20 && fmt[nctl] != '\n') nctl++;
        rest = (unsigned)strlen(fmt + nctl);
        if (rest && nctl < 8 && (e = find_bytes(fmt + nctl, rest)) != NULL && e->len + nctl < sizeof tb) {
            memcpy(tb, fmt, nctl); memcpy(tb + nctl, e->text, e->len); tb[nctl + e->len] = 0;
            note_use(e); sTouched = 1;
            return tb;
        }
        e = NULL;
    }
    if (!e) {
        const char *c = compose_gather(fmt, (unsigned)strlen(fmt));
        if (c) { sTouched = 1; return c; }
        log_miss("fmt", fmt);
        return fmt;
    }
    note_use(e);
    sTouched = 1;
    {   /* a name field: "<NAME>_NAME", not a move's or an item's (Pokemon, types and status labels); sSpeciesStrict: a Pokemon's name only */
        size_t n = strlen(e->id);
        sSpeciesName = n > 5 && strcmp(e->id + n - 5, "_NAME") == 0 && !strstr(e->id, "_MOVE_NAME") && !strstr(e->id, "_ITEM_NAME");
        sSpeciesStrict = is_species_id(e->id);
        if (sSpeciesStrict) sSpeciesName = 1;
        sMoveName = strstr(e->id, "_MOVE_NAME") != NULL;
    }
    return e->text;
}

const char *HostLocChunk(char *buffer, const char *data, unsigned *size)
{
    LocEntry *e;
    unsigned n = be32(*size), room;
    if (sState <= 0 || n < 2 || n > 255 || data[n] != 0) return data;
    e = by_address(data, find_bytes(data, n));
    if (!e) {
        const char *c = compose_gather(data, n);
        if (!c) { log_miss("chunk", data); return data; }
        sTouched = 1;
        if (sChunkCount++ == 0) { memcpy(sChunkJp, data, n); sChunkJp[n] = 0; sChunkN = (int)n; }
        room = sBuf && buffer >= sBuf && buffer < sBuf + sBufSize ? (unsigned)(sBuf + sBufSize - 1 - buffer) : (unsigned)strlen(c);
        *size = be32((unsigned)strlen(c) < room ? (unsigned)strlen(c) : room);
        return c;
    }
    note_use(e);
    sTouched = 1;
    if (is_species_id(e->id)) sSpeciesName = sSpeciesStrict = 1;
    if (sChunkCount++ == 0) { memcpy(sChunkJp, data, n); sChunkJp[n] = 0; sChunkN = (int)n; }
    room = sBuf && buffer >= sBuf && buffer < sBuf + sBufSize ? (unsigned)(sBuf + sBufSize - 1 - buffer) : e->len;
    *size = be32(e->len < room ? e->len : room);
    return e->text;
}

int HostLocLength(const char *buffer, int size, int length)
{
    if (sState <= 0 || !sTouched) return length;
    { int l = (int)strlen(buffer); return l < size ? l : size - 1; }
}

/* Proportional Latin glyphs. tex = the glyph's 8-bit texels (intensity high nibble, alpha low nibble), width x height. Returns 1 when the glyph was measured. */
static int sSqueeze = 100;                 /* percent: the width at which the letters of the text being drawn are drawn (a line that does not fit is squeezed) */
static int sMeasureSq = 100;               /* the squeeze that adv_at measures with */
static int squeeze_adv(int adv, int sq) { return sq >= 100 ? adv : ((adv - 1) * sq + 50) / 100 + 1; }      /* an advance is the ink width plus one blank column */
typedef struct { const unsigned char *tex; signed char first, last; } GlyphInk;
/* Letters with a tail (g j p q y). The game's Latin fonts squeeze these into the same cell as the other lowercase letters: the body of the letter is drawn
 * one or two texel rows ABOVE the body of an "o" (measured 2026-11-15: in the 24-texel font x-height starts at row 6 for "o" but row 5 for "g", row 5 for "p"
 * and row 4 for "y"), so such a letter looks lifted out of the line. The glyph is repaired once, in the game's own copy of the font texture: the rows that
 * are missing between the two heights are taken out of the middle of the letter (the rows that differ least from the one before them, so the shape keeps its
 * strokes) and the letter is moved down, so that its top lines up with the "o" and its bottom stays where it was. Idempotent: a letter that is already level
 * is not touched. Texels are IA8 (one byte, low nibble = alpha), `width` bytes per row, `height` rows per glyph, glyphs of the ASCII range one after the other. */
static void ink_rows(const unsigned char *g, int w, int h, int *top, int *bot)
{
    int x, y;
    *top = h; *bot = -1;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) if ((g[y * w + x] & 15) >= 2) { if (y < *top) *top = y; if (y > *bot) *bot = y; }
}


/* e with an acute accent (Pokemon, Pokedex): the game's font has none, so the glyph of the at sign (which no text uses) is made a copy of the
 * e glyph with an accent in the blank rows above it, once per font set; the loader writes an e acute as that character. */
static void ensure_eacute(unsigned char *tex, int w, int h, const unsigned char *index_table)
{
    static unsigned char *done[40];
    static int ndone;
    unsigned char *ge, *gt;
    int i, x, y, top = h, lo = w, hi = 0, n, tw, cx;
    if (!tex || !index_table || w < 8 || h < 8) return;
    for (i = 0; i < ndone; i++) if (done[i] == tex) return;
    if (ndone < 40) done[ndone++] = tex;
    ge = tex + (long)index_table['e'] * w * h;
    gt = tex + (long)index_table['@'] * w * h;
    if (index_table['e'] == index_table['@']) return;
    memcpy(gt, ge, (size_t)w * (size_t)h);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) if ((ge[y * w + x] & 15) >= 4) { if (y < top) top = y; if (x < lo) lo = x; if (x + 1 > hi) hi = x + 1; }
    n = h / 6 + 1;                                  /* rows of the accent */
    tw = h >= 16 ? 2 : 1;                           /* its thickness */
    if (top < n + 1 || lo >= hi) return;            /* no room above the letter in this size: a plain e */
    cx = (lo + hi) / 2;
    for (i = 0; i < n; i++) {
        y = top - 2 - i;
        for (x = 0; x < tw; x++) {
            int xx = cx - n / 4 + (i + 1) / 2 + x;
            if (y >= 0 && xx >= 0 && xx < w) gt[y * w + xx] = 0xFF;
        }
    }
}

static void fix_descender(int chr, unsigned char *tex, int w, int h)
{
    unsigned char *ref = tex + (long)('o' - chr) * w * h;
    int rt, rb, t, b, shift, k, y, x;
    unsigned char *keep;
    if (w < 8 || w > 32 || h < 8 || h > 32) return;
    ink_rows(ref, w, h, &rt, &rb);
    ink_rows(tex, w, h, &t, &b);
    if (rb < rt || rt - 1 < 0 || b < t || rb - rt < 3) return;
    shift = rt - t;
    if (shift <= 0 || shift > 3 || b - t < 7) return;
    keep = (unsigned char *)malloc((size_t)h);
    if (!keep) return;
    memset(keep, 1, (size_t)h);
    for (k = 0; k < shift; k++) {
        int best = -1, bestd = 1 << 30;
        for (y = t + 2; y <= b - 1; y++) {
            int py, d = 0;
            if (!keep[y]) continue;
            for (py = y - 1; py >= t && !keep[py]; py--) ;
            if (py < t) continue;
            for (x = 0; x < w; x++) { int dd = (tex[y * w + x] & 15) - (tex[py * w + x] & 15); d += dd < 0 ? -dd : dd; }
            if (d < bestd) { bestd = d; best = y; }
        }
        if (best < 0) break;
        keep[best] = 0;
    }
    {
        unsigned char *copy = (unsigned char *)malloc((size_t)w * h);
        int out = b;
        if (copy) {
            memcpy(copy, tex, (size_t)w * h);
            for (y = b; y >= t; y--) {                      /* from the bottom up: kept rows go to consecutive rows ending at b */
                if (!keep[y]) continue;
                memcpy(tex + out * w, copy + y * w, (size_t)w);
                out--;
            }
            for (y = out; y >= 0; y--) memset(tex + y * w, 0, (size_t)w);          /* the rows vacated above the new top */
            free(copy);
        }
    }
    free(keep);
    if (getenv("KYUJO_LOC_DEBUG")) { char m[120]; int nt, nb; ink_rows(tex, w, h, &nt, &nb); snprintf(m, sizeof m, "loc: glyph %c w=%d h=%d rows %d..%d -> %d..%d (o: %d..%d)", chr, w, h, t, b, nt, nb, rt, rb); host_log(m); }
}

/* Ink extent of a Latin glyph (columns, measured once and cached by texture address): returns the advance, *first = blank columns on the left. */
static unsigned char sCondPool[3 * 1024 * 1024] __attribute__((aligned(64)));
static int glyph_metrics(int chr, const unsigned char *tex, int width, int height, int cell, int *first)
{
    static GlyphInk cache[2048];
    GlyphInk *g;
    int x, y;
    if (chr == 0x20) { *first = 0; return cell / 3 > 3 ? cell / 3 : 3; }
    g = &cache[(((unsigned long)tex >> 3) ^ ((unsigned long)tex >> 14)) & 2047];
    if (g->tex != tex) {
        int lo = width, hi = 0;
        for (y = 0; y < height; y++) for (x = 0; x < width; x++) if ((tex[y * width + x] & 15) >= 4) { if (x < lo) lo = x; if (x + 1 > hi) hi = x + 1; }
        if (lo >= hi) { lo = 0; hi = width / 2; }
        g->tex = tex; g->first = (signed char)lo; g->last = (signed char)hi;
    }
    *first = g->first;
    return g->last - g->first + 1;
}

int HostLocGlyph(int chr, const unsigned char *tex, int width, int height, int cell, int *first, int *advance)
{
    int f, adv;
    if (sState <= 0 || chr < 0x20 || chr > 0x7E) return 0;
    if (chr == 'g' || chr == 'j' || chr == 'p' || chr == 'q' || chr == 'y') fix_descender(chr, (unsigned char *)tex, width, height);
    adv = glyph_metrics(chr, tex, width, height, cell, &f);
    if (chr != 0x20 && tex >= sCondPool && tex < sCondPool + sizeof sCondPool) adv += 1;      /* a condensed copy: one pixel between letters (adv_at counts it too) */
    { static int n2; if (n2 < 30 && (unsigned long)tex >= 0x10000000ul && getenv("KYUJO_LOC_DEBUG")) { char m[160]; n2++; snprintf(m, sizeof m, "loc: glyph(hi) %c tex=%p w=%d h=%d cell=%d ink=%d+%d", chr, (const void *)tex, width, height, cell, f, adv); host_log(m); } }
    { static int n; if (n < 12 && getenv("KYUJO_LOC_DEBUG")) { char m[160]; n++; snprintf(m, sizeof m, "loc: glyph %c tex=%p w=%d h=%d cell=%d ink=%d+%d", chr, (const void *)tex, width, height, cell, f, adv); host_log(m); } }
    *first = (int)be32((unsigned)f);
    *advance = (int)be32((unsigned)adv);
    return 1;
}

/* Advance of one single-byte character in the font set (cached per call in `tab`), letter spacing included. */
static int adv_at(int *tab, int c, const unsigned char *settex, const unsigned char *index_table, int w, int h, int cell, int spacing)
{
    int f;
    c &= 127;
    if (tab[c] < 0) {
        int a;
        if (c >= 0x20 && c <= 0x7E) {
            a = glyph_metrics(c, settex + (long)index_table[c] * w * h, w, h, cell, &f);
            if (c == 0x20) a = sMeasureSq >= 100 ? a : (a * sMeasureSq + 50) / 100;
            else if (sMeasureSq < 100) {          /* as the condensed glyph will be measured when it is drawn: the ink columns map onto the narrower copy, partly covered ones count */
                int nw = (w * sMeasureSq + 50) / 100, hi = f + a - 1, lo2 = f * nw / w, hi2 = (hi * nw + w - 1) / w;
                a = hi2 - lo2 + 2;                 /* + 1: a condensed letter must not touch the next one ("ke" of Pokedex) */
            }
        } else a = sMeasureSq >= 100 ? cell : (cell * sMeasureSq + 50) / 100;
        tab[c] = a + spacing;
    }
    return tab[c];
}

/* Layout of an English text. The Japanese text was laid out for a box: its widest line, in cells of the active font set (plus the letter spacing the game
 * asked for), is the width the box allows. `buffer` holds the English text after printf (`length` bytes). What this does, and only for a text that has an English
 * version and no format codes of its own:
 *  - a text that is wider than that on some line is wrapped at spaces to that width (paragraphs, i.e. blank lines, are kept apart; when the Japanese text had
 *    five lines or more the blank lines are dropped, the gap in the middle of a description looked like a mistake);
 *  - a text that came out with fewer lines than the Japanese one is centred vertically in the lines the Japanese one used;
 *  - a one-line label that the Japanese layout spread out with a wide letter spacing (12: two to four kana filling a button) is centred in that width.
 * Result: the new length; *dx and *dy (big-endian: they are written into game memory) move the start of the text. */
/* Width of the single line `buffer` in a font set (letter spacing included). */
static int line_width(const char *buffer, int length, const unsigned char *tex, int w, int h, int cell, int spacing, const unsigned char *index_table)
{
    int tab[128], n, k, ww = 0;
    for (n = 0; n < 128; n++) tab[n] = -1;
    for (k = 0; k < length; k++) { unsigned char c = (unsigned char)buffer[k]; ww += c >= 0x80 ? cell + spacing : adv_at(tab, c, tex, index_table, w, h, cell, spacing); }
    return ww - spacing;
}

/* The letter size (st = steps down, 0 to 2) and squeeze (sq, percent) at which the line fits `span`: first the own size squeezed down to 85 %, then each
 * smaller size squeezed down to 80 % and 75 %; when nothing fits, the narrowest combination (smallest size available at 70 %). *out_h = height of that size. */
static void fit_line(const char *buffer, int length, int span, int spacing, const unsigned char *index_table, const unsigned char *tex, int w, int h, int cell,
                     const unsigned char *tex2, int w2, int h2, int cell2, const unsigned char *tex3, int w3, int h3, int cell3, int *st, int *sq, int *out_h)
{
    const unsigned char *ts[3]; int ws[3], hs[3], cs[3], lim[3] = { 60, 75, 70 }, i, q, last = 0;
    ts[0] = tex; ws[0] = w; hs[0] = h; cs[0] = cell;
    ts[1] = tex2; ws[1] = w2; hs[1] = h2; cs[1] = cell2;
    ts[2] = tex3; ws[2] = w3; hs[2] = h3; cs[2] = cell3;
    *st = 0; *sq = 100; *out_h = h;
    for (i = 0; i < 3; i++) {
        if (i > 0 && !(ts[i] && ws[i] >= 8 && hs[i] >= 8 && cs[i] > 0)) break;
        if (i > 0 && !ts[i - 1]) break;
        last = i;
        for (q = 100; q >= lim[i]; q -= 5) {
            int ww;
            sMeasureSq = q; ww = line_width(buffer, length, ts[i], ws[i], hs[i], cs[i], spacing, index_table); sMeasureSq = 100;
            if (ww <= span) { *st = i; *sq = q; *out_h = hs[i]; return; }
        }
    }
    /* nothing fits at the usual limits: the smallest letters, squeezed further (down to 60 %), before giving up */
    *st = last; *out_h = hs[last];
    for (q = lim[last] - 5; q >= 60; q -= 5) {
        int ww;
        sMeasureSq = q; ww = line_width(buffer, length, ts[last], ws[last], hs[last], cs[last], spacing, index_table); sMeasureSq = 100;
        if (ww <= span) { *sq = q; return; }
    }
    *sq = 60;
}

/* Wraps the English text at spaces to `limit` pixels (at the squeeze sMeasureSq) into `out`; paragraphs (blank lines) stay apart, and are joined when
 * `drop_blank`. Returns the number of lines. */

/* A group of texts that must share one letter size and squeeze (the names of the Pokedex and of the lists, the rows of a menu): the text that needs the most
 * decides. HostLocFitLike(text) names the widest text of the group (a menu row); for a Pokemon's name it is the widest English name of all 151, found once per
 * font set and letter spacing. */
static char sLike[80];
void HostLocFitLike(const char *text);
static int sLikeSpan;                      /* the width the group's text is fitted in (0: the width of the text being drawn) */
void HostLocFitLikeIn(const char *text, int span)
{
    HostLocFitLike(text);
    sLikeSpan = span;
}
void HostLocFitLike(const char *text)
{
    if (on() && text && strlen(text) < sizeof sLike) { char *g = to_game(text, ""); strncpy(sLike, g, sizeof sLike - 1); sLike[sizeof sLike - 1] = 0; free(g); }
}

static const LocEntry *widest_species(const unsigned char *tex, int w, int h, int cell, int spacing, const unsigned char *index_table)
{
    typedef struct { const unsigned char *tex; int cell, spacing; const LocEntry *e; } WCache;
    static WCache cache[12];
    static int next;
    unsigned i;
    int c, best = -1;
    const LocEntry *be = NULL;
    for (c = 0; c < 12; c++) if (cache[c].tex == tex && cache[c].cell == cell && cache[c].spacing == spacing && cache[c].e) return cache[c].e;
    for (i = 0; i < sN; i++) {
        const LocEntry *e = &sE[i];
        int ww;
        if (!is_species_id(e->id) || strchr(e->text, '\n')) continue;
        ww = line_width(e->text, e->len, tex, w, h, cell, spacing, index_table);
        if (ww > best) { best = ww; be = e; }
    }
    cache[next].tex = tex; cache[next].cell = cell; cache[next].spacing = spacing; cache[next].e = be; next = (next + 1) % 12;
    return be;
}

/* The widest English text of a group of table rows whose id contains `sub` ("_MOVE_NAME", "_TYPE_NAME"): every text of the group is drawn in the letter size that one needs.
 * Found once per font set, spacing and group (like widest_species). */
static const LocEntry *widest_id(const char *sub, const unsigned char *tex, int w, int h, int cell, int spacing, const unsigned char *index_table, int span)
{
    typedef struct { const unsigned char *tex; int cell, spacing, span; char sub[24]; const LocEntry *e; } WCache;
    static WCache cache[24];
    static int next;
    unsigned i;
    int c, best = -1;
    const LocEntry *be = NULL;
    for (c = 0; c < 24; c++) if (cache[c].tex == tex && cache[c].cell == cell && cache[c].spacing == spacing && cache[c].span == span && cache[c].e && strcmp(cache[c].sub, sub) == 0) return cache[c].e;
    for (i = 0; i < sN; i++) {
        const LocEntry *e = &sE[i];
        int ww;
        if (!strstr(e->id, sub) || strchr(e->text, '\n')) continue;
        ww = line_width(e->text, e->len, tex, w, h, cell, spacing, index_table);
        if (ww > best) { best = ww; be = e; }
    }
    cache[next].tex = tex; cache[next].cell = cell; cache[next].spacing = spacing; cache[next].span = span; cache[next].e = be;
    strncpy(cache[next].sub, sub, sizeof cache[next].sub - 1); cache[next].sub[sizeof cache[next].sub - 1] = 0;
    next = (next + 1) % 24;
    return be;
}
static const LocEntry *widest_move(const unsigned char *tex, int w, int h, int cell, int spacing, const unsigned char *index_table, int span)
{
    return widest_id("_MOVE_NAME", tex, w, h, cell, spacing, index_table, span);
}
/* HostLocFitLikeId("_TYPE_NAME", span): the next text is one of a group (all type names, ...) that shares the letter size the widest English text of the group needs in `span` pixels. */
static char sLikeId[24];
void HostLocFitLikeId(const char *sub, int span)
{
    if (!on() || !sub || strlen(sub) >= sizeof sLikeId) return;
    strcpy(sLikeId, sub);
    sLikeSpan = span;
}

/* The place of a move name next to its button (the battle's move panel): HostLocMoveSlot(right, edge, avail, fit) for the next text. `right` != 0: the text ends at x = edge and
 * may use `avail` pixels to its left; 0: it starts at `edge` and may use `avail` pixels to its right. `fit` is the width every move name of the panel is fitted in, so that all four
 * have the same letter size whatever the room of their own side. */
static int sSlotOn, sSlotRight, sSlotEdge, sSlotAvail, sSlotFit;
void HostLocMoveSlot(int right, int edge, int avail, int fit)
{
    if (!on()) return;
    sSlotOn = 1; sSlotRight = right; sSlotEdge = edge; sSlotAvail = avail; sSlotFit = fit;
}
/* A Pokemon's name from a cartridge or a team (a nickname the table does not have, or one that it has): drawn in the letter size of every Pokemon name. */
void HostLocNameField(void) { if (on()) sForceName = 1; }
#define MOVE_NAME_SPAN 170                /* a move name in a list (summary, rental windows): centred in this width, which the longest English name fits at full size */

static int wrap_text(const char *buffer, int length, int limit, int spacing, const unsigned char *settex, int w, int h, int cell, const unsigned char *index_table,
                     int drop_blank, char *out, int *olen_out)
{
    int tab[128], n, k, i, cur_w = 0, cur_lines = 0, total = 0, wl = 0, olen = 0, space_w;
    char word[128];
    for (n = 0; n < 128; n++) tab[n] = -1;
    space_w = adv_at(tab, ' ', settex, index_table, w, h, cell, spacing);
    out[0] = 0;
    for (k = 0; k <= length; k++) {
        unsigned char c = k < length ? (unsigned char)buffer[k] : 0;
        int is_sep = (c == ' ' || c == '\n' || c == 0);
        int blank = (c == '\n' && k + 1 < length && buffer[k + 1] == '\n');
        if (!is_sep) { if (wl < 127) word[wl++] = (char)c; continue; }
        if (wl) {
            int ww = 0;
            for (i = 0; i < wl; i++) { unsigned char d = (unsigned char)word[i]; ww += d >= 0x80 ? (cell + spacing) : adv_at(tab, d, settex, index_table, w, h, cell, spacing); }
            ww -= spacing;
            if (cur_lines == 0) { cur_lines = 1; cur_w = ww; }
            else if (cur_w + space_w + ww <= limit) { if (olen < 500) out[olen++] = ' '; cur_w += space_w + ww; }
            else { if (olen < 500) out[olen++] = '\n'; cur_lines++; cur_w = ww; }
            for (i = 0; i < wl && olen < 500; i++) out[olen++] = word[i];
            wl = 0;
        }
        if (blank || c == 0) {
            total += cur_lines;
            if (c != 0 && cur_lines && !drop_blank && olen < 500) { out[olen++] = '\n'; total++; }
            if (c != 0 && cur_lines && olen < 500) out[olen++] = '\n';
            if (blank) k++;
            cur_lines = 0; cur_w = 0;
        }
    }
    while (olen > 0 && out[olen - 1] == '\n') { olen--; }
    out[olen] = 0;
    *olen_out = olen;
    n = 1; for (i = 0; i < olen; i++) if (out[i] == '\n') n++;
    return n;
}

static int sBoxX, sBoxW;                   /* a box announced by the caller (HostLocBox) for the next text; used up by HostLocLayout */
static int sLinesReq;                      /* the number of lines the caller's box has room for (HostLocLines), for the next text; used up by HostLocLayout */
void HostLocBox(int x, int width) { sBoxX = x; sBoxW = width; }
void HostLocLines(int lines) { sLinesReq = lines; }

static int set_ok(const unsigned char *tex, int w, int h, int cell);
/* A text drawn as scaled quads (Font_PrintfToDisplayList): the scale in percent at which the English text is as wide as the Japanese one when it is wider. */
int HostLocFitScale(const char *jp, const char *buffer, int length, const unsigned char *tex, int w, int h, int cell, int spacing, const unsigned char *index_table, int scale)
{
    int cells = 0, k = 0, en, jpw, tab_ok = 1, a = 0;
    char tmp[264];
    if (sState <= 0 || !sTouched || !jp || length <= 0 || length >= 256 || !tex || w < 8 || h < 8 || !index_table || scale < 20) return scale;
    if (!set_ok(tex, w, h, cell)) return scale;      /* a font set that is not loaded */
    ensure_eacute((unsigned char *)tex, w, h, index_table);
    { static int nf; if (nf < 6 && getenv("KYUJO_LOC_DEBUG")) { char m[160]; nf++; snprintf(m, sizeof m, "loc: fitscale tex=%p w=%d h=%d cell=%d sp=%d scale=%d idx=%d", (const void *)tex, w, h, cell, spacing, scale, index_table[65]); host_log(m); } }
    while (jp[k] && (unsigned char)jp[k] < 0x20) k++;
    for (; jp[k]; k++) { if ((unsigned char)jp[k] >= 0x80 && jp[k + 1]) k++; cells++; }
    if (cells < 1) return scale;
    while (a < length && (unsigned char)buffer[a] < 0x20) a++;
    memcpy(tmp, buffer + a, (size_t)(length - a)); tmp[length - a] = 0;
    (void)tab_ok;
    sMeasureSq = 100;
    en = line_width(tmp, length - a, tex, w, h, cell, spacing < 0 ? 0 : spacing, index_table);
    jpw = cells * (cell + (spacing < 0 ? 0 : spacing)) - (spacing < 0 ? 0 : spacing);
    if (en <= jpw || en <= 0) return scale;
    k = scale * jpw / en;
    return k < scale * 55 / 100 ? scale * 55 / 100 : k;
}

/* A font set that is really loaded: some contexts have sets that were never registered (their memory holds garbage). */
static int set_ok(const unsigned char *tex, int w, int h, int cell)
{
    return tex && (unsigned long)tex >= 0x10000000ul && w >= 8 && w <= 64 && h >= 8 && h <= 64 && cell >= 4 && cell <= 64 && host_game_range_ok((unsigned)(unsigned long)tex, (unsigned)(256 * w * h));
}

static int sLeftOn, sLeftX, sRightOn, sRightX;
void HostLocLeft(int x) { if (on()) { sLeftOn = 1; sLeftX = x; } }
int HostLocRight(int right) { if (!on()) return 0; sRightOn = 1; sRightX = right; return 1; }


/* Full-width Latin letters and digits (EUC-JP row 3: what the Japanese game uses for a name typed or imported in Latin letters, e.g. the names of an English
 * Game Boy cartridge, host_gbintl.c) become plain ASCII, so that they are drawn with the proportional Latin letters like every other English text instead of
 * one wide cell each. Returns the new length. */
static int fullwidth_to_ascii(char *buffer, int size, int length)
{
    int i, o = 0, changed = 0;
    for (i = 0; i + 1 < length; i++) {
        unsigned char c = (unsigned char)buffer[i], d = (unsigned char)buffer[i + 1];
        if (c == 0xA3 && ((d >= 0xB0 && d <= 0xB9) || (d >= 0xC1 && d <= 0xDA) || (d >= 0xE1 && d <= 0xFA))) { changed = 1; break; }
        if (c >= 0x80) i++;
    }
    if (!changed) return length;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)buffer[i];
        if (c == 0xA3 && i + 1 < length) {
            unsigned char d = (unsigned char)buffer[i + 1];
            if (d >= 0xB0 && d <= 0xB9) { buffer[o++] = (char)('0' + (d - 0xB0)); i++; continue; }
            if (d >= 0xC1 && d <= 0xDA) { buffer[o++] = (char)('A' + (d - 0xC1)); i++; continue; }
            if (d >= 0xE1 && d <= 0xFA) { buffer[o++] = (char)('a' + (d - 0xE1)); i++; continue; }
        }
        buffer[o++] = (char)c;
        if (c >= 0x80 && i + 1 < length) buffer[o++] = buffer[++i];
    }
    if (o < size) memset(buffer + o, 0, (size_t)(size - o));
    return o;
}

/* The title tabs of the windows are sized to their text (patch 0026) and drawn before the text, so the width of the English title is needed before any text of
 * the window is drawn: the letter set the titles use (20 pixels a kana) is remembered from the text drawn with it earlier. */
static struct { const unsigned char *tex, *index_table; int w, h, cell, spacing; } sTitleSet;

/* Size a translated title with room on both sides. Keep the original width when the translation is unavailable. */
int HostLocTitleWidth(unsigned int jp_addr, int width)
{
    const LocEntry *e;
    const char *jp = (const char *)HostI2P(jp_addr);
    int ww;
    if (!on() || !jp) return width;
    e = find_bytes(jp, (unsigned)strlen(jp));
    if (!e || strchr(e->text, '\n')) return width;
    if (strcmp(e->id, sEntryPokemonTitle) == 0) {
        /* The next panel starts 295 pixels from this tab's left edge. */
        return 270;
    }
    if (!sTitleSet.tex) return width;
    sMeasureSq = 100;
    ww = line_width(e->text, e->len, sTitleSet.tex, sTitleSet.w, sTitleSet.h, sTitleSet.cell, sTitleSet.spacing, sTitleSet.index_table);
    if (ww <= 0) return width;
    ww += 28;
    if (ww > 400) ww = 400;
    return ww > width ? ww : width;
}

int HostLocLayout(const char *jp, char *buffer, int size, int length, int x, const unsigned char *settex, int w, int h, int cell, int spacing,
                  int line_h, const unsigned char *index_table, const unsigned char *tex2, int w2, int h2, int cell2,
                  const unsigned char *tex3, int w3, int h3, int cell3, int *dx, int *dy, int *smaller, int *squeeze)
{
    int box_x = sBoxX, box_w = sBoxW, chunk_mode = 0, left_on = sLeftOn, left_x = sLeftX, right_on = sRightOn, right_x = sRightX, lines_req = sLinesReq, species = sSpeciesName, species_strict = sSpeciesStrict;
    int move_name = sMoveName, slot_on = sSlotOn, slot_right = sSlotRight, slot_edge = sSlotEdge, slot_avail = sSlotAvail, slot_fit = sSlotFit, name_field = sForceName;
    char jpbuf[264], likebuf[80];
    int like_span;
    sBoxX = sBoxW = 0; sLeftOn = sRightOn = 0; sLinesReq = 0; sSlotOn = 0; sForceName = 0;
    strcpy(likebuf, sLike); sLike[0] = 0; like_span = sLikeSpan; sLikeSpan = 0;
    if (sLikeId[0]) {                                           /* a group named by its ids: its widest text is the one the group is fitted by */
        char sub[24];
        strcpy(sub, sLikeId); sLikeId[0] = 0;
        if (!likebuf[0] && set_ok(settex, w, h, cell) && index_table) { const LocEntry *we = widest_id(sub, settex, w, h, cell, spacing < 0 ? 0 : spacing, index_table, like_span); if (we && strlen(we->text) < sizeof likebuf) strcpy(likebuf, we->text); }
    }
    if (cell == 20 && sState > 0 && index_table && set_ok(settex, w, h, cell)) { sTitleSet.tex = settex; sTitleSet.index_table = index_table; sTitleSet.w = w; sTitleSet.h = h; sTitleSet.cell = cell; sTitleSet.spacing = spacing < 0 ? 0 : spacing; }
    sSqueeze = 100;
    *smaller = (int)be32(0);
    *squeeze = (int)be32(100);
    int jp_lines = 1, jp_max = 0, jp_wrap = 0, cnt = 0, jp_sp = sSpacingReq, k, n, i, en_lines = 1, en_max = 0, line_w, overflow;
    int adv_tab[128];
    char out[512];
    int olen = 0;
    *dx = (int)be32(0); *dy = (int)be32(0);
    if (right_on && sState > 0 && length > 0 && length < size && index_table && set_ok(settex, w, h, cell)) {         /* a number that ends at a given x */
        int ww = line_width(buffer, length, settex, w, h, cell, spacing < 0 ? 0 : spacing, index_table);
        *dx = (int)be32((unsigned)(right_x - ww - x));
        return length;
    }
    if (sBattleW > 0) {                                           /* a battle message or caption: wrap the whole text, show the revealed part of it */
        int bw = sBattleW, flen = (int)strlen(sBattleFull), sq, lines = 0, shown_ns = 0, nolen = 0;
        char bout[512];
        sBattleW = 0;
        if (sState > 0 && length > 0 && length < size && index_table && set_ok(settex, w, h, cell) && flen > 0) {
            for (k = 0; k < length; k++) if (buffer[k] != ' ' && buffer[k] != '\n') shown_ns++;
            for (sq = 100; sq >= 75; sq -= 5) {
                sMeasureSq = sq;
                lines = wrap_text(sBattleFull, flen, bw, spacing < 0 ? 0 : spacing, settex, w, h, cell, index_table, 0, bout, &olen);
                if (lines <= 2) break;
            }
            sMeasureSq = 100;
            if (sq < 75) sq = 75;
            for (k = 0; k < olen; k++) {
                if (bout[k] != ' ' && bout[k] != '\n') { if (shown_ns == 0) break; shown_ns--; }
                nolen++;
            }
            if (nolen > 0 && nolen < size) { memset(buffer, 0, (size_t)size); memcpy(buffer, bout, (size_t)nolen); length = nolen; sSqueeze = sq; }
        }
        *squeeze = (int)be32((unsigned)sSqueeze);
        return length;
    }
    if (sState > 0 && length > 1 && length < size) length = fullwidth_to_ascii(buffer, size, length);
    if (name_field && length > 0 && length < size) {          /* a name from a cartridge or a team: all of its letters plain ASCII, or it is Japanese and stays as it is */
        int a;
        for (a = 0; a < length && (unsigned char)buffer[a] >= 0x20 && (unsigned char)buffer[a] < 0x7F; a++) ;
        if (a == length && jp && !strchr(jp, '%')) { species = species_strict = 1; name_field = 2; } else name_field = 0;
    }
    if (sState <= 0 || (!sTouched && name_field != 2) || !jp || length <= 0 || length >= size || !index_table || !set_ok(settex, w, h, cell)) return length;
    if (!set_ok(tex2, w2, h2, cell2)) tex2 = NULL;
    if (!set_ok(tex3, w3, h3, cell3)) tex3 = NULL;
    ensure_eacute((unsigned char *)settex, w, h, index_table);
    if (tex2) ensure_eacute((unsigned char *)tex2, w2, h2, index_table);
    if (tex3) ensure_eacute((unsigned char *)tex3, w3, h3, index_table);
    /* a format that is only "%s" and whose one argument was replaced: that argument's Japanese bytes are the text the box was laid out for (names, Pokedex
     * entries, descriptions passed as arguments) */
    if (strcmp(jp, "%s") == 0 && sChunkCount == 1 && sChunkN > 0) { memcpy(jpbuf, sChunkJp, (size_t)sChunkN + 1); jp = jpbuf; chunk_mode = 1; }
    if (strchr(jp, '%') && box_w <= 0) return length;          /* a format with a number is only laid out in a box the caller announced */
    if (spacing < 0) spacing = 0;
    if (jp_sp < 0) jp_sp = 0;
    /* the Japanese text: lines and the widest line */
    for (k = 0; jp[k]; k++) {
        unsigned char c = (unsigned char)jp[k];
        if (c == '\n') { if (jp[k + 1]) jp_lines++; if (cnt * (cell + jp_sp) > jp_max) jp_max = cnt * (cell + jp_sp); cnt = 0; continue; }
        if (c >= 0x80 && jp[k + 1]) k++;
        cnt++;
    }
    if (cnt * (cell + jp_sp) > jp_max) jp_max = cnt * (cell + jp_sp);
    jp_max -= jp_sp;
    if (jp_max < cell) return length;
    if (lines_req > jp_lines) jp_lines = lines_req;                   /* the caller's box has room for more lines than the Japanese text used */
    if ((chunk_mode || species) && jp_lines == 1 && jp_max < 5 * cell + 4 * jp_sp) jp_max = 5 * cell + 4 * jp_sp;
    if (species && jp_lines == 1 && jp_max < 5 * cell + 4 * jp_sp + 8) jp_max = 5 * cell + 4 * jp_sp + 8;     /* the columns of the lists are a little wider than five kana */     /* a name field holds five kana: the English name may use all of it */
    jp_wrap = jp_lines >= 2 ? jp_max + jp_max / 16 : jp_max;         /* the Japanese lines never fill their box to the edge */
    if (box_w > 0 && jp_lines >= 2) jp_wrap = box_w;                  /* a box announced by the caller (HostLocBox) gives the width of a text of several lines too */
    sMeasureSq = 100;
    for (n = 0; n < 128; n++) adv_tab[n] = -1;
    /* the English text: line widths */
    line_w = 0; overflow = 0;
    for (k = 0; k < length; k++) {
        unsigned char c = (unsigned char)buffer[k];
        if (c == '\n') { if (line_w - spacing > en_max) en_max = line_w - spacing; if (line_w - spacing > jp_wrap) overflow = 1; line_w = 0; if (k + 1 < length) en_lines++; continue; }
        if (c >= 0x80) { line_w += cell + spacing; if (k + 1 < length) k++; continue; }
        line_w += adv_at(adv_tab, c, settex, index_table, w, h, cell, spacing);
    }
    if (line_w - spacing > en_max) en_max = line_w - spacing;
    if (line_w - spacing > jp_wrap) overflow = 1;
    if (overflow && jp_lines >= 2) {
        /* wrap at spaces; when the text needs more lines than the Japanese text had, the letters are squeezed (95 % ... 70 %) until it fits */
        int sq, lines = 0, drop_blank = jp_lines >= 5;
        for (sq = 100; sq >= 75; sq -= 5) {
            sMeasureSq = sq;
            lines = wrap_text(buffer, length, jp_wrap, spacing, settex, w, h, cell, index_table, drop_blank, out, &olen);
            if (lines <= jp_lines) break;
        }
        if (sq < 75) sq = 75;
        sMeasureSq = 100;
        if (olen > 0 && olen < size) {
            memset(buffer, 0, (size_t)size);
            memcpy(buffer, out, (size_t)olen);
            length = olen;
            en_lines = 1;
            for (k = 0; k < length; k++) if (buffer[k] == '\n') en_lines++;
            sSqueeze = sq;
        }
    }
    if (en_lines < jp_lines && en_lines >= 1 && jp_lines >= 3) *dy = (int)be32((unsigned)((jp_lines - en_lines) * line_h / 2));
    else if (jp_lines == 1 && en_lines == 1 && (box_w > 0 || jp_sp >= 8 || overflow || likebuf[0] || species_strict || move_name || slot_on)) {
        /* a single line: centred in its box (a label), left aligned when it was a name or a column title; when it does not fit, squeezed a little or drawn in
         * the next smaller letter sizes */
        int left, span, st = 0, sq = 100, hh = h, ww, center = (box_w > 0 || jp_sp >= 8);
        if (slot_on) { span = slot_avail; left = slot_right ? slot_edge - slot_avail : slot_edge; }
        else if (box_w > 0) { left = box_x; span = box_w; }
        else if (move_name && center) { span = MOVE_NAME_SPAN; left = x + jp_max / 2 - span / 2; }       /* a list: centred on the point the Japanese name is centred on */
        else { left = x; span = jp_max; }
        if (like_span > span && box_w <= 0 && !center) span = like_span;     /* a group of rows: all fitted in the same width */
        fit_line(buffer, length, span, spacing, index_table, settex, w, h, cell, tex2, w2, h2, cell2, tex3, w3, h3, cell3, &st, &sq, &hh);
        {   /* the group's most restrictive text sets the size of every text of the group */
            const char *like = likebuf[0] ? likebuf : NULL;
            int lst, lsq, lhh;
            if (!like && species_strict) { const LocEntry *we = widest_species(settex, w, h, cell, spacing, index_table); if (we) like = we->text; }
            if (!like && move_name) { const LocEntry *we = widest_move(settex, w, h, cell, spacing, index_table, slot_on ? slot_fit : MOVE_NAME_SPAN); if (we) like = we->text; }
            if (like) {
                fit_line(like, (int)strlen(like), slot_on ? slot_fit : (move_name && !slot_on && center) ? MOVE_NAME_SPAN : like_span > 0 ? like_span : span, spacing, index_table, settex, w, h, cell, tex2, w2, h2, cell2, tex3, w3, h3, cell3, &lst, &lsq, &lhh);
                if (lst > st || (lst == st && lsq < sq)) { st = lst; sq = lsq; hh = lhh; }
            }
        }
        if (st || sq < 100) {
            const unsigned char *t = st == 0 ? settex : st == 1 ? tex2 : tex3;
            int ws = st == 0 ? w : st == 1 ? w2 : w3, hs = st == 0 ? h : st == 1 ? h2 : h3, cs = st == 0 ? cell : st == 1 ? cell2 : cell3;
            sMeasureSq = sq;
            ww = line_width(buffer, length, t, ws, hs, cs, spacing, index_table);
            sMeasureSq = 100;
            sSqueeze = sq;
            if (st) { *smaller = (int)be32((unsigned)st); *dy = (int)be32((unsigned)((h - hh) / 2)); }
        } else ww = line_width(buffer, length, settex, w, h, cell, spacing, index_table);
        if (slot_on) *dx = (int)be32((unsigned)((slot_right ? slot_edge - ww : slot_edge) - x));
        else if (center) *dx = (int)be32((unsigned)(left + (span - ww) / 2 - x));
    }
    if (left_on) *dx = (int)be32((unsigned)(left_x - x));
    *squeeze = (int)be32((unsigned)sSqueeze);
    { static int nlog; if (nlog < 4000 && getenv("KYUJO_LOC_DEBUG")) { char m[200]; nlog++; snprintf(m, sizeof m, "loc: layout jp lines %d max %d (cell %d sp %d) en lines %d max %d overflow %d -> dx %d dy %d sm %d sq %d \"%.24s\"", jp_lines, jp_max, cell, jp_sp, en_lines, en_max, overflow, (int)be32((unsigned)*dx), (int)be32((unsigned)*dy), (int)be32((unsigned)*smaller), sSqueeze, buffer); host_log(m); } }
    return length;
}


/* A condensed copy of a font set's Latin glyphs, for a text that does not fit its box. The game draws a glyph as a texture rectangle copied texel by texel, which
 * cannot be narrowed; so the glyphs themselves are made narrower (a box filter over the columns, intensity and alpha apart) and Font_Printf lets the active font
 * set point at the copy for the length of that one text. The copy holds the glyphs the ASCII range uses (the highest index of the table plus one). Cached per
 * set and squeeze. Returns 1 and the texture, its glyph width and the cell advance of the copy. */
static size_t sCondUsed;

int HostLocCondense(const unsigned char *tex, int w, int h, int cell, int sq, const unsigned char *index_table, unsigned char **out_tex, int *out_w, int *out_cell)
{
    typedef struct { const unsigned char *src; int sq; unsigned char *dst; int w; } Cond;
    static Cond cache[48];
    static int next;
    int i, g, n = 0, nw, x, y;
    unsigned char *d;
    sq = sq / 5 * 5;                          /* steps of 5 %, rounded down (still fits): few distinct copies */
    if (sState <= 0 || !tex || !index_table || w < 8 || h < 8 || sq >= 100 || sq < 50) return 0;
    for (i = 0; i < 48; i++) if (cache[i].src == tex && cache[i].sq == sq) {
        *out_tex = (unsigned char *)(unsigned long)be32((unsigned)(unsigned long)cache[i].dst); *out_w = (int)be32((unsigned)w); *out_cell = (int)be32((unsigned)((cell * cache[i].w + w / 2) / w)); return 1; }
    n = 256;                                  /* the glyph index runs 0..255; the plane that follows them is copied below */
    for (i = 0; i < 5; i++) { int c = "gjpqy"[i]; fix_descender(c, (unsigned char *)tex + (long)index_table[c] * w * h, w, h); }       /* the tails first (see HostLocGlyph) */
    ensure_eacute((unsigned char *)tex, w, h, index_table);
    nw = (w * sq + 50) / 100;
    if (nw < 4) return 0;
    {
        /* The RDP follows only addresses inside the program image (rdp.c ram()), so the copies live in a static pool, not on the heap. A full pool starts over. */
        size_t need = ((size_t)(n + 1) * (size_t)w * (size_t)h + 63) & ~(size_t)63;
        if (need > sizeof sCondPool) return 0;
        if (sCondUsed + need > sizeof sCondPool) { sCondUsed = 0; memset(cache, 0, sizeof cache); if (getenv("KYUJO_LOC_DEBUG")) host_log("loc: condensed glyph pool full, starting over"); }
        d = sCondPool + sCondUsed; sCondUsed += need;
        memset(d, 0, need);
    }      /* same row width as the font set's own glyphs: the RDP reads rows with that stride; only the ink is condensed (left aligned) */
    for (g = 0; g < n; g++) {
        const unsigned char *src = tex + (long)g * w * h;
        unsigned char *dst = d + (long)g * w * h;
        for (y = 0; y < h; y++) for (x = 0; x < nw; x++) {
            double a0 = (double)x * w / nw, a1 = (double)(x + 1) * w / nw, wi = 0, wa = 0, wsum = 0;
            int sx;
            for (sx = (int)a0; sx < a1 && sx < w; sx++) {
                double lo = sx > a0 ? sx : a0, hi = sx + 1 < a1 ? sx + 1 : a1, wt = hi - lo;
                unsigned char t = src[y * w + sx];
                double al = (t & 15);
                if (wt <= 0) continue;
                wi += wt * al * (t >> 4); wa += wt * al; wsum += wt;      /* intensity weighted by alpha, so a blank column does not darken the letter */
            }
            if (wsum > 0 && wa > 0) {
                int al = (int)(wa / wsum + 0.5), in = (int)(wi / wa + 0.5);
                if (al > 15) al = 15; if (in > 15) in = 15;
                dst[y * w + x] = (unsigned char)((in << 4) | al);
            } else dst[y * w + x] = (unsigned char)((src[y * w + ((int)a0 < w ? (int)a0 : w - 1)] & 0xF0));
        }
    }
    if (getenv("KYUJO_LOC_DEBUG")) {
        char m[200]; int gi = index_table['E'], yy;
        snprintf(m, sizeof m, "loc: condense w %d h %d cell %d sq %d nw %d n %d idxE %d", w, h, cell, sq, nw, n, gi); host_log(m);
        for (yy = 0; yy < h && yy < 16; yy++) {
            char r[100]; int xx, k = 0;
            for (xx = 0; xx < w && k < 90; xx++) { unsigned char t = tex[(long)gi*w*h + yy*w + xx]; r[k++] = "0123456789abcdef"[t & 15]; }
            r[k++] = ' '; r[k++] = '|'; r[k++] = ' ';
            for (xx = 0; xx < w && k < 96; xx++) { unsigned char t = d[(long)gi*w*h + yy*w + xx]; r[k++] = "0123456789abcdef"[t & 15]; }
            r[k] = 0; host_log(r);
        }
    }
    memcpy(d + (long)n * w * h, tex + (long)n * w * h, (size_t)w * (size_t)h);       /* Font_DrawChar loads a second texture from just past glyph 255 (tile 1): same bytes */
    cache[next].src = tex; cache[next].sq = sq; cache[next].dst = d; cache[next].w = nw;       /* an old entry is overwritten; its memory stays (a few KB) */
    next = (next + 1) % 24;
    *out_tex = (unsigned char *)(unsigned long)be32((unsigned)(unsigned long)d); *out_w = (int)be32((unsigned)w); *out_cell = (int)be32((unsigned)((cell * nw + w / 2) / w));      /* game variables: big-endian */
    return 1;
}

/* Called when Font_Printf has drawn the text. */
void HostLocLayoutDone(void) { sSqueeze = 100; }

void host_loc_report(void)
{
    char m[160];
    if (sState <= 0) return;
    snprintf(m, sizeof m, "loc: strings shown so far: human %u, nintendo %u, ai %u", sUsed[SRC_HUMAN], sUsed[SRC_NINTENDO], sUsed[SRC_AI]);
    host_log(m);
}

/* The extra space between letters that the game asks for when it selects a font (Font_SetActive). Japanese labels use a wide one to fill a button with
 * two or three kana; Latin letters are proportional now and would be spread across the whole field, so the extra space is limited to one pixel. */
int HostLocSpacing(int spacing)
{
    if (!on()) return spacing;
    sSpacingReq = spacing;
    if (getenv("KYUJO_LOC_DEBUG")) {
        static unsigned char seen[256];
        if (!seen[spacing & 255]) { char m[80]; seen[spacing & 255] = 1; snprintf(m, sizeof m, "loc: font spacing %d requested", spacing); host_log(m); }
    }
    return spacing > 1 ? 1 : spacing;
}

/* ---- The GB Player's own menu (port patch 0037) ----
 * The menu a player opens with C-Up over the Game Boy screen is drawn from lists of kana tile numbers, one line per command. A line is looked up by the
 * MD5 of its tile bytes like any other text; only rows of the table whose id starts with "GB_" are used here (the tile numbers are not text, so a row
 * of the ordinary text must never match them). GB_MENU_TITLE and the help / question lines (GB_MENU_DESC*, GB_MENU_ASK*) are centred on the panel;
 * the items (GB_MENU_ITEM*) and the answers (GB_MENU_ANSWER*) keep the place of the Japanese line. The e of POKeMON is returned as byte 1, which
 * the drawing routine draws as e with an acute accent (the font has no such letter). A line without a row is drawn as it was (and, with loc_log=1,
 * its tile bytes are written to the log, so that the missing row can be made). */
const char *HostLocGbText(const unsigned char *glyphs, int count, int *center)
{
    static char text[160];
    static unsigned seen[64];
    static int nseen;
    LocEntry *e;
    char *q;
    *center = 0;
    if (!on() || count <= 0) return NULL;
    e = find_bytes((const char *)glyphs, (unsigned)count);
    if (!e || strncmp(e->id, "GB_", 3) != 0 || !e->len || e->len >= sizeof text) {
        if (sLog) {
            unsigned h = 2166136261u; int i, k;
            for (i = 0; i < count; i++) h = (h ^ glyphs[i]) * 16777619u;
            for (k = 0; k < nseen; k++) if (seen[k] == h) return NULL;
            if (nseen < 64) seen[nseen++] = h;
            { char m[200] = "loc: miss gb "; for (i = 0; i < count && i < 40; i++) { char t[8]; snprintf(t, sizeof t, "%02X ", glyphs[i]); strcat(m, t); } host_log(m); }
        }
        return NULL;
    }
    note_use(e);
    memcpy(text, e->text, (size_t)e->len + 1);
    q = strstr(text, "POKeMON");
    if (q) q[3] = 1;
    *center = strncmp(e->id, "GB_MENU_TITLE", 13) == 0 || strncmp(e->id, "GB_MENU_DESC", 12) == 0 || strncmp(e->id, "GB_MENU_ASK", 11) == 0;
    return text;
}
