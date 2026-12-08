/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * resamp.c - resamp.h: EPlay's cmp_put (ui/play.c, 1.70), its sums as
 * they were. An output between the last sample and this one, at pos's
 * fraction of the way; pos steps on until it passes this sample, then
 * counts from it.
 */
#include "resamp.h"

void rs_init(RESAMP *r, long in_rate, long out_rate)
{
	r->step = ((unsigned long)in_rate << 16) / (unsigned long)out_rate;
	if (!r->step)
		r->step = 1;
	r->pos = 65536UL;
	r->prev[0] = r->prev[1] = 0;
}

void rs_restart(RESAMP *r)
{
	r->pos = 65536UL;
}

long rs_most(const RESAMP *r, long n)
{
	/* (outputs before each input: pos from below 65536 + step, so at most
	   65536 / step + 1 each; n << 16 in 32 bits up to 32767 samples) */
	return n * (long)(65536UL / r->step + 1) + 1;
}

long rs_run(RESAMP *r, const short *in, long n, int ch, short *out)
{
	unsigned long pos = r->pos, step = r->step;
	short pl = r->prev[0], pr = r->prev[1];
	long i, k = 0;
	for (i = 0; i < n; i++) {
		short l = in[i * ch], rr = ch == 2 ? in[i * ch + 1] : l;
		while (pos < 65536UL) {
			long f = (long)(pos >> 1);	/* (Q15: the product stays in 32 bits) */
			out[0] = (short)(pl + (((long)(l - pl) * f) >> 15));
			out[1] = (short)(pr + (((long)(rr - pr) * f) >> 15));
			out += 2;
			k++;
			pos += step;
		}
		pos -= 65536UL;
		pl = l;
		pr = rr;
	}
	r->pos = pos;
	r->prev[0] = pl;
	r->prev[1] = pr;
	return k;
}
