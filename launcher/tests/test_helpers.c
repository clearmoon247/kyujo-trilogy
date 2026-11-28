/* SPDX-License-Identifier: GPL-3.0-only */
/* Checks of the launcher's helpers that need no game file: SHA-1, byte orders, paths, file kinds. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/trilogy.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    char hex[41], tmp[TRI_PATH];
#ifndef _WIN32
    char p[TRI_PATH];
#endif
    static uint8_t big[1000000];
    FILE *f;
    RomFile r;
    uint8_t buf[8];

    sha1_buffer("abc", 3, hex);
    CHECK(strcmp(hex, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0);
    sha1_buffer("", 0, hex);
    CHECK(strcmp(hex, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0);
    memset(big, 'a', sizeof big);                      /* FIPS 180-2 long vector: one million 'a' */
    sha1_buffer(big, sizeof big, hex);
    CHECK(strcmp(hex, "34aa973cd4c4daa4f61eeb2bdbad27316534016f") == 0);

#ifndef _WIN32
    path_parent("/home/user/roms/a.z64", p, sizeof p); CHECK(strcmp(p, "/home/user/roms") == 0);
    path_parent("/home", p, sizeof p); CHECK(strcmp(p, "/") == 0);
    path_join(p, sizeof p, "/a/", "b"); CHECK(strcmp(p, "/a/b") == 0);
#endif
    CHECK(strcmp(path_base("x/y\\z.n64"), "z.n64") == 0);
    CHECK(rom_name_plausible("Game.Z64") && rom_name_plausible("g.v64") && !rom_name_plausible("g.gb"));

    /* the three byte orders read back the same .z64 bytes */
    snprintf(tmp, sizeof tmp, "trilogy-test-%d.v64", (int)rand());
    f = fopen(tmp, "wb");
    if (f) {
        static const uint8_t v64[8] = { 0x37, 0x80, 0x40, 0x12, 0x22, 0x11, 0x44, 0x33 };
        fwrite(v64, 1, 8, f); fclose(f);
        CHECK(rom_open(&r, tmp) && r.swap == 1);
        CHECK(rom_read(&r, 0, buf, 8) && buf[0] == 0x80 && buf[1] == 0x37 && buf[4] == 0x11 && buf[7] == 0x44);
        CHECK(rom_read(&r, 5, buf, 2) && buf[0] == 0x22 && buf[1] == 0x33);
        rom_close(&r);
        CHECK(rom_identify(tmp).kind == ROM_UNKNOWN);
        remove(tmp);
    }
    f = fopen(tmp, "wb");
    if (f) { fputs("not a game", f); fclose(f); CHECK(rom_identify(tmp).kind == ROM_NOT_N64); remove(tmp); }

    if (fails) { fprintf(stderr, "%d check(s) failed\n", fails); return 1; }
    printf("all launcher helper checks passed\n");
    return 0;
}
