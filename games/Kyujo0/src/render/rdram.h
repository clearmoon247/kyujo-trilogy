/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * rdram.h - how the renderer files (rdp.c, vi_out.c) turn a game address into a host pointer. HOST-side.
 *
 * In the native builds (Linux, Windows) the game runs in the same process; its RAM is one block and an address is an offset into it. In the sandboxed core (docs/switch-android-plan.md)
 * the renderer is compiled into the native shell (RDP_SHELL_NATIVE) and the game's memory is the WebAssembly module's linear memory: an address is an
 * offset into it. gRdpMem is the start of that memory; the shell sets it (shell/core/rdp_glue.c) before every call into the renderer.
 */
#ifndef RDRAM_H
#define RDRAM_H

#include <stdint.h>

#ifdef RDP_SHELL_NATIVE
extern uint8_t *gRdpMem;                       /* start of the core's memory */
extern uint32_t gRdpMemSize;                   /* its size in bytes */
unsigned long long host_now_ns(void);
void host_game_range_bounds(unsigned int *lo, unsigned int *hi);
int host_game_range_ok(unsigned int addr, unsigned int len);
extern uint32_t gRdpImage;                     /* the address of the console-RAM block (gMainImage) in the core's memory */
/* An address below 4 MB is a physical console address: an offset into the block. Above, it is an address in the core's own memory (the module's data is linked above 4 MB, see build_native.py). */
static inline uint8_t *rdram_ptr_shell(uint32_t a)
{
    uint32_t seg = a >> 29;
    if (seg == 4 || seg == 5) a &= 0x1FFFFFFFu;               /* a console address (KSEG0 / KSEG1) is reduced to the physical one, as host_range.c does */
    return gRdpMem + (uintptr_t)(a < 0x400000u ? gRdpImage + a : a);
}
#define RDRAM_PTR(a) rdram_ptr_shell((uint32_t)(a))
#else
#include "platform.h"
/* The native builds keep the console's RAM as the block gMainImage (tools/native/consolemap.py); a renderer address is a PHYSICAL console address, an
 * offset into it. */
extern uint8_t gMainImage[];
void host_game_range_bounds(unsigned int *lo, unsigned int *hi);
int host_game_range_ok(unsigned int addr, unsigned int len);
#define RDRAM_PTR(a) ((uint32_t)(a) < 0x400000u ? gMainImage + (uintptr_t)(a) : (uint8_t *)(uintptr_t)(a))   /* below 4 MB: console RAM; above: the program's own memory */
#endif

#endif
