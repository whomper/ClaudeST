/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * termsnd.c - TERMSND.PRG, atari/term.c on a machine (run.py): a program
 * playing sound ends badly, and the next one plays. Started with no
 * arguments it is the parent: C:\TERMSND.INF holds one letter, how its
 * child ends, and the parent runs itself again (Pexec) as that child
 * ("child X"). The child installs the crash catcher and the terminate
 * handler, takes the sound, opens a ring, starts the DMA and the tick
 * (Timer A), plays a moment and then ends without putting any of it away:
 *
 *   c  an illegal instruction (plain TOS: the catcher writes CRASH.LOG and
 *      ends the program; MiNT: SIGILL)
 *   b  a bus error (MiNT: SIGBUS)
 *   t  SIGTERM on itself (MiNT)
 *   q  Pterm with everything still running
 *
 * Back in the parent: Timer A's vector and its enable bit as they were
 * before the child, the DMA stopped, the sound system free (Locksnd, on a
 * Falcon), and the parent's own sound played for half a second, the DMA's
 * place moving. Every finding a NatFeats line "TSND ok ..." or "TSND
 * FAIL ...", then "TSND done: N failed".
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "snd.h"
#include "sndcall.h"
#include "feed.h"
#include "crash.h"
#include "term.h"

long nf_on = 1;			/* (a test program: NatFeats always) */

#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed hardware addresses */

static char line[160];
static int fails;

static void say(const char *s)
{
	nf_debug("TSND ");
	nf_debug(s);
	nf_debug("\n");
}

static void check(int ok, const char *what)
{
	snprintf(line, sizeof(line), "%s %s", ok ? "ok  " : "FAIL", what);
	say(line);
	fails += !ok;
}

static void tick(void)
{
	snd_update();
}

static long vec134, iera;
static volatile unsigned char dma;
static long read_hw(void)
{
	vec134 = *(volatile long *)0x134L;
	iera = *(volatile unsigned char *)0xfffffa07L & 0x20;
	if (get_cookie(0x5F534E44L) & 2)	/* '_SND': DMA sound */
		dma = *(volatile unsigned char *)0xffff8901L & 3;
	return 0;
}

static long Pexec0(const char *path, const char *cmd)
{
	register long r __asm__("d0");
	__asm__ volatile("move.l #0,-(%%sp)\n\tmove.l %3,-(%%sp)\n\tmove.l %2,-(%%sp)\n\tmove.w #0,-(%%sp)\n\t"
			 "move.w #0x4b,-(%%sp)\n\ttrap #1\n\tlea 16(%%sp),%%sp"
			 : "=r"(r) : "0"(0), "r"(path), "r"(cmd) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}

static long Pkill(short pid, short sig)
{
	register long r __asm__("d0");
	__asm__ volatile("move.w %3,-(%%sp)\n\tmove.w %2,-(%%sp)\n\tmove.w #0x111,-(%%sp)\n\ttrap #1\n\taddq.l #6,%%sp"
		: "=r"(r) : "0"(0), "r"(pid), "r"(sig) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}

/* the sound: the ring (half a second, the first form and rate the
   machine plays) filled with a tone, the DMA and the tick started; 0 when
   it can't */
static long rate;
static int play(void)
{
	const char *why;
	const long *rates;
	long n, room, i, ph = 0;
	int forms, form;
	if (!snd_init(&why)) {
		say(why);
		return 0;
	}
	forms = snd_formats();
	form = forms & SND_S8_MONO ? SND_S8_MONO : forms & SND_S8_STEREO ? SND_S8_STEREO : SND_S16_STEREO;
	n = snd_rate_list(&rates);
	rate = rates[n - 1];
	if (!snd_take() || !snd_open_raw(rate, form, rate / 2))
		return 0;
	room = snd_room();
	while (room > 0) {
		unsigned char *p = snd_raw_ptr(&n);
		int bpf = form == SND_S16_STEREO ? 4 : form == SND_S8_STEREO ? 2 : 1;
		if (n > room)
			n = room;
		for (i = 0; i < n * bpf; i++)
			p[i] = (unsigned char)((ph++ & 32) ? 0x20 : 0xe0);
		snd_wrote(n);
		room -= n;
	}
	feed_on(tick, 250);
	snd_play();
	return 1;
}

static void wait_ticks(long n)
{
	u32 t0 = tos_hz200();
	while ((long)(tos_hz200() - t0) < n) {
#ifdef SND_XB_ON
		if (snd_xb) {
			snd_poll();
			feed_poll();
		}
#endif
	}
}

static void child(char mode)
{
	crash_install("C:\\", "TERMSND", "1");
	term_install();
	if (!play()) {
		say("child: no sound here");
		Pterm(2);
	}
	wait_ticks(60);
	snprintf(line, sizeof(line), "child playing (%ld frames), now ends by %c", snd_played(), mode);
	say(line);
	if (mode == 'c')
		__asm__ volatile("illegal");
	if (mode == 'b')
		*(volatile long *)0x10L = 0;	/* (user mode: a bus error) */
	if (mode == 't')
		Pkill((short)trap1_w(0x10b), 15);
	Pterm(1);
}

int main(void)
{
	static char buf[4];
	static char cmd[16];
	const char *cl = cmd_line(), *prg;
	long h, n, v0, i0, r;
	char mode = 'c';
	if (!strncmp(cl, "child ", 6)) {
		child(cl[6]);
		return 0;
	}
	h = Fopen("C:\\TERMSND.INF", 0);
	if (h >= 0) {
		n = Fread((short)h, 1, buf);
		Fclose((short)h);
		if (n == 1)
			mode = buf[0];
	}
	snprintf(line, sizeof(line), "start: the child ends by %c", mode);
	say(line);
	Supexec(read_hw);
	v0 = vec134, i0 = iera;
	prg = Fsfirst("C:\\TERMSND.PRG", 0) == 0 ? "C:\\TERMSND.PRG" : "C:\\AUTO\\TERMSND.PRG";
	snprintf(cmd + 1, sizeof(cmd) - 1, "child %c", mode);
	cmd[0] = (char)strlen(cmd + 1);
	r = Pexec0(prg, cmd);
	snprintf(line, sizeof(line), "the child ended (%ld)", r);
	say(line);
	Supexec(read_hw);
	check(vec134 == v0, "Timer A's vector as before the child");
	check(iera == i0, "Timer A's interrupt as before the child (off)");
	check(dma == 0, "the DMA stopped");
	if ((get_cookie(0x5F534E44L) & 0x14) == 0x14) {	/* a Falcon's sound system */
		long l = Locksnd();
		check(l == 1, "the sound system free (Locksnd)");
		if (l == 1)
			Unlocksnd();
	}
	if (play()) {
		long p0 = snd_played();
		wait_ticks(100);
		snprintf(line, sizeof(line), "the next program plays: %ld frames in half a second at %ld Hz",
			 snd_played() - p0, rate);
		check(snd_played() - p0 > rate / 4, line);
		feed_off();
		snd_exit();
	} else
		check(0, "the next program plays: its sound taken");
	snprintf(line, sizeof(line), "done: %d failed", fails);
	say(line);
	return 0;
}
