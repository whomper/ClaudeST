/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * tosflush.c - tosflush.h: the directory EmuTOS holds in its buffers
 * written, after a rename (futil.c's pf_save and pf_wclose through
 * pf_flush). EmuTOS 1.4 with an IDE FAT16 drive: a Frename answered 0 and
 * the disk kept NAME.IN$ until a Dfree or the drive's next write (EBackup's
 * probe, 12 Dec 2026: Fsfirst, Dsetdrv and Fopen/Fclose don't write it).
 */
#include "tos.h"
#include "tosflush.h"

static unsigned long magic;

static void sup_magic(void)
{
	const unsigned char *os;
	__asm__ volatile("move.l 0x4f2.w,%0" : "=a"(os));	/* _sysbase */
	magic = *(const unsigned long *)(os + 0x2c);
}

void tos_flush(const char *path)
{
	static short emu = -1;
	long info[4];
	short d = 0;
	if (emu < 0) {
		Supexec(sup_magic);
		emu = magic == 0x45544F53L;	/* 'ETOS' */
	}
	if (!emu || !path)
		return;
	if (path[0] && path[1] == ':') {
		char c = path[0];
		if (c >= 'a' && c <= 'z')
			c = (char)(c - 'a' + 'A');
		if (c >= 'A' && c <= 'Z')
			d = (short)(c - 'A' + 1);
	}
	Dfree(info, d);
}
