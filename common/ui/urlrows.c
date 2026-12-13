/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * urlrows.c - the last addresses as rows of an Open URL dialog (urlrows.h):
 * EPlay's urldlg.c's rows, shared with EVideo's.
 */
#include <string.h>
#include "gem.h"
#include "urlrows.h"

short uh_rows(UH_ROWS *r, const URLHIST *h, UH_ADD add, short x, short y, short show, char *lines, const char *none)
{
	int i, n = uh_count(h);
	if (n > UH_ROWS_MAX)
		n = UH_ROWS_MAX;
	r->n = (short)n;
	for (i = 0; i < UH_ROWS_MAX; i++)
		r->row[i] = -1;
	for (i = 0; i < n; i++) {
		const char *u = uh_get(h, i);
		char *l = lines + (long)i * (show + 1);
		size_t len = strlen(u);
		if (len > (size_t)show) {
			memcpy(l, u, (size_t)show - 3);
			memcpy(l + show - 3, "...", 4);	/* (cut: the whole address is kept) */
		} else
			memcpy(l, u, len + 1);
		/* (the row 4 wider than the words: the highlight reaches past them, as EPlay's) */
		r->row[i] = add(0, G_STRING, SELECTABLE | EXIT, 0, (long)l, x, (short)(y + i), (short)(show + 4), 1);
	}
	if (!n) {
		add(0, G_STRING, 0, DISABLED, (long)none, x, y, (short)strlen(none), 1);
		return 1;
	}
	return (short)n;
}

int uh_chosen(const UH_ROWS *r, short obj)
{
	int i;
	if (obj < 0)
		return -1;
	for (i = 0; i < r->n; i++)
		if (r->row[i] == obj)
			return i;
	return -1;
}
