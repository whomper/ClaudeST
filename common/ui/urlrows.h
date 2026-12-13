/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * urlrows.h - the last addresses (urlhist.h) as rows of an Open URL dialog
 * (EPlay's File > Open URL..., 8 Nov 2026): a line each, the newest first,
 * chosen with a click, which opens it at once; one longer than the rows
 * are wide cut with "..." (the whole address is kept). The dialog is the
 * program's: it adds the rows with its own object maker while it builds
 * the tree, and asks which row its dialog ended on.
 *
 *     static UH_ROWS rows;
 *     static char lines[10][51];
 *     y = uh_rows(&rows, &h, add, 4, 5, 50, &lines[0][0], "None yet");
 *     ... r = dlg_modal(tree, field, cancel);
 *     if ((i = uh_chosen(&rows, r)) >= 0) open uh_get(&h, i)
 */
#ifndef URLROWS_H
#define URLROWS_H

#include "urlhist.h"

#define UH_ROWS_MAX 16

typedef short (*UH_ADD)(short parent, short type, short flags, short state, long spec, short x, short y, short w,
			short h);

typedef struct {
	short row[UH_ROWS_MAX];	/* each entry's object, -1 where none */
	short n;
} UH_ROWS;

/* the rows of h under the tree's root (0), at x, from y, show characters
   wide; lines: room for h->n lines of show + 1 bytes, kept while the dialog
   is up; none: the disabled line where there are none yet. The rows given
   (1 where there are none) */
short uh_rows(UH_ROWS *r, const URLHIST *h, UH_ADD add, short x, short y, short show, char *lines, const char *none);
/* the entry the dialog ended on (dlg_modal's object), -1 for any other */
int uh_chosen(const UH_ROWS *r, short obj);

#endif
