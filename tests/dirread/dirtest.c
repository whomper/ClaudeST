/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * DIRTEST.PRG, for run.py: atari/dirread.c's dir_read on each folder named
 * in C:\DIRTEST.TXT (a line each), with flags 0, DR_VISIBLE and DR_NOLINKS,
 * every entry said on the console (NatFeats):
 *   DR f=F FOLDER|NAME|SIZE|ATTR       (ATTR in hex)
 *   DR end f=F FOLDER r=RESULT n=COUNT
 * then "DR done".
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "dirread.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

static char line[700];
static const char *folder;
static int flags, count;

static int one(void *u, const DR_ENT *e)
{
	(void)u;
	snprintf(line, sizeof(line), "DR f=%d %s|%s|%ld|%02x\n", flags, folder, e->name, e->size, e->attr);
	nf_debug(line);
	count++;
	return 0;
}

int main(void)
{
	static char list[2048];
	static const int fl[] = { 0, DR_VISIBLE, DR_NOLINKS };
	long h = Fopen("C:\\DIRTEST.TXT", 0), n;
	char *p, *nl;
	int i;
	if (h < 0) {
		nf_debug("DR no C:\\DIRTEST.TXT\n");
		nf_debug("DR done\n");
		return 1;
	}
	n = Fread((short)h, sizeof(list) - 1, list);
	Fclose((short)h);
	list[n > 0 ? n : 0] = 0;
	for (p = list; *p; p = nl) {
		nl = p + strcspn(p, "\r\n");
		if (*nl)
			*nl++ = 0;
		while (*nl == '\r' || *nl == '\n')
			nl++;
		if (!*p)
			continue;
		folder = p;
		for (i = 0; i < 3; i++) {
			int r;
			flags = fl[i];
			count = 0;
			r = dir_read(folder, flags, one, 0);
			snprintf(line, sizeof(line), "DR end f=%d %s r=%d n=%d\n", flags, folder, r, count);
			nf_debug(line);
		}
	}
	nf_debug("DR done\n");
	return 0;
}
