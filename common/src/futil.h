/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * futil.h - futil.c's INF writer: NAME.INF's text made again for the
 * settings as they are now, from the text as read (the guidelines, 6.1:
 * the program writes it back keeping comments and unknown lines). The
 * whole-file calls (pf_load, pf_save, pf_wopen...) are declared in the
 * app's plat.h, as before.
 *
 * The app knows its sections by number (0 also holds the lines before
 * any "[SECTION]" line) and each section's settings by number (at most
 * 32). Made from the old text:
 *   - notes, empty lines, lines it doesn't know and the sections of
 *     others stay where they are, as they were, their line ends too;
 *   - a setting of its own gets "NAME=value" for its value now (once: a
 *     second line of the same name goes), with the line's end it had;
 *   - a line drop() names goes;
 *   - a setting the file lacks is added at the end of its section, its
 *     note before it and an empty line after ("; note", "NAME=value");
 *   - a section the file lacks is added at the end, an empty line before
 *     its heading and one after, then its settings.
 * Without an old text (no file yet) it is head, then every section.
 * Compare the result with the old text: the same text is no change, and
 * nothing is written (6.1). The app saves it with pf_save.
 *
 *	static const PF_INF inf = { 0, 2, "; NAME settings\r\n\r\n", sect, head, name, value, 0 };
 *	char *t = pf_inf_text(&inf, old, oldlen, &len);
 */
#ifndef AERA_FUTIL_H
#define AERA_FUTIL_H

#define PF_INF_SECTS 16		/* the most sections an app writes */

typedef struct PF_INF {
	void *u;		/* the app's, given to each call */
	short nsect;		/* its sections: 0 to nsect - 1 */
	const char *head;	/* a new file's first lines (CR/LF), or 0 */
	/* a "[...]" line (its blanks before taken off): its section, or -1
	   for another's. Words put in name are its heading as written back
	   (a section's old name made new), else name is left "" */
	short (*section)(void *u, const char *line, char *name, short size);
	/* section s's heading words, for a file without it: OPTIONS */
	void (*heading)(void *u, short s, char *name, short size);
	/* setting k of section s: its name into name, 0 when there are no more */
	short (*name)(void *u, short s, short k, char *name, short size);
	/* setting k of section s as it is now: its value and its note; 1
	   where a file without it gets it */
	short (*value)(void *u, short s, short k, char *v, short vn, char *note, short nn);
	/* or 0: 1 for a line of section s that is never written back */
	short (*drop)(void *u, short s, const char *line);
} PF_INF;

/* the new text, malloc'ed and NUL-terminated, its length in *len; 0 when
   there is no memory */
char *pf_inf_text(const PF_INF *f, const char *old, long len, long *outlen);

#endif
