/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dirread.h - a folder's entries, read whole in one call: on MiNT with
 * Dopendir and Dxreaddir (the names as the file system has them: long, case
 * kept, on ext2 and VFAT), elsewhere (TOS, EmuTOS, MagiC) with Fsfirst and
 * Fsnext in a DTA of its own, the caller's put back after. From the family's
 * file dialog (ui/filepick.c, which calls it with DR_VISIBLE) and for
 * EBackup's walk of a backup set (decided 8 Dec 2026), which needs every
 * file, hidden and system ones too, with its attributes.
 *
 * Why MiNT's way: there, in the TOS domain and the MiNT domain alike,
 * Fsfirst and Fsnext leave out every name that doesn't fit the DTA's 14
 * bytes, so on an ext2 or VFAT drive a folder of long names looks empty or
 * short (a tester, 9 Nov 2026; FreeMiNT 1.17: of six files, the two that fit
 * 8+3). No Pdomain is needed: Fopen takes a long name in either domain.
 * Where Dopendir or Dxreaddir isn't there (-32) the folder is read with
 * Fsfirst.
 *
 * Nothing is opened but the folder, and it is closed before dir_read
 * returns: nothing is left open across an event call (guidelines 2.2).
 */
#ifndef AERA_DIRREAD_H
#define AERA_DIRREAD_H

typedef struct {
	const char *name;		/* valid during the call only */
	long size;
	unsigned short date, time;	/* GEMDOS's */
	unsigned char attr;		/* FA_* bits: 0x01 read-only, 0x02 hidden, 0x04 system, 0x10 a folder,
					   0x20 the archive bit (where the file system keeps one) */
} DR_ENT;

/* flags */
#define DR_VISIBLE 1	/* what the file dialog shows: no hidden or system file anywhere (decided 8 Dec 2026:
			   TOS 1.04 and 4.04 give them with Fsfirst's 0x10, so the dialog had listed them there
			   while MiNT left them out; dir_read leaves them out on TOS too), and on MiNT no name
			   beginning with a dot (ext2's hidden) */
#define DR_NOLINKS 2	/* MiNT: leave out symbolic links (a backup's walk: a link to a folder above would
			   lead round for ever); without it a link counts as what it points to */

/* dir: "C:\FOLDER\" or "C:\FOLDER" (a drive's root "C:\"). Every entry but
   "." and ".." and a volume label goes to fn, which gives 0 to go on and
   anything else to stop. 0 when the folder was read (an empty one too),
   < 0 when it couldn't be (a GEMDOS error: a path that isn't there) */
int dir_read(const char *dir, int flags, int (*fn)(void *u, const DR_ENT *e), void *u);

#endif
