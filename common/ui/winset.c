/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * winset.c - a program's set of windows (winset.h; the guidelines' 3.1
 * and 3.2). Shaped from EWeb's win_new/win_free/win_front/win_next and
 * its Window menu (win_items).
 */
#include <stdlib.h>
#include <string.h>
#include "gem.h"
#include "alert.h"
#include "winset.h"

void winset_init(WINSET *s)
{
	memset(s, 0, sizeof *s);
}

void winset_free(WINSET *s)
{
	free(s->w);
	winset_init(s);
}

static int at(const WINSET *s, short h)
{
	int i;

	for (i = 0; i < s->n; i++)
		if (s->w[i].h == h)
			return i;
	return -1;
}

/* the window at i moved to the front of the order */
static void to_front(WINSET *s, int i)
{
	WINSET_WIN w;

	if (i <= 0)
		return;
	w = s->w[i];
	memmove(&s->w[1], &s->w[0], (size_t)i * sizeof w);
	s->w[0] = w;
}

int winset_add(WINSET *s, short h, void *app)
{
	int i = at(s, h);

	if (i >= 0) {		/* (the same handle again: its pointer now) */
		s->w[i].app = app;
		to_front(s, i);
		return 0;
	}
	if (s->n == s->cap) {
		int cap = s->cap ? s->cap * 2 : 4;
		WINSET_WIN *w = realloc(s->w, (size_t)cap * sizeof *w);

		if (!w)
			return -1;
		s->w = w;
		s->cap = cap;
	}
	memmove(&s->w[1], &s->w[0], (size_t)s->n * sizeof *s->w);
	s->w[0].h = h;
	s->w[0].app = app;
	s->w[0].opened = s->opened++;
	s->n++;
	return 0;
}

void winset_remove(WINSET *s, short h)
{
	int i = at(s, h);

	if (i < 0)
		return;
	memmove(&s->w[i], &s->w[i + 1], (size_t)(s->n - i - 1) * sizeof *s->w);
	s->n--;
}

void *winset_find(const WINSET *s, short h)
{
	int i = at(s, h);

	return i >= 0 ? s->w[i].app : NULL;
}

int winset_count(const WINSET *s)
{
	return s->n;
}

void *winset_front(WINSET *s)
{
	short t = -1, d;

	if (!s->n)
		return NULL;
	if (wind_get(0, WF_TOP, &t, &d, &d, &d))
		to_front(s, at(s, t));
	return s->w[0].app;
}

void winset_topped(WINSET *s, short h)
{
	to_front(s, at(s, h));
}

void *winset_next(WINSET *s)
{
	WINSET_WIN *w;

	winset_front(s);
	if (s->n < 2)
		return NULL;		/* (one window: nothing, 3.2) */
	w = &s->w[s->n - 1];		/* (the longest behind) */
	wind_set(w->h, WF_TOP, 0, 0, 0, 0);
	to_front(s, s->n - 1);
	return s->w[0].app;
}

void *winset_close_front(WINSET *s, int *last)
{
	void *app = winset_front(s);

	if (last)
		*last = s->n <= 1;
	return app;
}

int winset_menu(WINSET *s, MBAR_ITEM *items, char (*text)[WINSET_TITLE], void **listed, int max, int cmd0,
		const char *(*title)(void *app), int *front, int *changed)
{
	int n = 0, i, j, ch = 0;
	void *top = winset_front(s);
	WINSET_WIN *order[64];
	long after = -1;

	if (max > 64)
		max = 64;
	/* the oldest first: each time the next opened after the one before */
	while (n < max) {
		WINSET_WIN *next = NULL;

		for (j = 0; j < s->n; j++)
			if (s->w[j].opened > after && (!next || s->w[j].opened < next->opened))
				next = &s->w[j];
		if (!next)
			break;
		order[n++] = next;
		after = next->opened;
	}
	if (front)
		*front = -1;
	for (i = 0; i < n; i++) {
		const char *t = title ? title(order[i]->app) : NULL;
		char b[WINSET_TITLE];
		size_t l;

		if (!t || !*t)
			t = "Untitled";
		l = strlen(t);
		if (l < WINSET_TITLE) {
			memcpy(b, t, l + 1);
		} else {
			memcpy(b, t, WINSET_TITLE - 4);
			strcpy(b + WINSET_TITLE - 4, "...");
		}
		if (listed[i] != order[i]->app || strcmp(text[i], b) || items[i].cmd != cmd0 + i || !items[i].text)
			ch = 1;
		strcpy(text[i], b);
		listed[i] = order[i]->app;
		items[i].text = text[i];
		items[i].key = 0;
		items[i].cmd = cmd0 + i;
		if (front && order[i]->app == top)
			*front = i;
	}
	if (n == 0) {		/* (no window: one line, greyed by the program) */
		if (!items[0].text || strcmp(items[0].text, "No window"))
			ch = 1;
		items[0].text = "No window";
		items[0].key = 0;
		items[0].cmd = cmd0;
		listed[0] = NULL;
		n = 1;
	}
	if (items[n].text)
		ch = 1;
	memset(&items[n], 0, sizeof items[n]);
	if (changed)
		*changed = ch;
	return n;
}

void winset_no_window(const char *app)
{
	alert(1, "[1][%s can't open another|window: the AES has no|more. Close one first.][ OK ]", app);
}
