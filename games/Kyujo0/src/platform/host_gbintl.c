/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_gbintl.c - lets the Japanese Stadium (game code CPSJ, "Zero") use an international (English) Pokemon Red, Blue, Yellow or Green cartridge.
 * It is the opposite of host_gbjp.c (a Japanese Green for the international Stadium).
 *
 * THE PROBLEM. Zero knows only the Japanese cartridges. An English one differs in four ways:
 *   1. The ROM header. Zero's emulator (GB Player) accepts a cartridge only if its title, licensee, ROM size and DESTINATION CODE match a table of the
 *      four Japanese games (destination 0, Red/Green/Blue 512 KiB). An English one has destination 1 and 1 MiB. Port patch 0025 asks gbintl_identify.
 *   2. The emulator streams ROM banks from lists built for particular Japanese ROM revisions; for any other cartridge it copies the whole ROM. Patch 0025
 *      selects that path for an English cartridge.
 *   3. The save layout. Zero reads the save the way the Japanese games write it (decomp src/gb_data.h, VERSION_JP): names of 6 bytes, 30 Pokemon in a
 *      box, 8 boxes, kana codes. An English cartridge writes names of 11 bytes, 20 Pokemon in a box, 12 boxes and Latin letters.
 *   4. The Game Boy game itself (GB Player) must still run on the REAL English save.
 * WHAT THIS FILE DOES (all on the host side):
 *   - gbintl_identify: what the emulator's identification routine asks (patch 0025).
 *   - gbintl_save_to_jp_layout: builds a Japanese-layout copy ("view") of the English save RAM. host_gbpak.c serves the view to Zero's own save code (player
 *     name, party, boxes, Pokedex, bag) and the real save RAM to the Game Boy emulator (which tells which it is: __osHostGbPakRawRam, patch 0025).
 *   - gbintl_bind_table / gbintl_name_to_jp: names. Zero turns the Game Boy codes of a name into EUC-JP through a table of 256 entries; Latin letters
 *     appear in it as full-width letters. The few letters the table does not have (O, P, W, X, Y ...) get codes of their own in entries it leaves unused.
 *     A name has room for 5 characters in the Japanese layout (6 bytes with the terminator): a longer name is cut to its first 5 characters in the view
 *     (the real save is not changed). Lower-case letters too get codes of their own (the full-width lower-case EUC values, which the Japanese font does not have; host_loc.c
 *     draws every full-width Latin letter as an ordinary proportional ASCII letter, so names are spaced like western text).
 *
 * WHERE THE LAYOUTS COME FROM. The same sources as host_gbjp.c: the decomp's VERSION_JP and international branches of src/gb_data.h and
 * src/pokemon_stats.c, and real saves (Red, Blue, Yellow, Green international; Midori Japanese): the main-data checksum of each is valid in the
 * layout used here (0xFF minus the sum of the bytes from the name to the checksum byte).
 *
 * WHAT IS NOT CONVERTED (Zero does not read it): the Hall of Fame and the rest of the save. Pokemon records (33 bytes) are identical in both layouts.
 * LIMITS: Zero's own writes into the view (registering a team, moving Pokemon between the cartridge and the Stadium) are not stored in the English
 * save: that would need the reverse conversion with a name that fits 5 characters; see the port plan. Nothing the Stadium writes reaches the cartridge.
 *
 * HOST-side file, standard C only.
 */
#include <string.h>
#include <stdlib.h>

#include "host_gbintl.h"

/* ---- the layouts (offsets are inside the save RAM; "rel" = relative to the start of the main data block) ------------------------------ */
#define MAIN_BASE      0x2580
#define NAME_REL       0x18
#define JP_NAME_LEN    6
#define US_NAME_LEN    11

#define JP_RIVAL_REL   0x71
#define US_RIVAL_REL   0x76
/* (jp start, length, us start): the same pieces as host_gbjp.c, read the other way round */
static const struct { unsigned jp, len, us; } kCopy[] = {
    { 0x000, 0x018, 0x000 },
    { 0x01E, 0x053, 0x023 },
    { 0x077, 0x49D, 0x081 },
    { 0x514, 0x441, 0x51E },
};
#define JP_PARTY_REL   0x955
#define US_PARTY_REL   0x9AC
#define JP_CURBOX_REL  0xAAD
#define US_CURBOX_REL  0xB40
#define JP_CSUM_REL    0x1014
#define US_CSUM_REL    0x0FA3
#define JP_BOXNUM_REL  0x2C2
#define US_BOXNUM_REL  0x2CC

#define PARTY_RECORDS  0x008
#define PARTY_RECSIZE  0x2C
#define JP_PARTY_OT    0x110
#define JP_PARTY_NICK  0x134
#define US_PARTY_OT    0x110
#define US_PARTY_NICK  0x152

#define MON_SIZE       33
#define JP_BOX_MONS    30
#define US_BOX_MONS    20
#define JP_BOX_RECORDS 0x20
#define JP_BOX_OT      0x3FE
#define JP_BOX_NICK    0x4B2
#define JP_BOX_SIZE    0x566
#define US_BOX_RECORDS 0x16
#define US_BOX_OT      0x2AA
#define US_BOX_NICK    0x386
#define US_BOX_SIZE    0x462
#define JP_BOXES       8
#define US_BOXES       12
#define BANK0          0x4000
#define BANK1          0x6000
#define JP_BOXES_PER_BANK 4
#define US_BOXES_PER_BANK 6

/* ---- the ROM ---------------------------------------------------------------------------------------------------------------------------- */

static unsigned char header_checksum(const unsigned char *rom)
{
    unsigned char x = 0;
    unsigned i;
    for (i = 0x134; i <= 0x14C; i++) x = (unsigned char)(x - rom[i] - 1);
    return x;
}

static int title_game(const unsigned char *title)
{
    static const struct { const char *name; int game; } k[] = { { "POKEMON RED", 1 }, { "POKEMON GREEN", 2 }, { "POKEMON BLUE", 3 }, { "POKEMON YELLOW", 4 } };
    unsigned i;
    for (i = 0; i < sizeof k / sizeof k[0]; i++) {
        size_t n = strlen(k[i].name);
        unsigned j;
        if (memcmp(title, k[i].name, n) != 0) continue;
        for (j = (unsigned)n; j < 15; j++) if (title[j] != 0) break;             /* the padding: zeros (Yellow keeps the colour flag in the 16th byte) */
        if (j >= 15) return k[i].game;
    }
    return 0;
}

int gbintl_is_supported_rom(const unsigned char *rom, unsigned long size)
{
    if (size != 0x100000UL) return 0;
    if (!title_game(rom + 0x134)) return 0;
    if (rom[0x14A] != 1) return 0;                              /* not Japan */
    if (rom[0x148] != 0x05 || rom[0x149] != 0x03) return 0;     /* 1 MiB, 32 KiB RAM */
    return header_checksum(rom) == rom[0x14D];
}

int gbintl_identify(const unsigned char *title, const unsigned char *hdr)
{
    int g = title_game(title);
    if (!g) return 0;
    if (hdr[6] != 1 || hdr[4] != 0x05 || hdr[5] != 0x03) return 0;
    return g;
}

/* ---- names ------------------------------------------------------------------------------------------------------------------------------ */

static int (*sLookup)(const char *, unsigned char *, int);
static unsigned short sVal[256];        /* the table as bound: code -> EUC-JP */
static unsigned short sCode[128];       /* ASCII (and 1 = male sign, 2 = female sign) -> the code of Zero's table that shows it; 0 = none */
static int sBound;

/* The international Game Boy text codes -> ASCII; 1 = male sign, 2 = female sign. Lower case has codes of its own (full-width lower-case values that host_loc.c turns into plain ASCII letters). */
static char us_ascii(unsigned char c)
{
    if (c >= 0x80 && c <= 0x99) return (char)('A' + (c - 0x80));
    if (c >= 0xA0 && c <= 0xB9) return (char)('a' + (c - 0xA0));            /* lower case: Zero's table has no entry for it, a private code is bound (gbintl_bind_table) */
    if (c >= 0xF6 && c <= 0xFF) return (char)('0' + (c - 0xF6));
    switch (c) {
    case 0x7F: return ' ';
    case 0xE3: return '-';
    case 0xE8: return '.';
    case 0xE7: return '!';
    case 0xE6: return '?';
    case 0xF4: return ',';
    case 0xE0: return '\'';
    case 0xEF: return 1;
    case 0xF5: return 2;
    case 0xBA: return 'E';                                                    /* e with acute */
    case 0x9A: return '(';
    case 0x9B: return ')';
    case 0x9C: return ':';
    default:   return '?';
    }
}

/* The EUC-JP value that shows an ASCII character. */
static unsigned short euc_of(char c)
{
    if (c >= 'A' && c <= 'Z') return (unsigned short)(0xA3C1 + (c - 'A'));
    if (c >= 'a' && c <= 'z') return (unsigned short)(0xA3E1 + (c - 'a'));     /* shown as plain letters by host_loc.c, which turns full-width Latin into ASCII */
    if (c >= '0' && c <= '9') return (unsigned short)(0xA3B0 + (c - '0'));
    switch (c) {
    case ' ':  return 0xA1A1;
    case '-':  return 0xA1DD;
    case '.':  return 0xA1A5;
    case ',':  return 0xA1A4;
    case '!':  return 0xA1AA;
    case '?':  return 0xA1A9;
    case '\'': return 0xA1C7;
    case '(':  return 0xA1CA;
    case ')':  return 0xA1CB;
    case ':':  return 0xA1A7;
    case 1:    return 0xA1E9;                                                 /* male sign */
    case 2:    return 0xA1EA;                                                 /* female sign */
    default:   return 0;
    }
}

void gbintl_bind_table(unsigned char *table)
{
    static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.,!?'():\x01\x02" "abcdefghijklmnopqrstuvwxyz";
    unsigned short val[256];
    int i, next_free = 1;
    const char *c;
    for (i = 0; i < 256; i++) val[i] = (unsigned short)((table[2 * i] << 8) | table[2 * i + 1]);
    memcpy(sVal, val, sizeof sVal);
    memset(sCode, 0, sizeof sCode);
    for (c = kChars; *c; c++) {
        unsigned short e = euc_of(*c);
        int code = -1;
        if (*c == ' ') { sCode[(int)' '] = 0x7F; continue; }                  /* the game's own code for a space */
        for (i = 0; i < 256; i++) if (val[i] == e && i != 0x50 && i != 0x7F) { code = i; break; }
        if (code < 0) {                                                       /* not in the table: take an unused entry (it shows a space) */
            while (next_free < 256 && !(val[next_free] == 0xA1A1 && next_free != 0x50 && next_free != 0x7F)) next_free++;
            if (next_free >= 256) continue;
            code = next_free;
            val[code] = e;
            table[2 * code] = (unsigned char)(e >> 8);
            table[2 * code + 1] = (unsigned char)(e & 0xFF);
        }
        sCode[(int)*c] = (unsigned short)code;
    }
    memcpy(sVal, val, sizeof sVal);
    sBound = 1;
}

void gbintl_set_species_lookup(int (*lookup)(const char *norm, unsigned char *euc, int cap)) { sLookup = lookup; }

void gbintl_name_to_jp(const unsigned char *us11, unsigned char *jp6)
{
    int i, n = 0;
    memset(jp6, 0, JP_NAME_LEN);
    for (i = 0; i < US_NAME_LEN && us11[i] != 0x50 && n < JP_NAME_LEN - 1; i++) {
        char a = us_ascii(us11[i]);
        unsigned short code = sBound ? sCode[(int)a] : 0;
        if (!code) code = sBound ? sCode[(int)'?'] : 0x7F;
        jp6[n++] = (unsigned char)code;
    }
    jp6[n] = 0x50;
}

void gbintl_nick_to_jp(const unsigned char *us11, unsigned char *jp6)
{
    char norm[16];
    unsigned char euc[64];
    int i, n = 0, len, k, out = 0;
    unsigned char res[JP_NAME_LEN];
    if (sLookup && sBound) {
        for (i = 0; i < US_NAME_LEN && us11[i] != 0x50; i++) {
            char a = us_ascii(us11[i]);
            if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
            if ((a >= 'A' && a <= 'Z') || (a >= '0' && a <= '9')) { if (n < 15) norm[n++] = a; }
            else if (a == 1) { if (n < 15) norm[n++] = 'M'; }                 /* NIDORAN with the male sign: its English name is NIDORAN-M in the table */
            else if (a == 2) { if (n < 15) norm[n++] = 'F'; }
        }
        norm[n] = 0;
        len = n ? sLookup(norm, euc, (int)sizeof euc) : 0;
        if (len >= 2 && (len & 1) == 0 && len / 2 < JP_NAME_LEN) {
            for (k = 0; k < len; k += 2) {
                unsigned short e = (unsigned short)((euc[k] << 8) | euc[k + 1]);
                int code = -1;
                for (i = 0x80; i < 256; i++) if (sVal[i] == e) { code = i; break; }       /* kana first: they have the codes from 0x80 on */
                if (code < 0) for (i = 1; i < 0x80; i++) if (sVal[i] == e && i != 0x50 && i != 0x7F) { code = i; break; }
                if (code < 0) break;
                res[out++] = (unsigned char)code;
            }
            if (out * 2 == len) {
                memset(jp6, 0, JP_NAME_LEN);
                memcpy(jp6, res, (size_t)out);
                jp6[out] = 0x50;
                return;
            }
        }
    }
    gbintl_name_to_jp(us11, jp6);
}

/* ---- the save --------------------------------------------------------------------------------------------------------------------------- */

/* The same rule as the games' own: the name has a 0x50 terminator and the bytes from the name to the checksum byte, that byte included, add up to 0xFF. */
static int us_main_valid(const unsigned char *main)
{
    unsigned i, sum = 0;
    int marker = 0;
    for (i = 0; i < US_NAME_LEN; i++) if (main[NAME_REL + i] == 0x50) marker = 1;
    if (!marker) return 0;
    for (i = NAME_REL; i <= US_CSUM_REL; i++) sum += main[i];
    return (sum & 0xFF) == 0xFF;
}

typedef struct {
    unsigned char species;
    unsigned char record[MON_SIZE];
    unsigned char ot[US_NAME_LEN];
    unsigned char nick[US_NAME_LEN];
} PackedMon;

static void collect_box(const unsigned char *box, PackedMon *list, int *count)
{
    int n = box[0], k;
    if (n > US_BOX_MONS) n = US_BOX_MONS;
    for (k = 0; k < n && *count < US_BOXES * US_BOX_MONS; k++) {
        PackedMon *m = &list[(*count)++];
        m->species = box[1 + k];
        memcpy(m->record, box + US_BOX_RECORDS + k * MON_SIZE, MON_SIZE);
        memcpy(m->ot, box + US_BOX_OT + k * US_NAME_LEN, US_NAME_LEN);
        memcpy(m->nick, box + US_BOX_NICK + k * US_NAME_LEN, US_NAME_LEN);
    }
}

static void write_jp_box(unsigned char *box, const PackedMon *list, int first, int n)
{
    int k;
    memset(box, 0, JP_BOX_SIZE);
    box[0] = (unsigned char)n;
    memset(box + 1, 0xFF, JP_BOX_MONS + 1);
    for (k = 0; k < n; k++) {
        const PackedMon *m = &list[first + k];
        box[1 + k] = m->species;
        memcpy(box + JP_BOX_RECORDS + k * MON_SIZE, m->record, MON_SIZE);
        gbintl_name_to_jp(m->ot, box + JP_BOX_OT + k * JP_NAME_LEN);
        gbintl_nick_to_jp(m->nick, box + JP_BOX_NICK + k * JP_NAME_LEN);
    }
}

int gbintl_save_to_jp_layout(const unsigned char *us, unsigned char *view)
{
    const unsigned char *um = us + MAIN_BASE;
    unsigned char *jm = view + MAIN_BASE;
    PackedMon *list;
    int count = 0, i, m, boxes_in_use;
    unsigned sum;

    memset(view, 0xFF, GBINTL_SRAM_SIZE);
    if (!us_main_valid(um)) return 0;
    list = (PackedMon *)calloc(US_BOXES * US_BOX_MONS, sizeof *list);
    if (!list) return 0;
    memset(view, 0, GBINTL_SRAM_SIZE);

    for (i = 0; i < (int)(sizeof kCopy / sizeof kCopy[0]); i++) memcpy(jm + kCopy[i].jp, um + kCopy[i].us, kCopy[i].len);
    gbintl_name_to_jp(um + NAME_REL, jm + NAME_REL);
    gbintl_name_to_jp(um + US_RIVAL_REL, jm + JP_RIVAL_REL);

    {
        const unsigned char *upar = um + US_PARTY_REL;
        unsigned char *jpar = jm + JP_PARTY_REL;
        int n = upar[0];
        if (n > 6) n = 6;
        memcpy(jpar, upar, PARTY_RECORDS + 6 * PARTY_RECSIZE);
        jpar[0] = (unsigned char)n;
        for (i = 0; i < 6; i++) {
            gbintl_name_to_jp(upar + US_PARTY_OT + i * US_NAME_LEN, jpar + JP_PARTY_OT + i * JP_NAME_LEN);
            gbintl_nick_to_jp(upar + US_PARTY_NICK + i * US_NAME_LEN, jpar + JP_PARTY_NICK + i * JP_NAME_LEN);
        }
    }

    /* boxes: 12 boxes of 20 (international) become 8 boxes of 30: the Pokemon are listed in box order and dealt out 30 to a box; all 240 places fit */
    boxes_in_use = (um[US_BOXNUM_REL] & 0x80) != 0;
    if (boxes_in_use) {
        int cur = um[US_BOXNUM_REL] & 0x7F;
        for (i = 0; i < US_BOXES; i++) {
            const unsigned char *box = (i == cur) ? um + US_CURBOX_REL
                                     : us + ((i < US_BOXES_PER_BANK) ? BANK0 : BANK1) + (i % US_BOXES_PER_BANK) * US_BOX_SIZE;
            collect_box(box, list, &count);
        }
        jm[JP_BOXNUM_REL] = 0x80 | 0;
    } else {
        jm[JP_BOXNUM_REL] = um[US_BOXNUM_REL];
    }
    for (m = 0; m < JP_BOXES; m++) {
        int first = m * JP_BOX_MONS, n = count - first;
        unsigned char *bank_box = view + ((m < JP_BOXES_PER_BANK) ? BANK0 : BANK1) + (m % JP_BOXES_PER_BANK) * JP_BOX_SIZE;
        if (n < 0) n = 0;
        if (n > JP_BOX_MONS) n = JP_BOX_MONS;
        write_jp_box(bank_box, list, first, n);
        if (m == 0) memcpy(jm + JP_CURBOX_REL, bank_box, JP_BOX_SIZE);
    }
    free(list);

    sum = 0;
    for (i = NAME_REL; i < JP_CSUM_REL; i++) sum += jm[i];
    jm[JP_CSUM_REL] = (unsigned char)(0xFF - (sum & 0xFF));
    return 1;
}
