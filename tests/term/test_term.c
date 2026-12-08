/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_term.c - atari/term.c's walk on the build machine (term_unhook_at,
 * cut out of term.c by the Makefile): the handler taken off the vector
 * when it is on top, out of the XBRA chain when others hooked it after
 * (in the middle, at the bottom), and left alone, nothing changed, where
 * it isn't there, where a handler without XBRA is over it, where a chain
 * goes round in a loop, and at an odd address.
 */
#include <stdio.h>
#include <string.h>

int term_unhook_at(volatile long *vec, long ours, long old);

static int checks, failed;
static void check(int ok, const char *what)
{
	checks++;
	failed += !ok;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

#define XBRA 0x58425241L
/* a handler's entry: its XBRA header, then its code (here a word of it) */
typedef struct {
	long xbra, id, before;
	long code;
} ENTRY;

static long at(ENTRY *e) { return (long)&e->code; }

static void hook(ENTRY *e, long before, int with_xbra)
{
	e->xbra = with_xbra ? XBRA : 0x12345678L;
	e->id = 0x41424344L;
	e->before = before;
	e->code = 0x4e75;	/* (rts) */
}

int main(void)
{
	ENTRY ours, a, b, x, sys;
	volatile long vec;
	long os;

	hook(&sys, 0, 0);	/* (the system's own, at the chain's end: no XBRA) */
	os = at(&sys);

	hook(&ours, os, 1);
	vec = at(&ours);
	check(term_unhook_at(&vec, at(&ours), os) == 1 && vec == os, "ours on top: off the vector, the one before back on it");

	hook(&ours, os, 1);
	hook(&a, at(&ours), 1);
	vec = at(&a);
	check(term_unhook_at(&vec, at(&ours), os) == 1 && vec == at(&a) && a.before == os,
	      "one hooked after us (XBRA): we're taken out of its chain, it goes on to the one before us");

	hook(&ours, os, 1);
	hook(&b, at(&ours), 1);
	hook(&a, at(&b), 1);
	vec = at(&a);
	check(term_unhook_at(&vec, at(&ours), os) == 1 && vec == at(&a) && a.before == at(&b) && b.before == os,
	      "two hooked after us: out of the chain at the bottom, the others as they were");

	hook(&a, at(&b), 1);
	hook(&b, os, 1);
	vec = at(&a);
	check(term_unhook_at(&vec, at(&ours), os) == 0 && vec == at(&a) && a.before == at(&b) && b.before == os,
	      "ours not in the chain: nothing changed");

	hook(&ours, os, 1);
	hook(&x, at(&ours), 0);
	vec = at(&x);
	check(term_unhook_at(&vec, at(&ours), os) == 0 && vec == at(&x) && x.before == at(&ours),
	      "one without XBRA over us: the chain can't be walked, nothing changed");

	hook(&a, at(&b), 1);
	hook(&b, at(&a), 1);
	vec = at(&a);
	check(term_unhook_at(&vec, at(&ours), os) == 0 && a.before == at(&b) && b.before == at(&a),
	      "a chain that goes round in a loop: given up, nothing changed");

	vec = 0x00fc1235L;
	check(term_unhook_at(&vec, at(&ours), os) == 0 && vec == 0x00fc1235L, "an odd address on the vector: not walked");
	vec = 0;
	check(term_unhook_at(&vec, at(&ours), os) == 0 && vec == 0, "nothing on the vector: nothing done");

	printf("term: %d of %d checks passed\n", checks - failed, checks);
	return failed != 0;
}
