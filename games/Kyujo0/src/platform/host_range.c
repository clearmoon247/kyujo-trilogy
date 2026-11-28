/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_range.c - which addresses the hardware models may follow, and what they point to (host_game_range_ok, host_phys_ptr; platform.h).
 *
 * The RCP is given "physical" addresses. Two kinds reach it:
 *   - an offset in the console's RAM (below 4 MB): the game passed a pointer into the memory block gMainImage (host_be.c), as osVirtualToPhysical
 *     (a console address with the top bits dropped), or masked itself; a console address (0x80xxxxxx / 0xA0xxxxxx) is accepted too and masked;
 *   - the native address of memory the program owns that is not in the block (a library's own buffer that the decomp does not name by an address,
 *     a thread's stack): osVirtualToPhysical cannot translate it, so it is returned unchanged (__osProbeTLB in src/game_asm/jp_asm.c). These lie in
 *     the program's image, which targets.py links ABOVE the console's 4 MB so that the two kinds never overlap.
 * If an address is garbage (found with the bounds-checking build: texture addresses 0x6150, 0xFFFFFF, 0xFFDB4B) the console would have read some
 * wrapped-around RDRAM; here it would crash the program. Asking host_game_range_ok first lets the caller skip the access and report it.
 *
 * How the image is found (not with the linker's `_end`/`__executable_start`: the stub generator, tools/native/gen_platform_symbols.py,
 * turns such "undefined" names into placeholder variables, so they would hold nonsense - found the hard way):
 *   Linux   - dl_iterate_phdr lists the program headers of the running program; the PT_LOAD segments span the image.
 *   Windows - the PE header of the running program: base address and SizeOfImage. UNVERIFIED: never run on Windows.
 */
#include <stdint.h>
#include <stdlib.h>

#include "platform.h"

#ifdef _WIN32
#include <windows.h>

static void image_bounds(uint32_t *start, uint32_t *end)
{
    const unsigned char *base = (const unsigned char *)GetModuleHandleA(NULL);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    *start = (uint32_t)(UINT_PTR)base;
    *end = (uint32_t)((UINT_PTR)base + nt->OptionalHeader.SizeOfImage);
}
#elif defined(__wasm__)
/* WebAssembly: the game's memory is the module's linear memory from the start of its data to the end of its static data (wasm-ld defines these
 * two symbols itself; the stub generator is not involved on this target). */
extern unsigned char __global_base, __heap_base;

static void image_bounds(uint32_t *start, uint32_t *end)
{
    *start = (uint32_t)(uintptr_t)&__global_base;
    *end = (uint32_t)(uintptr_t)&__heap_base;
}
#else
#define _GNU_SOURCE
#include <link.h>

struct Bounds { uintptr_t lo, hi; int found; };

/* Called once for the program itself (the first object; a static program has no others). */
static int phdr_callback(struct dl_phdr_info *info, size_t size, void *arg)
{
    struct Bounds *b = (struct Bounds *)arg;
    unsigned i;
    (void)size;
    if (b->found) return 1;
    for (i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        uintptr_t lo, hi;
        if (ph->p_type != PT_LOAD) continue;
        lo = info->dlpi_addr + ph->p_vaddr;
        hi = lo + ph->p_memsz;
        if (!b->found || lo < b->lo) b->lo = lo;
        if (!b->found || hi > b->hi) b->hi = hi;
        b->found = 1;
    }
    return 1;                                          /* stop after the first object */
}

static void image_bounds(uint32_t *start, uint32_t *end)
{
    struct Bounds b = { 0, 0, 0 };
    dl_iterate_phdr(phdr_callback, &b);
    *start = (uint32_t)b.lo;
    *end = (uint32_t)b.hi;                             /* if nothing was found both are 0 and every range is refused: loud, not silent */
}
#endif

extern unsigned char gMainImage[];

#define RAM_BYTES 0x400000u

static unsigned int ram_form(unsigned int a)
{
    unsigned int seg = a >> 29;
    return (seg == 4 || seg == 5) ? (a & 0x1FFFFFFFu) : a;     /* KSEG0 / KSEG1 console address -> physical */
}

int host_game_range_ok(unsigned int addr, unsigned int len)
{
    static uint32_t lo, hi;                            /* looked up on first use (from several threads, but the result is always the same) */
    unsigned int a = ram_form(addr);
    if (a < RAM_BYTES) return len <= RAM_BYTES - a;
    if (!hi) image_bounds(&lo, &hi);
    return len <= hi - lo && a >= lo && a <= hi - len;
}

unsigned char *host_phys_ptr(unsigned int addr)
{
    unsigned int a = ram_form(addr);
    return a < RAM_BYTES ? gMainImage + a : (unsigned char *)(uintptr_t)a;
}

/* The program image's address range, for callers that check many small ranges inline. lo == hi == 0 means "unknown": every range is refused. */
void host_game_range_bounds(unsigned int *lo, unsigned int *hi)
{
    uint32_t a = 0, b = 0;
    image_bounds(&a, &b);
    *lo = a;
    *hi = b;
}

int host_env_flag(const char *name)
{
    const char *e = getenv(name);
    return e && e[0] == '1';
}

/* Util_ConvertAddrToVirtAddr (port patch 0014): is this number a function pointer? In the WebAssembly build a function pointer is an index into the function
 * table (about 5200 entries; the bound leaves room), which is below every address a game object can have in the console's RAM (the first 32 KiB hold the
 * exception vectors and the program's code). Everywhere else function pointers are real addresses of the image window. */
int HostIsCodeIndex(uintptr_t addr)
{
#ifdef __wasm__
    return addr >= 0x40 && addr < 0x2000;
#else
    (void)addr;
    return 0;
#endif
}
