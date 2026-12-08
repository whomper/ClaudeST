/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * resamp.h - signed 16-bit sound at one rate made another, as 16-bit
 * stereo: a file's 44.1 or 48 kHz at the rate the machine's sound plays
 * (the Falcon's 49170 or 24585, the FireBee's XBIOS's), on the CPU.
 * EPlay's cmp_put (its MP3s and AACs on the CPU, ui/play.c) with its state
 * in a struct and its output to the caller's buffer, its arithmetic as it
 * was, so its bytes don't change (tests/resamp runs the old code beside
 * it): straight lines between the input's samples, a 16.16 step, the
 * fraction in Q15 so the product fits 32 bits on a 68000; mono made
 * stereo; the place and the last sample kept from one piece to the next.
 * EVideo's Direct (VDEC's AAC) and EPlay take it. (EPlay's sinc on the
 * FireBee, mp3rss, and snd.c's 8-bit step stay where they are.)
 */
#ifndef RESAMP_H
#define RESAMP_H

typedef struct {
	unsigned long step;	/* input samples an output sample, 16.16 */
	unsigned long pos;	/* the next output's place past prev, 16.16: from 65536 the next input */
	short prev[2];		/* the last input sample, left and right */
} RESAMP;

/* in_rate made out_rate (1 to 65535 each): from the start, the line
   from silence (EPlay's play_open) */
void rs_init(RESAMP *r, long in_rate, long out_rate);
/* the line starting again at the next input, the last sample kept (EPlay's
   jump: a few samples dropped, no click) */
void rs_restart(RESAMP *r);
/* the most stereo samples rs_run makes of n */
long rs_most(const RESAMP *r, long n);
/* n samples a channel (ch 1 or 2, interleaved) made stereo samples at out,
   big-endian as the machine keeps a short (rs_most(r, n) of room): how many */
long rs_run(RESAMP *r, const short *in, long n, int ch, short *out);

#endif
