/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * winset.h - a program's set of windows (the guidelines' 3.1 and 3.2):
 * which of its windows is in front, ^W's next one, ^U's, and the Window
 * menu's list. Shaped from EWeb's (ui/win.c, main.c); EPDF's several
 * documents first (decided 1 Dec 2026), then EWeb, EHypView and EMail.
 *
 * The set holds each window's AES handle and the program's own pointer
 * for it (its document, its page), on the heap: no fixed limit. It draws
 * nothing and schedules nothing: what each window does, and in which
 * order, stays the program's. It keeps its windows in the order they last
 * came to the front, which is the AES's stacking order for them as far as
 * the program can know it (WF_TOP names only the top one):
 * winset_front() reads WF_TOP and moves the window it names first;
 * winset_topped() tells it of a window the program topped itself.
 */
#ifndef AERA_WINSET_H
#define AERA_WINSET_H

#include "mbar.h"

typedef struct {
	short h;		/* the AES's handle */
	void *app;		/* the program's own, for that window */
	long opened;		/* (the order they were opened in: the menu's) */
} WINSET_WIN;

typedef struct {
	WINSET_WIN *w;		/* in the order they were last in front: [0] the front one */
	int n, cap;
	long opened;		/* the next window's number */
} WINSET;

void winset_init(WINSET *s);
void winset_free(WINSET *s);		/* the set's memory (the windows are the program's) */

/* a window just opened (in front): 0, or -1 when there's no memory for
   it (the program closes it again and says so in its own words) */
int winset_add(WINSET *s, short h, void *app);
void winset_remove(WINSET *s, short h);	/* its window closed */
void *winset_find(const WINSET *s, short h);	/* the program's pointer, NULL not one of its */
int winset_count(const WINSET *s);

/* the window in front: the one WF_TOP names, if it is the program's,
   else the one the program last had in front (an accessory's window, or
   an AES that won't say). The program's pointer, NULL with none */
void *winset_front(WINSET *s);
void winset_topped(WINSET *s, short h);	/* the program topped h (WM_TOPPED, a click) */

/* ^W (3.2): the program's window that has been longest behind the others
   brought to the front (WF_TOP), so ^W again and again goes round them
   all and back; with one window it does nothing. The program's pointer of
   the window now in front, or NULL when nothing changed */
void *winset_next(WINSET *s);

/* ^U (3.2): the program's pointer of the window in front, for the program
   to close (and winset_remove), and *last 1 when it is the program's last
   (a PRG ends with it, an accessory stays). NULL with none */
void *winset_close_front(WINSET *s, int *last);

/* The Window menu's entries, where the program has one (EWeb): its windows
   in the order they were opened, each title(app) cut to WINSET_TITLE - 1 (30)
   characters ("..." at its end), commands cmd0, cmd0 + 1, ...; with none, one
   line "No window" (greyed by the program). items needs max + 1 places
   (the last a zero end), text max lines; *front the entry of the window
   in front (the program ticks it), -1 none. The number of entries; *changed
   (if not NULL) 1 when a word or the order differs from what items held */
#define WINSET_TITLE 31		/* 30 characters (decided 2 Dec 2026) */
int winset_menu(WINSET *s, MBAR_ITEM *items, char (*text)[WINSET_TITLE], void **listed, int max, int cmd0,
		const char *(*title)(void *app), int *front, int *changed);
/* the program's pointer of the menu's entry i (from winset_menu's listed) */
#define winset_listed(listed, i) ((listed)[i])

/* The family's alert when the AES gives no more windows (wind_create < 0):
   app is the program's name. Memory refused keeps the program's own words */
void winset_no_window(const char *app);

#endif
