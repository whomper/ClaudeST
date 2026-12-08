/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dirread.c - a folder's entries (dirread.h). From ui/filepick.c's
 * read_mint() and read_folder() (9 Nov 2026), lifted into one place on
 * 8 Dec 2026 for EBackup.
 */
#include <string.h>
#include "tos.h"
#include "dirread.h"

#define DR_PATH 520		/* a folder's path and its backslash */
#define DR_NAME 256		/* MiNT's longest name and its NUL */

/* Fxattr's and Dxreaddir's answer */
typedef struct {
	unsigned short mode;
	long index;
	short dev, rdev, nlink, uid, gid;
	long size, blksize, nblocks;
	unsigned short mtime, mdate, atime, adate, ctime, cdate;
	short attr, reserved2;
	long reserved3[2];
} XATTR;
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_IFLNK 0120000

static int mint_here(void)
{
	static short k = -1;		/* worked out once: a cookie walk is a Supexec call */
	if (k < 0)
		k = get_cookie(0x4D694E54L) != 0;	/* MiNT */
	return k;
}

static int is_dots(const char *n)
{
	return n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]));
}

/* MiNT's way: 1 read (r the result), 0 not there (-32: Fsfirst then) */
static int read_mint(const char *dir, int flags, int (*fn)(void *u, const DR_ENT *e), void *u, int *r)
{
	char buf[4 + DR_NAME + 4], full[DR_PATH + DR_NAME];
	XATTR xa;
	DR_ENT e;
	long h, rr, xr = 0;
	size_t n = strlen(dir);
	int first = 1;
	if (n + 2 > DR_PATH)
		return 0;
	memcpy(full, dir, n);
	if (n && full[n - 1] != '\\')
		full[n++] = '\\';
	full[n] = 0;
	h = Dopendir(full, 0);
	if (h < 0)
		return h == -32 ? 0 : (*r = (int)h, 1);	/* (no Dopendir: Fsfirst; a path not there: said) */
	*r = 0;
	while ((rr = Dxreaddir((short)sizeof(buf), h, buf, &xa, &xr)) == 0) {
		const char *name = buf + 4;
		unsigned type = xa.mode & S_IFMT;
		first = 0;
		if (xr < 0 || is_dots(name) || ((flags & DR_VISIBLE) && name[0] == '.') ||
		    strlen(name) + n + 1 >= sizeof(full))
			continue;
		if (type == S_IFLNK) {		/* a link: what it points to (Fxattr 0 follows it) */
			if (flags & DR_NOLINKS)
				continue;
			strcpy(full + n, name);
			if (Fxattr(0, full, &xa) != 0)
				continue;
			type = xa.mode & S_IFMT;
		}
		if ((type != S_IFDIR && type != S_IFREG) || ((flags & DR_VISIBLE) && (xa.attr & 0x06)))
			continue;
		e.name = name;
		e.size = xa.size;
		e.date = xa.mdate;
		e.time = xa.mtime;
		e.attr = (unsigned char)((xa.attr & ~0x18) | (type == S_IFDIR ? 0x10 : 0));
		if (fn(u, &e))
			break;
	}
	Dclosedir(h);
	if (first && rr == -32)
		return 0;			/* no Dxreaddir (an old MiNT): Fsfirst */
	return 1;
}

int dir_read(const char *dir, int flags, int (*fn)(void *u, const DR_ENT *e), void *u)
{
	char mask[DR_PATH + 4];
	DTA dta, *old;
	DR_ENT e;
	size_t n = strlen(dir);
	long r;
	int mr;
	if (mint_here() && read_mint(dir, flags, fn, u, &mr))
		return mr;
	if (n + 5 > sizeof(mask))
		return -64;			/* (GEMDOS's "range error") */
	memcpy(mask, dir, n);
	if (n && mask[n - 1] != '\\')
		mask[n++] = '\\';
	strcpy(mask + n, "*.*");
	old = Fgetdta();
	Fsetdta(&dta);
	for (r = Fsfirst(mask, (flags & DR_VISIBLE) ? 0x10 : 0x17); r == 0; r = Fsnext()) {
		if ((dta.d_attrib & 0x08) || is_dots(dta.d_fname) ||
		    ((flags & DR_VISIBLE) && (dta.d_attrib & 0x06)))
			continue;	/* (TOS gives hidden and system files with 0x10 too: left out here) */
		e.name = dta.d_fname;
		e.size = (long)dta.d_length;
		e.date = dta.d_date;
		e.time = dta.d_time;
		e.attr = dta.d_attrib;
		if (fn(u, &e))
			break;
	}
	Fsetdta(old);
	/* the end (-49), or a folder with nothing in it (-33): read */
	return (r == 0 || r == -33 || r == -49) ? 0 : (int)r;
}
