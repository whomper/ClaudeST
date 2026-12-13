/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * PICSLICE.PRG (68030: pic.c with libjpeg-turbo, EWeb's build, and the
 * Falcon's DSP through atari/dspjpeg.c), PICSLI0.PRG (68000: TJpgDec
 * and jpegdc, the 68000 programs' build, no DSP; with PSL_DSP, the DSP's
 * baseline JPEGs through atari/dspjpeg.c: a 68000 program on a Falcon),
 * for run.py. C:\P.JPG is a progressive photo, C:\B.JPG a baseline one.
 *
 * With the DSP (PICSLICE on a Falcon), first the stops: B's first decode
 * (the DSP's check among it) stopped by pic_poll at its second turn, B
 * again whole, B stopped half way, B whole once more; after each the
 * DSP's state (pic_dsp_state) and pic_dsp_failed. A stop must leave the
 * DSP in use.
 *
 * Then the slices: P, then B (with the DSP and on the 68030), decoded at
 * its size and at half of it, on the DSP where there is one and on the
 * CPU, with a pic_poll that answers 1 and notes the time since the one
 * before on the 200 Hz clock (5 ms steps): the decode's time, its turns
 * and the longest stretch between two of them (from the start and to the
 * end too), which turn ended it, and the stretch to the first turn.
 * Lines go to the emulator's console as "PSL ...", the last "PSL done".
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "tos.h"
#include "plat.h"
#include "pic.h"
#ifdef PSL_DSP
#include "dspjpeg.h"
#endif

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

unsigned long pf_ms(void) { return tos_ms(); }

static char line[200];

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
}

static unsigned char *load(const char *path, long *n)
{
	long h = Fopen(path, 0), len;
	unsigned char *d;
	if (h < 0)
		return NULL;
	len = Fseek(0L, (int)h, 2);
	Fseek(0L, (int)h, 0);
	d = malloc((size_t)len + 1);
	if (d != NULL && Fread((int)h, len, d) != len) {
		free(d);
		d = NULL;
	}
	Fclose((int)h);
	*n = len;
	return d;
}

/* pic_poll: the stretches (first: to the first turn), and a stop at turn
   stop_at (0: never) */
static unsigned long last, worst, worst_at, turns, stop_at, first;

static int gap_poll(void)
{
	unsigned long t = tos_ms();
	turns++;
	if (turns == 1)
		first = t - last;
	if (t - last > worst) {
		worst = t - last;
		worst_at = turns;
	}
	last = t;
	return turns != stop_at;
}

/* one decode: its time; the stretches in worst, worst_at, turns */
static PIC *decode(const unsigned char *d, long n, int w, int h, int *why, unsigned long *ms)
{
	unsigned long t0;
	PIC *p;
	turns = worst = worst_at = first = 0;
	pic_poll = gap_poll;
	t0 = last = tos_ms();
	p = pic_decode(d, n, w, h, 3L << 20, why);
	*ms = tos_ms() - t0;
	if (turns == 0)
		first = *ms;
	if (*ms - (last - t0) > worst) {
		worst = *ms - (last - t0);	/* (the last turn to the end) */
		worst_at = turns + 1;
	}
	pic_poll = NULL;
	return p;
}

#ifdef PSL_DSP
static void stops(const unsigned char *d, long n)
{
	static const char *const what[4] = { "the first decode, stopped at turn 2", "whole", "stopped half way",
					     "whole again" };
	unsigned long ms, whole = 0;
	int k, why;
	for (k = 0; k < 4; k++) {
		PIC *p;
		stop_at = k == 0 ? 2 : k == 2 ? whole / 2 : 0;
		p = decode(d, n, 0, 0, &why, &ms);
		if (k == 1)
			whole = turns;
		snprintf(line, sizeof(line), "PSL stop B %s: %s in %lu ms, %lu turns; then on the %s, pic_dsp_failed %d",
			 what[k], p != NULL ? "decoded" : pic_why_text(why), ms, turns, pic_dsp_state(), pic_dsp_failed);
		say(line);
		pic_free(p);
	}
	stop_at = 0;
}
#endif

static void slices(const char *name, const unsigned char *d, long n, const char *by)
{
	long sw = 0, sh = 0;
	int k, why;
	if (!pic_size(d, n, &sw, &sh))
		return;
	for (k = 0; k < 2; k++) {
		int w = (int)(k ? sw / 2 : sw), h = (int)(k ? sh / 2 : sh);
		unsigned long ms;
		PIC *p = decode(d, n, w, h, &why, &ms);
		snprintf(line, sizeof(line), "PSL slice %s %dx%d by the %s: %s in %lu ms, %lu turns, longest %lu ms "
			 "(to turn %lu), to the first %lu ms", name, w, h, by, p != NULL ? "decoded" : pic_why_text(why), ms,
			 turns, worst, worst_at, first);
		say(line);
		pic_free(p);
	}
}

int main(void)
{
	long np = 0, nb = 0;
	unsigned char *dp = load("C:\\P.JPG", &np), *db = load("C:\\B.JPG", &nb);
	snprintf(line, sizeof(line), "PSL %s, P %ld bytes, B %ld bytes", PSL_NAME, np, nb);
	say(line);
	if (dp == NULL || db == NULL) {
		say("PSL no P.JPG or B.JPG");
		say("PSL done");
		return 1;
	}
#ifdef PSL_DSP
#ifdef PIC_LIBJPEG
#define PSL_CPU "68030"
#else
#define PSL_CPU "68000"
#endif
	if (dspjpeg_present()) {
		pic_dsp = &dspjpeg_port;
		stops(db, nb);
		slices("P", dp, np, "DSP");
		slices("B", db, nb, "DSP");
		pic_dsp = NULL;
	}
	slices("P", dp, np, PSL_CPU);
	slices("B", db, nb, PSL_CPU);
#else
	slices("P", dp, np, "68000");
	slices("B", db, nb, "68000");
#endif
	free(dp);
	free(db);
	say("PSL done");
	return 0;
}
