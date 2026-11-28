/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_be.c - start-up reversal of initialised game data (see tools/native/be_memory.py, rule 2).
 *
 * Every game-side object file that has initialised data containing multi-byte values carries one small function (`__be_fix`) that
 * reverses those values in place, and a pointer to that function in a special section. This file finds all those pointers and
 * calls each function once.
 *
 * Finding them without a registry that the linker would have to complete:
 *   ELF (Linux)  : the section is called `be_fixups`; the linker provides __start_be_fixups / __stop_be_fixups.
 *   COFF (Windows): the sections are `.befix$a` (our begin marker), `.befix$m` (the entries), `.befix$z` (our end marker). The
 *                  linker sorts the part after `$` alphabetically, so the entries land between the two markers. This is the same
 *                  mechanism the C runtime uses for its start-up tables. tools/native/pe_check.py verifies it on the finished .exe.
 * Only object files that are actually linked contribute, which matters for the libultra archive (members are pulled in on demand).
 */
#include <stdio.h>
#include <stdlib.h>
#include "platform.h"

typedef void (*be_fix_fn)(void);

#if defined(_WIN32)
static const be_fix_fn be_begin __attribute__((section(".befix$a"), used)) = 0;
static const be_fix_fn be_end __attribute__((section(".befix$z"), used)) = 0;
#define BE_FIRST (&be_begin + 1)
#define BE_LIMIT (&be_end)
#elif defined(__wasm__)
/* WebAssembly: wasm-ld makes no __start_/__stop_ symbols. src/platform/wasm_markers/be_begin.c and be_end.c are linked first and last; the
 * sections called `be_fixups` are joined in link order, so the entries lie between the two markers (checked by tools/native/wasm_check.py). */
extern const be_fix_fn gBeFixupsBegin, gBeFixupsEnd;
#define BE_FIRST (&gBeFixupsBegin + 1)
#define BE_LIMIT (&gBeFixupsEnd)
#else
extern const be_fix_fn __start_be_fixups[] __attribute__((weak));
extern const be_fix_fn __stop_be_fixups[] __attribute__((weak));
#define BE_FIRST __start_be_fixups
#define BE_LIMIT __stop_be_fixups
#endif

unsigned int host_swap_game_data(void)
{
    static int done;
    static unsigned int count;
    const be_fix_fn *p;

    if (done) {
        return count;                    /* reversing twice would restore the host's order: never do it */
    }
    done = 1;
    if (BE_FIRST == 0) {                 /* no game object carries data (possible in tiny tests) */
        return 0;
    }
    for (p = BE_FIRST; p < BE_LIMIT; p++) {
        if (*p) {                        /* the linker may pad the section with zeros */
            (*p)();
            count++;
        }
    }
    return count;
}


/* ------------------------------------------------------------------------------------------------------------------------------------
 * The console's memory (tools/native/consolemap.py, be_memory.py rule 8).
 *
 * The game's RAM is the native block gMainImage (the console without Expansion Pak: 4 MB at 0x80000000), generated in gen/abs_symbols.S. Game memory
 * holds addresses in their CONSOLE form. Every conversion of an integer to a pointer in game code calls HostI2P, every pointer to integer HostP2I.
 *   console RAM, KSEG0 (0x80000000..0x803FFFFF) and its uncached mirror KSEG1 (0xA0000000..): the place in the block;
 *   code-overlay space (0x81000000..0x8FFFFFFF): where the console LINKED an overlay. The game's loader put the overlay somewhere in RAM and wrote
 *     that into its own table gFragments (src/memmap.c); the address is resolved through it, so it works for code compiled from the decomp (which
 *     names the overlay's variables by their link addresses) exactly as the relocated machine code did on the console. An overlay that is not
 *     loaded gives the address unchanged, which faults when dereferenced;
 *   anything else (a native function, a small number, NULL, a segment address) passes through unchanged.
 * The values P2I returns for memory inside the block are console RAM addresses, so a game that masks one with 0x1FFFFFFF gets the physical address
 * (host_phys_ptr below) the hardware models use.
 * ------------------------------------------------------------------------------------------------------------------------------------ */
extern const unsigned int gHostImageBase, gHostImageBytes, gHostFragmentTableOffset;
extern unsigned char gMainImage[];

void *HostI2P(unsigned int a)
{
    unsigned int off = a - gHostImageBase;
    if (off <= gHostImageBytes) return gMainImage + off;                         /* <=: the end of RAM is a valid end pointer (the pool's) */
    off = a - 0xA0000000u;
    if (off <= gHostImageBytes) return gMainImage + off;
    if (a - 0x81000000u < 0x0F000000u) {
        const unsigned char *e = gMainImage + gHostFragmentTableOffset + (((a >> 20) & 0xFFu) - 0x10u) * 8u;       /* gFragments[slot].vaddr, big-endian */
        unsigned int base = ((unsigned int)e[0] << 24) | ((unsigned int)e[1] << 16) | ((unsigned int)e[2] << 8) | e[3];
        if (base - gHostImageBase < gHostImageBytes) return gMainImage + (base - gHostImageBase) + (a & 0xFFFFFu);
    }
    if (a - 0x81000000u < 0x0F000000u && getenv("KYUJO_I2P_DEBUG")) {
        static int n; unsigned int i;
        if (n++ < 3) {
            fprintf(stderr, "I2P: unmapped overlay address %08X (slot 0x%X)\n", a, (a >> 20) & 0xFFu);
            for (i = 0; i < 40; i++) { const unsigned char *e = gMainImage + gHostFragmentTableOffset + i * 8u; fprintf(stderr, "  gFragments[%u] = %02X%02X%02X%02X %02X%02X%02X%02X\n", i, e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]); }
        }
    }
    return (void *)(unsigned long)a;
}

unsigned int HostP2I(const void *p)
{
    unsigned long off = (unsigned long)p - (unsigned long)gMainImage;
    if (off <= gHostImageBytes) return gHostImageBase + (unsigned int)off;
    return (unsigned int)(unsigned long)p;
}

unsigned int HostConsoleToNative(unsigned int a)
{
    return (unsigned int)(unsigned long)HostI2P(a);
}
