/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * term.h - a program ending however it ends (quit, a crash, killed under
 * MiNT by a signal it can hear): the terminate vector (etv_term, Setexc
 * 0x102) takes the sound's tick (Timer A) and the sound itself (the DMA,
 * the matrix, the sound system's lock) away before the program's memory
 * goes. EPlay's term.c (a tester's CT60 under FreeMiNT, 9 and 15 Nov 2026:
 * a player killed took the system down, or left the sound locked until a
 * reboot), shared for EVideo's sound (6 Dec 2026).
 *
 * It sits on crash.h's chain as crash.h describes: Setexc(0x102), its entry
 * with an XBRA header ('XBRA', 'AETM', the one before it), every register
 * kept, then on to the one before it. With crash_install or without, in
 * either order: on a crash the catcher writes CRASH.LOG and the program
 * ends by Pterm, which runs this handler (on top) and then the catcher's.
 * It runs once however often it is called, and takes itself off the
 * vector as it runs: from the vector when it is on top, else out of the
 * XBRA chain of what hooked it after (plain TOS: etv_term is $408, the
 * system's, and would lead into the program's freed memory at the next
 * program's end). Under MiNT the vector is the process's own and goes
 * with it.
 *
 * What it does, in supervisor mode, with no VDI or AES, in this order:
 * feed_term() and ym_term() (the tick stopped first: a program's extras
 * put away while it still ran could be turned on again by it), the
 * program's own term_app() where it has one (a weak hook: EPlay's DSP and
 * its host port's interrupt), then snd_term(). feed_term, ym_term and
 * snd_term are weak references, there where the program links them, and
 * each does nothing unless it was set up (feed_on, ym, snd_init found the
 * DMA).
 * snd_term gives the sound system's lock back with Unlocksnd, an XBIOS
 * call (a trap: fine in a terminate handler, as EPlay has done since 9
 * Nov 2026).
 *
 *     term_install();    once, at the start: after crash_install or before
 *     ...                the program's own end puts its sound away as before
 *                        (snd_exit, feed_off); the handler then finds nothing
 *                        left to do
 */
#ifndef AERA_TERM_H
#define AERA_TERM_H

void term_install(void);	/* on etv_term (again: nothing) */
/* the program's own extras, in supervisor mode, after the tick is stopped
   and before the sound is put away: define it to have them (EPlay: the
   DSP, its port's interrupt); weak, absent by default */
void term_app(void);
extern volatile short term_ran;	/* 1 once the handler has run */

/* (term.c's walk, for tests/term: the handler at ours taken off the
   vector at *vec, or out of the XBRA chain over it, old put in its place.
   1 taken off, 0 not found (or a handler without XBRA over it: the chain
   can't be walked) */
int term_unhook_at(volatile long *vec, long ours, long old);

#endif
