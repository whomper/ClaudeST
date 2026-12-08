/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * term.c - the terminate handler (term.h), EPlay's term.c made the
 * family's: its own work (the DSP, the host port) left to the program's
 * term_app.
 */
#include "tos.h"
#include "term.h"

/* what the program links: called where it is there, else left out (with
   --gc-sections a program without sound carries none of it) */
void feed_term(void) __attribute__((weak));
void ym_term(void) __attribute__((weak));
void snd_term(void) __attribute__((weak));
void term_app(void) __attribute__((weak));

volatile short term_ran;
static short mint;		/* the vector is the process's own: nothing to unhook */

extern long term_old;		/* (below: the XBRA header's "before") */
void term_vec(void);
void term_c(void);

#define XBRA 0x58425241L
#define ETV_TERM ((volatile long *)0x408L)

int term_unhook_at(volatile long *vec, long ours, long old)
{
	long a = *vec;
	int n;
	if (a == ours) {
		*vec = old;
		return 1;
	}
	for (n = 0; n < 16 && a && !(a & 1); n++) {
		long *p = (long *)a;
		if (p[-3] != XBRA)
			return 0;	/* (hooked over without XBRA: nothing to walk) */
		if (p[-1] == ours) {
			p[-1] = old;
			return 1;
		}
		a = p[-1];
	}
	return 0;
}

#pragma GCC diagnostic ignored "-Warray-bounds"	/* a fixed system address */

void term_c(void)
{
	if (term_ran)
		return;		/* (once, however it is reached) */
	term_ran = 1;
	if (!mint)
		term_unhook_at(ETV_TERM, (long)term_vec, term_old);
	/* (the tick first: a program's extras put away while it still ran
	   could be turned on again by it, EPlay's host port's interrupt with
	   its old vector; EPlay's order) */
	if (feed_term)
		feed_term();
	if (ym_term)
		ym_term();
	if (term_app)
		term_app();
	if (snd_term)
		snd_term();
	nf_debug("AERA term: the tick and the sound put away\n");	/* (the rigs': a crash's end too) */
}

__asm__(
	"	.text\n"
	"	.even\n"
	"	.long	0x58425241, 0x4145544D\n"	/* 'XBRA', 'AETM' */
	"	.globl	term_old\n"
	"term_old:\n"
	"	.long	0\n"
	"	.globl	term_vec\n"
	"term_vec:\n"
#ifdef __mcoldfire__
	/* (the ColdFire: no predecrementing movem) */
	"	lea	-24(%sp),%sp\n"
	"	movem.l	%d0-%d2/%a0-%a2,(%sp)\n"
	"	jsr	term_c\n"
	"	movem.l	(%sp),%d0-%d2/%a0-%a2\n"
	"	lea	24(%sp),%sp\n"
#else
	"	movem.l	%d0-%d2/%a0-%a2,-(%sp)\n"
	"	jsr	term_c\n"
	"	movem.l	(%sp)+,%d0-%d2/%a0-%a2\n"
#endif
	"	tst.l	term_old\n"
	"	beq.s	1f\n"
	"	move.l	term_old,-(%sp)\n"
	"1:	rts\n");

/* Setexc(vec, new): the old one */
static long setexc(short vec, long fn)
{
	register long r __asm__("d0");
	__asm__ volatile(
		"move.l	%2,-(%%sp)\n\t"
		"move.w	%1,-(%%sp)\n\t"
		"move.w	#5,-(%%sp)\n\t"
		"trap	#13\n\t"
		"addq.l	#8,%%sp"
		: "=r"(r)
		: "r"(vec), "r"(fn)
		: "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}

void term_install(void)
{
	long now = setexc(0x102, -1L);
	if (now == (long)term_vec)
		return;		/* (on it already) */
	mint = get_cookie(0x4D694E54L) != 0;	/* 'MiNT' */
	term_ran = 0;
	term_old = now;
	setexc(0x102, (long)term_vec);
}
