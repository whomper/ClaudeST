/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * coro.h - a second stack for a long job that gives the machine back in
 * the middle (atari/coro.S, from EPDF's src/gem/coro.S and coro.h, where
 * doc.c reads a page and decodes its pictures this way). The job runs on
 * a stack of its own; where it would hold the machine too long (pic.c's
 * pic_poll, called every block of a JPEG and every row of its scaler and
 * dither) it calls coro_yield(), which goes back to the main stack: the
 * GEM event loop then takes its turn as it always does, and resumes the
 * job from its idle turn with coro_resume(). No event turn is nested in
 * the job, so the job never sees a key, a click or a redraw half way.
 *
 * Nothing in the job may make an event call (evnt_multi and the like) or
 * start another job: it runs between the event loop's turns. One job at
 * a time. As in EPDF's doc.c:
 *  - nothing on the job's stack calls the AES (EPDF keeps the VDI off it
 *    too);
 *  - what the job shares with the main loop it reads before its first
 *    yield, or the main loop doesn't free it while the job waits;
 *  - no Super(0) in the job: the supervisor stack would go on the job's
 *    small stack (Supexec is fine);
 *  - size the stack from its worst case and log coro_used at the job's
 *    end in the rigs: EPDF's picture stack went from 12 KB to 64 KB when a
 *    heavier decoder ran on it.
 *
 *	static char *stack;
 *	if ((stack = malloc(16384)) && coro_start(job, &work, stack, 16384))
 *		busy = 1;
 *	...
 *	(the event loop's idle turn)
 *	if (busy && !coro_resume()) {
 *		free(stack);		(the job has returned: its stack is free)
 *		busy = 0;
 *	}
 *
 * To end a job early, tell it to (a flag its pic_poll answers 0 to) and
 * resume it until coro_resume() says 0: it gives back what it holds on
 * its way out, as a C function does. A job's stack is never freed while
 * the job is under way: there is no throwing a waiting job away, whose
 * heap blocks would leak.
 *
 * The host's tests (tests/coro) build the same three calls on ucontext
 * (coro_host.c), and the real coro.S under qemu-m68k as a 68000, a 68030
 * and a ColdFire.
 */
#ifndef CORO_H
#define CORO_H

/* ---- the job: one at a time ---- */

/* the job set up to run fn(arg) on the size bytes at stack (filled with
   0xA5 a long at a time, for coro_used); it starts at the first
   coro_resume. 1 done; 0 not: a job is under way already, or size is under
   CORO_MIN. fn may return: the job has then ended */
int coro_start(void (*fn)(void *), void *arg, void *stack, long size);

/* the job run until it calls coro_yield or returns: 1 it yielded (resume it
   again at a later turn), 0 it has ended, or there was none (called from
   the job itself: 0, nothing done). Its stack may be freed once this says
   0 */
int coro_resume(void);

/* from the job: back to the main stack, where coro_resume returns 1; the
   job goes on from here at the next coro_resume. Called from the main
   stack (no job under way, as a pic_poll used outside one is): nothing */
void coro_yield(void);

#define CORO_MIN 512		/* the least stack coro_start takes, in bytes */

/* the bytes of a stack that were used: those past the 0xA5 still left at
   its bottom (a job's stack sized from its worst case, as EPDF does) */
static inline long coro_used(const void *mem, long size)
{
	/* from the bottom coro_start filled: mem rounded up to a long */
	const unsigned char *m = (const unsigned char *)mem;
	long k = (long)(((unsigned long)m + 3UL) & ~3UL) - (long)(unsigned long)m;

	while (k < size && m[k] == 0xA5)
		k++;
	return size - k;
}

/* ---- the switch beneath it (EPDF's coro_switch, unchanged), for a
   program with several jobs of its own: not on the host's stand-in ---- */

typedef struct {
	void *sp;			/* the stack pointer, saved */
} CORO;

/* the registers a C function keeps for its caller saved on the stack it
   leaves, its stack pointer into *from; to's taken up where it was left */
void coro_switch(CORO *from, CORO *to);

/* the longs coro_switch keeps on a stack: d2-d7 and a2-a6, and on the
   FireBee's edition fp2-fp7 too (six doubles) */
#if defined(__mcoldfire__) && defined(__mcffpu__)
#define CORO_WORDS (11 + 12)
#else
#define CORO_WORDS 11
#endif

#endif
