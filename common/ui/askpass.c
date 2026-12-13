/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * askpass.c - the family's password prompt (askpass.h), on common's
 * builder (dlgbuild.c) and dialog loop (dialog.c). Its words are the
 * owner's, with EPDF's screens.
 */
#include <stdio.h>
#include <string.h>
#include "dlgbuild.h"
#include "dialog.h"
#include "field.h"
#include "askpass.h"

#define SHOW 24				/* the field's width on the screen */
#define W 40				/* the dialog's width in characters */
#define CAP 127				/* the most a password holds (a PDF's revision 6: 127 bytes) */

void askpass_wipe(void *p, long n)
{
	volatile unsigned char *v = p;

	while (n-- > 0)
		*v++ = 0;
}

int askpass(const char *app, const char *file, char *buf, int max, int again)
{
	char band[48], line[48], name[W - 3];
	short x, y, w, h, r, field, ok, cancel;
	int cap = max - 1 > CAP ? CAP : max - 1, i;
	DLGB b;

	if (max < 2)
		return -1;
	askpass_wipe(buf, max);
	if (!db_alloc(&b, 10, 6, 0, 1, 0))
		return -1;
	snprintf(band, sizeof band, " %s", app ? app : "");
	/* the file's name cut to the line, its end kept ("...name.pdf") */
	{
		size_t n = file ? strlen(file) : 0, room = sizeof name - 1;

		if (n <= room)
			snprintf(name, sizeof name, "%s", file ? file : "");
		else
			snprintf(name, sizeof name, "...%s", file + n - (room - 3));
	}
	snprintf(line, sizeof line, again ? "Wrong password: try again." : "This file needs a password.");
	db_begin(&b, W, 9);
	db_band(&b, W, band);
	db_text(&b, 2, 2, name);
	db_text(&b, 2, 3, line);
	db_text(&b, 2, 5, "Password:");
	field = db_framed(&b, db_pass(&b, 12, 5, buf, SHOW, (short)cap));
	cancel = db_button(&b, W - 24, 7, 10, "Cancel", EXIT);
	ok = db_button(&b, W - 12, 7, 10, "OK", EXIT | DEFAULT);
	db_end(&b);
	dlg_name(app ? app : "");		/* its window's name, where it has one */
	dlg_band(b.band);
	dlg_open(b.tree, &x, &y, &w, &h);
	r = (short)(dlg_do(b.tree, field, cancel) & 0x7fff);
	dlg_close();
	/* the dialog's own copies: each long field's view (the stars, or the
	   password in clear after the eye) wiped before its memory goes back */
	for (i = 0; i < b.nlf; i++)
		askpass_wipe(b.lf[i].view, sizeof b.lf[i].view);
	db_free(&b);
	if (r != ok || !buf[0]) {
		askpass_wipe(buf, max);
		return 0;
	}
	return 1;
}

/* askpass with words of the caller's in place of "This file needs a
   password." (EWeb's master password for its saved passwords, 1.42). Its
   own copy of askpass's body, so that a program not calling it (EPDF)
   keeps every byte where it was (--gc-sections drops it there) */
int askpass_said(const char *app, const char *first, const char *said, char *buf, int max)
{
	char band[48], line[W - 3], name[W - 3];
	short x, y, w, h, r, field, ok, cancel;
	int cap = max - 1 > CAP ? CAP : max - 1, i;
	DLGB b;

	if (max < 2)
		return -1;
	askpass_wipe(buf, max);
	if (!db_alloc(&b, 10, 6, 0, 1, 0))
		return -1;
	snprintf(band, sizeof band, " %s", app ? app : "");
	snprintf(name, sizeof name, "%s", first ? first : "");
	snprintf(line, sizeof line, "%s", said ? said : "");
	db_begin(&b, W, 9);
	db_band(&b, W, band);
	db_text(&b, 2, 2, name);
	db_text(&b, 2, 3, line);
	db_text(&b, 2, 5, "Password:");
	field = db_framed(&b, db_pass(&b, 12, 5, buf, SHOW, (short)cap));
	cancel = db_button(&b, W - 24, 7, 10, "Cancel", EXIT);
	ok = db_button(&b, W - 12, 7, 10, "OK", EXIT | DEFAULT);
	db_end(&b);
	dlg_name(app ? app : "");
	dlg_band(b.band);
	dlg_open(b.tree, &x, &y, &w, &h);
	r = (short)(dlg_do(b.tree, field, cancel) & 0x7fff);
	dlg_close();
	for (i = 0; i < b.nlf; i++)
		askpass_wipe(b.lf[i].view, sizeof b.lf[i].view);
	db_free(&b);
	if (r != ok || !buf[0]) {
		askpass_wipe(buf, max);
		return 0;
	}
	return 1;
}
