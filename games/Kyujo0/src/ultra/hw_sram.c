/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * hw_sram.c - the cartridge's battery-backed SRAM (the Japanese original saves there; the sequel used a flash chip, hw_flash.c).
 *
 * The chip is 32 KiB (256 kbit) at cartridge address 0x08000000, the size libultra's osPfs-free SRAM routines address. The game reads and writes it only
 * with PI DMA (osEPiStartDma / osPiStartDma with the SRAM handle), so the model is a byte array with two DMA directions. It lives in the save
 * file (host_save.c) and is written back after every DMA to the chip. A missing or short file means a blank chip: all zero.
 */
#include "platform.h"
#include "hw_internal.h"

#define SRAM_BASE  0x08000000u
#define SRAM_BYTES 0x8000u

static unsigned char sArray[SRAM_BYTES];
static int sLoaded;

static void ensure_loaded(void)
{
    if (sLoaded) return;
    sLoaded = 1;
    if (host_save_load(sArray, SRAM_BYTES) != SRAM_BYTES) {
        unsigned int i;
        for (i = 0; i < SRAM_BYTES; i++) sArray[i] = 0;
    }
}

int sram_owns(u32 a)
{
    return a >= SRAM_BASE && a < SRAM_BASE + SRAM_BYTES;
}

void sram_dma_to_dram(u32 a, void *dst, u32 len)
{
    unsigned char *d = (unsigned char *)dst;
    u32 i, off = a - SRAM_BASE;
    ensure_loaded();
    if (off + len > SRAM_BYTES) host_fatal("SRAM DMA read past the end of the chip");
    for (i = 0; i < len; i++) d[i] = sArray[off + i];
}

void sram_dma_from_dram(u32 a, const void *src, u32 len)
{
    const unsigned char *s = (const unsigned char *)src;
    u32 i, off = a - SRAM_BASE;
    ensure_loaded();
    if (off + len > SRAM_BYTES) host_fatal("SRAM DMA write past the end of the chip");
    for (i = 0; i < len; i++) sArray[off + i] = s[i];
    host_save_store(sArray, SRAM_BYTES);
}
