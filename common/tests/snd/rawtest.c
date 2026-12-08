/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * rawtest.c - RAWT.PRG, a program's own ring (snd_open_raw) on the
 * machine: run from C:\AUTO by run.py, its findings on the emulator's
 * console (NatFeats). Each form the machine takes, at one of its rates:
 * frames numbered as written (a sample the frame's number, as 16 or 8
 * bits), so that what the DMA reads at its place says which frame it
 * plays; that must be the counter's (snd_played), within a few frames,
 * before a pause, after the resume (the ring turned) and on. The counter
 * keeps to the rate and stands still while paused, and the sound system
 * is free then (Locksnd answers another program); with nothing written,
 * snd_quiet's silence is what plays, one underrun.
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"
#include "snd.h"
#include "sndcall.h"

static char line[220];
static int fails;

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
}

static void check(int ok, const char *what)
{
	snprintf(line, sizeof(line), "RAWT %s %s", ok ? "ok  " : "FAIL", what);
	say(line);
	fails += !ok;
}

static long dma_addr;
static long read_dma(void)
{
	volatile unsigned char *c = (volatile unsigned char *)0xffff8909L;
	snd_update();
	dma_addr = (long)c[0] << 16 | (long)c[2] << 8 | c[4];
	return 0;
}

static int form_sh(int form)
{
	return form == SND_S16_STEREO ? 2 : form == SND_S8_STEREO ? 1 : 0;
}

static unsigned char *ring_at;	/* the ring's start, from the first snd_raw_ptr */
static long wf;			/* frames written */

static void fill(int form)
{
	long room = snd_room(), n, i;
	int sh = form_sh(form);
	while (room > 0) {
		unsigned char *p = snd_raw_ptr(&n);
		if (n > room)
			n = room;
		for (i = 0; i < n; i++, wf++) {
			if (sh == 2) {
				p[0] = p[2] = (unsigned char)(wf >> 8);
				p[1] = p[3] = (unsigned char)wf;
				p += 4;
			} else if (sh == 1) {
				p[0] = (unsigned char)(wf >> 8);	/* (the number in 16 bits) */
				p[1] = (unsigned char)wf;
				p += 2;
			} else
				*p++ = (unsigned char)wf;
		}
		snd_wrote(n);
		room -= n;
	}
}

/* the frame number the DMA reads now, less the counter's: 0 when they agree */
static long lag(int form, long ring_n)
{
	int sh = form_sh(form);
	long off, pl;
	Supexec(read_dma);
	pl = snd_played();
	off = (dma_addr - (long)ring_at) >> sh;
	if (off < 0 || off >= ring_n)
		return 99999;
	{
		unsigned char *q = ring_at + (off << sh);
		if (sh >= 1)
			return (short)((q[0] << 8 | q[1]) - (pl & 0xffff));
		return (signed char)(q[0] - (unsigned char)pl);
	}
}

static long n_read, n_off, last_lag;	/* (readings, those over tol frames out, the last) */
/* (how far the count may be from the DMA's register: a few frames; the
   XBIOS's sound alone counts by the 200 Hz clock between Buffptr's words,
   so a tick's frames there, sndfb.c) */
static long tol;

static void wait_ticks(long n, int form, long ring_n, int writing, long *worst)
{
	u32 t0 = tos_hz200();
	while ((long)(tos_hz200() - t0) < n) {
		long l;
		if (snd_xb)
			snd_poll();	/* (the XBIOS's sound alone: Buffptr, as a GEM turn asks it) */
		Supexec(read_dma);
		if (writing == 1)
			fill(form);
		else if (writing == 2)
			snd_quiet(ring_n / 4);
		if (worst) {
			l = lag(form, ring_n);
			last_lag = l;
			if (l < 0)
				l = -l;
			n_read++;
			if (l > tol)
				n_off++;
			if (l > *worst)
				*worst = l;
		}
	}
}

static void one(long rate, int form, const char *name)
{
	long ring_n = rate / 4, worst = 0, p0, p1, n;
	char what[120];
	u32 t0;
	wf = 0;
	tol = snd_xb ? rate / 200 + 64 : 16;
	if (!snd_take()) {
		check(0, "the sound taken");
		return;
	}
	if (!snd_open_raw(rate, form, ring_n)) {
		snprintf(what, sizeof(what), "%s at %ld Hz opened", name, rate);
		check(0, what);
		return;
	}
	ring_at = snd_raw_ptr(&n);
	fill(form);
	snd_play();
	t0 = tos_hz200();
	n_read = n_off = 0;
	wait_ticks(200, form, ring_n, 1, &worst);
	p0 = snd_played();
	snprintf(what, sizeof(what), "%s at %ld Hz: %ld frames in %ld ticks; the DMA's frame at the count, %ld of %ld readings over %ld out (the most %ld, the last %ld)",
		 name, rate, p0, (long)(tos_hz200() - t0), n_off, n_read, tol, worst, last_lag);
	check(p0 > rate * 9 / 10 && p0 < rate * 11 / 10 && n_off * 50 <= n_read && last_lag >= -tol && last_lag <= tol, what);
	snd_pause();
	p0 = snd_played();
	n = 1;
	if (!snd_dma8) {		/* (the Falcon's: the TT's and STE's have no lock) */
		n = Locksnd();
		if (n == 1)
			Unlocksnd();
	}
	wait_ticks(100, form, ring_n, 0, 0);
	p1 = snd_played();
	snprintf(what, sizeof(what), "%s paused: the count still (%ld, %ld), the sound free (Locksnd %ld)", name, p0,
		 p1, n);
	check(p0 == p1 && snd_paused() && n == 1, what);
	check(snd_resume() == 1, "resumed");
	worst = 0;
	n_read = n_off = 0;
	wait_ticks(200, form, ring_n, 1, &worst);
	p1 = snd_played();
	snprintf(what, sizeof(what), "%s after the resume: %ld frames on; the DMA's frame at the count, %ld of %ld readings over %ld out (the most %ld, the last %ld)",
		 name, p1 - p0, n_off, n_read, tol, worst, last_lag);
	check(p1 - p0 > rate * 9 / 10 && p1 - p0 < rate * 11 / 10 && n_off * 50 <= n_read && last_lag >= -tol && last_lag <= tol, what);
	wait_ticks(200, form, ring_n, 2, 0);
	{
		int sh = form_sh(form);
		unsigned char *q;
		long off;
		Supexec(read_dma);
		off = (dma_addr - (long)ring_at) >> sh;
		q = ring_at + (off << sh);
		snprintf(what, sizeof(what), "%s, nothing written: %ld underrun, %ld frames of silence, it plays %d",
			 name, snd_underruns, snd_silent, q[0]);
		check(snd_underruns == 1 && snd_silent > rate / 2 && q[0] == 0 && snd_played() - p1 > rate * 9 / 10, what);
	}
	snd_close();
	snd_give();
}

int main(void)
{
	const char *why = "";
	const long *r;
	int n, f;
	nf_on = 1;
	if (!snd_init(&why)) {
		check(0, why);
		say("RAWT done");
		return 1;
	}
	n = snd_rate_list(&r);
	f = snd_formats();
	snprintf(line, sizeof(line), "RAWT forms $%x, %d rates from %ld to %ld Hz%s", f, n, r[0], r[n - 1],
		 snd_xb ? " (the XBIOS's sound alone)" : snd_dma8 ? " (the 8-bit DMA)" : "");
	say(line);
	if (f & SND_S16_STEREO)
		one(r[0], SND_S16_STEREO, "16-bit stereo");
	if (f & SND_S8_STEREO)
		one(r[n > 1], SND_S8_STEREO, "8-bit stereo");
	if (f & SND_S8_MONO)
		one(r[n > 1], SND_S8_MONO, "8-bit mono");
	snd_exit();
	snprintf(line, sizeof(line), "RAWT done: %d failed", fails);
	say(line);
	return 0;
}
