/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_winset.c - ui/winset.c on the build machine, over a stand-in AES
 * window stack (wind_get WF_TOP, wind_set WF_TOP): windows added and
 * removed, the front one from WF_TOP and from the program's own topping
 * when the top is another program's, ^W round them all and back (and
 * nothing with one), ^U's window and its "last", the Window menu's
 * entries (the oldest first, titles cut, the front one's place, "No
 * window", what changed), and the AES's alert. make test
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "gem.h"
#include "winset.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* the AES's stack: stack[0] on top; handle 99 another program's */
static short stack[16];
static int depth, tops, top_says = 1;

static void raise(short h)
{
	int i;

	for (i = 0; i < depth && stack[i] != h; i++)
		;
	if (i == depth)
		depth++;
	memmove(&stack[1], &stack[0], (size_t)i * sizeof stack[0]);
	stack[0] = h;
}

static void drop(short h)
{
	int i;

	for (i = 0; i < depth && stack[i] != h; i++)
		;
	if (i < depth) {
		memmove(&stack[i], &stack[i + 1], (size_t)(depth - i - 1) * sizeof stack[0]);
		depth--;
	}
}

short wind_get(short h, short field, short *a, short *b, short *c, short *d)
{
	(void)h;
	*b = *c = *d = 0;
	if (field != WF_TOP || !top_says || !depth)
		return 0;
	*a = stack[0];
	return 1;
}

short wind_set(short h, short field, short a, short b, short c, short d)
{
	(void)a, (void)b, (void)c, (void)d;
	if (field == WF_TOP) {
		raise(h);
		tops++;
	}
	return 1;
}

static char said[256];
short alert(short def, const char *fmt, ...)
{
	va_list ap;

	(void)def;
	va_start(ap, fmt);
	vsnprintf(said, sizeof said, fmt, ap);
	va_end(ap);
	return 1;
}

static char doc[8][48];
static const char *title(void *app)
{
	return app;
}

static void open_win(WINSET *s, short h, int k)
{
	raise(h);
	CHECK(winset_add(s, h, doc[k]) == 0);
}

int main(void)
{
	WINSET s;
	MBAR_ITEM items[9];
	char text[8][WINSET_TITLE];
	void *listed[8];
	int i, last, front, changed, n;

	strcpy(doc[0], "Manual.pdf");
	strcpy(doc[1], "Novel.pdf");
	strcpy(doc[2], "A very long name for a document, longer than the menu.pdf");
	strcpy(doc[3], "");
	memset(items, 0, sizeof items);
	memset(listed, 0, sizeof listed);
	winset_init(&s);

	CHECK(winset_front(&s) == NULL && winset_next(&s) == NULL && winset_close_front(&s, &last) == NULL);
	n = winset_menu(&s, items, text, listed, 8, 100, title, &front, &changed);
	CHECK(n == 1 && !strcmp(items[0].text, "No window") && items[0].cmd == 100 && front == -1 && changed);
	CHECK(!items[1].text);

	/* one window: ^W nothing, ^U the last */
	open_win(&s, 5, 0);
	CHECK(winset_count(&s) == 1 && winset_find(&s, 5) == doc[0] && winset_find(&s, 6) == NULL);
	tops = 0;
	CHECK(winset_next(&s) == NULL && tops == 0);
	CHECK(winset_close_front(&s, &last) == doc[0] && last == 1);

	/* three: the front from WF_TOP */
	open_win(&s, 6, 1);
	open_win(&s, 7, 2);
	CHECK(winset_front(&s) == doc[2]);
	raise(5);			/* (the user clicked Manual's window) */
	CHECK(winset_front(&s) == doc[0]);
	CHECK(winset_close_front(&s, &last) == doc[0] && last == 0);

	/* ^W: round all three and back to the first, each time on top */
	{
		void *seen[3];

		for (i = 0; i < 3; i++) {
			seen[i] = winset_next(&s);
			CHECK(seen[i] && stack[0] == (seen[i] == doc[0] ? 5 : seen[i] == doc[1] ? 6 : 7));
		}
		CHECK(seen[0] != seen[1] && seen[1] != seen[2] && seen[0] != seen[2]);
		CHECK(seen[2] == doc[0]);	/* (three ^W: the one in front at the start) */
	}

	/* another program's window on top: the program's own last front */
	raise(99);
	CHECK(winset_front(&s) == doc[0]);
	top_says = 0;			/* (an AES that won't say) */
	winset_topped(&s, 6);
	CHECK(winset_front(&s) == doc[1]);
	top_says = 1;
	drop(99);

	/* the menu: the oldest first, the long name cut, the front one's place */
	raise(7);
	n = winset_menu(&s, items, text, listed, 8, 100, title, &front, &changed);
	CHECK(n == 3 && changed);
	CHECK(!strcmp(items[0].text, "Manual.pdf") && !strcmp(items[1].text, "Novel.pdf"));
	CHECK(strlen(items[2].text) == WINSET_TITLE - 1 && !strcmp(items[2].text + WINSET_TITLE - 4, "..."));
	CHECK(items[0].cmd == 100 && items[2].cmd == 102 && !items[3].text);
	CHECK(front == 2 && listed[1] == doc[1]);
	n = winset_menu(&s, items, text, listed, 8, 100, title, &front, &changed);
	CHECK(n == 3 && !changed);
	strcpy(doc[1], "Novel, chapter 2.pdf");
	winset_menu(&s, items, text, listed, 8, 100, title, &front, &changed);
	CHECK(changed && !strcmp(items[1].text, "Novel, chapter 2.pdf"));
	n = winset_menu(&s, items, text, listed, 2, 100, title, &front, &changed);
	CHECK(n == 2 && front == -1 && !items[2].text);	/* (the front one past max) */

	/* closing: removed, the rest kept; the last one "last" */
	drop(7);
	winset_remove(&s, 7);
	CHECK(winset_count(&s) == 2 && winset_find(&s, 7) == NULL);
	open_win(&s, 8, 3);		/* (no title: Untitled) */
	n = winset_menu(&s, items, text, listed, 8, 100, title, &front, &changed);
	CHECK(n == 3 && !strcmp(items[2].text, "Untitled") && front == 2);
	winset_remove(&s, 8);
	drop(8);
	winset_remove(&s, 5);
	drop(5);
	CHECK(winset_close_front(&s, &last) == doc[1] && last == 1);
	winset_remove(&s, 6);
	drop(6);
	CHECK(winset_count(&s) == 0 && winset_front(&s) == NULL);

	/* many: the heap's, no fixed limit */
	for (i = 0; i < 40; i++)
		CHECK(winset_add(&s, (short)(200 + i), doc[i & 3]) == 0);
	CHECK(winset_count(&s) == 40 && winset_find(&s, 239) == doc[3]);
	winset_free(&s);
	CHECK(winset_count(&s) == 0);

	winset_no_window("EPDF");
	CHECK(strstr(said, "EPDF can't open another") && strstr(said, "the AES has no"));

	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
