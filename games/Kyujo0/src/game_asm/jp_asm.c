/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * jp_asm.c - C versions of hand-written assembly functions of the Japanese original's main program that have no C source in the decomp
 * (they are assembled from the original's bytes). Each entry says what the instructions at that address do; they were read from the
 * player's ROM with a disassembler and are described here in words, nothing of them is copied.
 *
 * GAME-side code (compiled through tools/native/be_memory.py).
 */
void Yay0_Decompress(void *src, void *dst);

/* 0x80048010: the "audio" Yay0 decoder. Same instruction pattern as Yay0_Decompress (header words at +4 and +8, link and chunk streams):
 * the same decoder under another name. */
void D_80048010(void *src, void *dst)
{
    Yay0_Decompress(src, dst);
}

/* 0x800093C0: one instruction, `mtc0 $a0, $18` (write the CPU's watchpoint register), then return. Only the debugger uses the register. */
void func_800093C0(void *watchpoint)
{
    (void)watchpoint;
}

/* libultra's __osProbeTLB (assembly in libultra): looks an address up in the CPU's TLB; osVirtualToPhysical calls it for an address that is not in
 * KSEG0 / KSEG1. The game maps nothing through the TLB. The only such addresses are native ones: memory of the program that is not in the console
 * RAM block (a library's own buffer, a stack). The hardware models take such an address as it is (src/platform/host_range.c), so it is its own
 * "physical" address. */
unsigned int __osProbeTLB(void *vaddr)
{
    return (unsigned int)(unsigned long)vaddr;
}
