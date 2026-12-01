/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * ovl.c - the overlay of tests/tlsovl's m68k test (run.c): it calls its
 * program through an address (jsr app_add, R_68K_32), a distance (lea
 * app_twice(%pc), R_68K_PC32 on a 68020) and reads its data (app_value).
 * Its head, first in its text (tlsovl/ovl.ld), gives the program entry.
 */
extern int app_add(int);
extern int app_twice(int);
extern int app_value;

static int entry(int x);
/* (a table: the text past the loader's floor of 64 bytes) */
__attribute__((used)) static const char table[64] = "an overlay's own data, kept in its text by tlsovl/ovl.ld";

struct head {
	unsigned long magic;
	int (*entry)(int);
};
__attribute__((section(".tlsovl"), used)) const struct head ovl_head = { 0x54535431UL, entry };	/* "TST1" */

static int entry(int x)
{
	int (*twice)(int);
	int a;

	__asm__ volatile("move.l %1,-(%%sp)\n\tjsr app_add\n\taddq.l #4,%%sp\n\tmove.l %%d0,%0"
			 : "=d"(a) : "d"(x) : "d0", "d1", "a0", "a1", "memory");
	__asm__ volatile("lea app_twice(%%pc),%0" : "=a"(twice));
	return a + twice(x) + app_value;
}
