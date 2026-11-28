/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_gbintl.h - lets the Japanese Stadium (game code CPSJ, "Zero") use an international (English) Pokemon Red, Blue, Yellow or Green cartridge.
 * See host_gbintl.c for what is converted and why. Plain C, no dependency on the rest of the port, so a test can compile it alone.
 */
#ifndef HOST_GBINTL_H
#define HOST_GBINTL_H

#define GBINTL_SRAM_SIZE 0x8000UL       /* the cartridges have 32 KiB of save RAM (4 banks of 8 KiB) */

/* 1 when `rom` is an international Pokemon cartridge this module handles: title "POKEMON RED" / "BLUE" / "YELLOW" / "GREEN", destination code 1, 1 MiB ROM,
 * 32 KiB save RAM, valid header checksum. */
int gbintl_is_supported_rom(const unsigned char *rom, unsigned long size);

/* The Japanese Stadium's emulator asks which game a cartridge header is. `title` is the 16 title bytes (0x134), `hdr` the 8 bytes from 0x144 (licensee,
 * SGB flag, chip type, ROM size, RAM size, destination, old licensee). Returns 1 Red, 2 Green, 3 Blue, 4 Yellow (the numbering of the Stadium's own
 * table of Japanese cartridges) for an international cartridge, 0 otherwise. */
int gbintl_identify(const unsigned char *title, const unsigned char *hdr);

/* Prepares the Stadium's table of Game Boy text codes (D_80076FD4_jp, 256 big-endian 16-bit EUC-JP values: what a code of a name becomes on screen):
 * Latin letters the Japanese game's names do not use (O, P, W, X, Y, ...) get codes of their own in the entries the table leaves unused. Safe to call
 * repeatedly. `table` is the 512 bytes in game memory. Codes the Japanese games use are not touched, so a Japanese cartridge's names stay as they are. */
void gbintl_bind_table(unsigned char *table);

/* Builds the save RAM as the Japanese Stadium reads it (Japanese layout: names of 6 bytes, 30 Pokemon in a box, 8 boxes) from the international save
 * RAM `us` (GBINTL_SRAM_SIZE bytes). Returns 1 when `us` is a valid save and `view` holds its conversion; returns 0 when it is not (a blank or damaged
 * save): `view` is then filled with 0xFF, which the Stadium reports as an unusable save. gbintl_bind_table must have been called. */
int gbintl_save_to_jp_layout(const unsigned char *us, unsigned char *view);

/* The host's lookup of a species by its English name: `norm` (capital letters and digits only) -> the species' Japanese name in EUC-JP, as the game holds it;
 * returns its length, 0 when `norm` is not a species name. Used for nicknames (see gbintl_name_to_jp). Optional: without it nicknames are cut to 5 letters. */
void gbintl_set_species_lookup(int (*lookup)(const char *norm, unsigned char *euc, int cap));

/* The 6-byte Japanese form of an 11-byte international Game Boy name (0x50-terminated): at most 5 characters, in the codes bound by gbintl_bind_table.
 * Exposed for tests. */
void gbintl_name_to_jp(const unsigned char *us11, unsigned char *jp6);

/* The same for a nickname: when it is only a species' own name (as the cartridge stores it for a Pokemon that was never renamed) the result is that
 * species' Japanese name in the codes of the Japanese games, which the Stadium shows in full (and translates); otherwise as gbintl_name_to_jp. */
void gbintl_nick_to_jp(const unsigned char *us11, unsigned char *jp6);

#endif
