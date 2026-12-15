/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * futil.c - whole-file helpers on top of plat.h.
 *
 * pf_save() writes NAME.IN$ first and renames it over NAME.INF (the AERA
 * guidelines, 2.3): a reset or a full disk in the middle leaves the old
 * file as it was. pf_load() finds a NAME.IN$ whose renaming was cut
 * short and takes it.
 *
 * A program that saves big files sets pf_save_turn (declared in its
 * plat.h: extern void (*pf_save_turn)(void);): pf_save then writes
 * PF_SAVE_PIECE bytes at a time and calls it between pieces, a turn for
 * GEM while the file is open (EUpdate: 210 KB took a stock Falcon's disk
 * over a second in one write). Never in an accessory: its files must not
 * stay open across an event call (the guidelines, 2.2).
 *
 * pf_wopen, pf_wwrite and pf_wclose are pf_save a piece at a time, for a
 * file made as it comes (EUpdate: a member unpacked as it is read): the
 * pieces go to NAME.IN$, and pf_wclose renames it over NAME, or removes
 * it when the file is given up. pf_wwrite takes pf_save_turn every 32 KB.
 *
 * pf_inf_text makes NAME.INF's text again for the settings as they are
 * now, from the text as read: notes and lines the app doesn't know kept
 * where they are (the guidelines, 6.1; futil.h).
 */
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "futil.h"

/* where pf_save writes first: the last letter of the extension '$'
   (ECAL.IN$; '~' when it is '$' already), NAME.$$$ without one. An 8.3
   name, as TOS's FAT wants: there ECAL.INF.TMP would be ECAL.INF itself */
static int tmp_name(const char *path, char *out, long size)
{
	const char *base = path, *dot = 0, *p;
	long n = (long)strlen(path);
	if (n < 1 || n + 5 > size)
		return 0;
	for (p = path; *p; p++) {
		if (*p == '\\' || *p == '/' || *p == ':') {
			base = p + 1;
			dot = 0;
		} else if (*p == '.' && p > base) {
			dot = p;
		}
	}
	strcpy(out, path);
	if (!dot)
		strcat(out, ".$$$");
	else if (strlen(dot + 1) < 3)
		strcat(out, "$");
	else
		out[n - 1] = out[n - 1] == '$' ? '~' : '$';
	return 1;
}

/* an open file's size, its position left at the start (GEMDOS: Fseek
   to the end and back), or NULL. An app that sets it (declared in its
   plat.h) has pf_load open the file first and look at the directory
   only when that fails: one look per file read instead of two (the
   guidelines, 6.5) */
long (*pf_size_open)(int h);

/* called with NAME after a rename over it has worked, where an app sets it
   (atari/tosflush.c's tos_flush: EmuTOS keeps the directory sector it last
   changed in its buffers until Dfree or another write to that drive, so a
   machine switched off right after a save lost the rename) */
void (*pf_flush)(const char *path);

char *pf_load(const char *path, long *len)
{
	long size = -1, got = 0, r;
	char *buf;
	int h = -1;
	if (len)
		*len = 0;
	if (pf_size_open && (h = pf_open(path, PF_READ)) >= 0 && (size = pf_size_open(h)) < 0) {
		pf_close(h);
		h = -1;
		size = pf_size(path);
	} else if (!pf_size_open) {
		size = pf_size(path);	/* with the hook, a failed open says it */
	}
	if (h < 0 && size < 0) {
		/* a save cut short after the old file went: the new one is whole */
		char tmp[260];
		if (!tmp_name(path, tmp, sizeof(tmp)) || pf_size(tmp) < 0 || pf_rename(tmp, path) != 0)
			return 0;
		size = pf_size(path);
		if (size < 0)
			return 0;
	}
	if (h < 0)
		h = pf_open(path, PF_READ);
	if (h < 0)
		return 0;
	buf = malloc(size + 1);
	if (!buf) {
		pf_close(h);
		return 0;
	}
	while (got < size && (r = pf_read(h, buf + got, size - got)) > 0)
		got += r;
	pf_close(h);
	buf[got] = 0;
	if (len)
		*len = got;
	return buf;
}

#define PF_SAVE_PIECE 32768L

void (*pf_save_turn)(void);

static int write_file(const char *path, const void *data, long len)
{
	int h = pf_open(path, PF_WRITE);
	const char *p = data;
	long done = 0, n, r = 0;
	if (h < 0)
		return h;
	while (done < len) {
		n = len - done;
		if (pf_save_turn && n > PF_SAVE_PIECE)
			n = PF_SAVE_PIECE;
		r = pf_write(h, p + done, n);
		if (r != n)
			break;
		done += n;
		if (pf_save_turn && done < len)
			pf_save_turn();
	}
	pf_close(h);
	return done == len ? 0 : -1;
}

int pf_save(const char *path, const void *data, long len)
{
	char tmp[260];
	if (tmp_name(path, tmp, sizeof(tmp)) && write_file(tmp, data, len) == 0) {
		pf_remove(path);		/* TOS doesn't rename over a file */
		if (pf_rename(tmp, path) == 0) {
			if (pf_flush)
				pf_flush(path);
			return 0;
		}
	}
	/* no room for both, or a drive that doesn't rename: as before */
	pf_remove(tmp);
	return write_file(path, data, len);
}

static long since_turn;

int pf_wopen(const char *path)
{
	char tmp[260];
	if (!tmp_name(path, tmp, sizeof(tmp)))
		return -1;
	since_turn = 0;
	return pf_open(tmp, PF_WRITE);	/* never NAME itself: the old one stays */
}

long pf_wwrite(int h, const void *data, long len)
{
	const char *p = data;
	long done = 0, n;
	while (done < len) {
		n = len - done;
		if (pf_save_turn && n > PF_SAVE_PIECE - since_turn)
			n = PF_SAVE_PIECE - since_turn;
		if (pf_write(h, p + done, n) != n)
			return -1;
		done += n;
		since_turn += n;
		if (since_turn >= PF_SAVE_PIECE) {
			since_turn = 0;
			if (pf_save_turn)
				pf_save_turn();
		}
	}
	return done;
}

int pf_wclose(int h, const char *path, int keep)
{
	char tmp[260];
	pf_close(h);
	if (!tmp_name(path, tmp, sizeof(tmp)))
		return -1;
	if (!keep) {
		pf_remove(tmp);
		return 0;
	}
	pf_remove(path);		/* TOS doesn't rename over a file */
	/* a drive that doesn't rename leaves NAME.IN$, which pf_load takes */
	if (pf_rename(tmp, path) != 0)
		return -1;
	if (pf_flush)
		pf_flush(path);
	return 0;
}

/* ---- pf_inf_text (last in the file, with its helpers: an app that starts calling it moves nothing else of
   futil.o) ---- */

typedef struct {
	char *s;
	long len, cap;
	int bad;			/* no memory */
} IBUF;

static void ib_add(IBUF *b, const char *s, long n)
{
	if (b->bad || n <= 0)
		return;
	if (b->len + n + 1 > b->cap) {
		long cap = b->cap ? b->cap : 512;
		char *t;
		while (b->len + n + 1 > cap)
			cap *= 2;
		t = realloc(b->s, cap);
		if (!t) {
			b->bad = 1;
			return;
		}
		b->s = t;
		b->cap = cap;
	}
	memcpy(b->s + b->len, s, n);
	b->len += n;
	b->s[b->len] = 0;
}

static void ib_adds(IBUF *b, const char *s)
{
	ib_add(b, s, (long)strlen(s));
}

/* "NAME =value" in l, NAME in any case */
static int inf_is(const char *l, const char *name)
{
	for (; *name; l++, name++) {
		char a = *l, c = *name;
		if (a >= 'a' && a <= 'z')
			a -= 32;
		if (c >= 'a' && c <= 'z')
			c -= 32;
		if (a != c)
			return 0;
	}
	while (*l == ' ' || *l == '\t')
		l++;
	return *l == '=';
}

/* the text so far ends with an empty line (or is empty) */
static int inf_para_end(const IBUF *b)
{
	const char *e = b->s + b->len;
	return !b->len || (b->len >= 2 && e[-1] == '\n' && e[-2] == '\n') ||
	       (b->len >= 3 && e[-1] == '\n' && e[-2] == '\r' && e[-3] == '\n');
}

static void inf_eol(IBUF *b)
{
	if (b->len && b->s[b->len - 1] != '\n')
		ib_adds(b, "\r\n");
}

/* the settings section s has that the file didn't (seen: those it had) */
static void inf_add(const PF_INF *f, IBUF *b, short s, unsigned long seen)
{
	char name[32], v[160], note[160];
	short k;
	for (k = 0; k < 32 && f->name(f->u, s, k, name, sizeof(name)); k++) {
		if (seen & (1UL << k) || !f->value(f->u, s, k, v, sizeof(v), note, sizeof(note)))
			continue;
		inf_eol(b);
		ib_adds(b, "; ");
		ib_adds(b, note);
		ib_adds(b, "\r\n");
		ib_adds(b, name);
		ib_adds(b, "=");
		ib_adds(b, v);
		ib_adds(b, "\r\n\r\n");
	}
}

char *pf_inf_text(const PF_INF *f, const char *old, long len, long *outlen)
{
	char name[32], v[160], note[160], line[256];
	unsigned long seen[PF_INF_SECTS], had = 0;
	short sect = 0, k, pre = 1, found;	/* pre: the lines before a section, section 0's */
	const char *p = old, *end = old + len;
	IBUF b;
	memset(&b, 0, sizeof(b));
	memset(seen, 0, sizeof(seen));
	if (outlen)
		*outlen = 0;
	if (!old && f->head)
		ib_adds(&b, f->head);
	while (p && p < end) {
		const char *e = p, *t;
		long n, m;
		while (e < end && *e != '\n')
			e++;
		n = e - p;
		if (n && p[n - 1] == '\r')
			n--;
		for (t = p; t < p + n && (*t == ' ' || *t == '\t'); t++)
			;
		m = n - (t - p);
		if (m > (long)sizeof(line) - 1)
			m = sizeof(line) - 1;
		memcpy(line, t, m);
		line[m] = 0;
		if (e < end)
			e++;		/* the line's end, as the file has it */
		if (line[0] == '[') {
			if (sect >= 0 && !pre)
				inf_add(f, &b, sect, seen[sect]);
			pre = 0;
			name[0] = 0;
			sect = f->section(f->u, line, name, sizeof(name));
			if (sect >= f->nsect || sect >= PF_INF_SECTS)
				sect = -1;
			if (sect >= 0) {
				had |= 1UL << sect;
				if (name[0]) {		/* its heading as it is now */
					ib_adds(&b, "[");
					ib_adds(&b, name);
					ib_adds(&b, "]");
					ib_add(&b, p + n, e - (p + n));
					p = e;
					continue;
				}
			}
		} else if (sect >= 0 && line[0] != ';') {
			if (f->drop && f->drop(f->u, sect, line)) {
				p = e;		/* never written back */
				continue;
			}
			found = 0;
			for (k = 0; k < 32 && !found && f->name(f->u, sect, k, name, sizeof(name)); k++)
				found = inf_is(line, name);
			if (found) {
				k--;
				if (!(seen[sect] & (1UL << k))) {
					seen[sect] |= 1UL << k;
					f->value(f->u, sect, k, v, sizeof(v), note, sizeof(note));
					ib_adds(&b, name);
					ib_adds(&b, "=");
					ib_adds(&b, v);
					ib_add(&b, p + n, e - (p + n));
				}
				p = e;		/* (a second one goes) */
				continue;
			}
		}
		ib_add(&b, p, e - p);	/* a note, an empty line, another's: as it was */
		p = e;
	}
	if (sect >= 0 && !pre)
		inf_add(f, &b, sect, seen[sect]);
	for (k = 0; k < f->nsect && k < PF_INF_SECTS; k++) {
		if (had & (1UL << k))
			continue;
		inf_eol(&b);
		if (!inf_para_end(&b))
			ib_adds(&b, "\r\n");	/* an empty line before a section */
		f->heading(f->u, k, name, sizeof(name));
		ib_adds(&b, "[");
		ib_adds(&b, name);
		ib_adds(&b, "]\r\n\r\n");
		inf_add(f, &b, k, seen[k]);
	}
	if (b.bad || !b.s) {
		free(b.s);
		return 0;
	}
	if (outlen)
		*outlen = b.len;
	return b.s;
}
