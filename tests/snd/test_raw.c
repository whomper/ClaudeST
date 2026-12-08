/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_raw.c - a program's own ring (atari/snd.c's snd_open_raw): its
 * pause turns the ring so that the DMA, which starts again at the ring's
 * start, plays on from the frame it stopped at, nothing written lost or
 * played twice; and snd_quiet puts silence ahead of the DMA where the
 * program falls behind, a stretch counted once, its frames in snd_silent.
 * snd.c's own ring_rev, ring_turn and snd_quiet (build/raw.c, cut out of
 * it by the Makefile) against a model of the ring and the DMA.
 */
#include <stdio.h>
#include <string.h>

#define XBV(c) do { } while (0)
static long wpos, written, played, ring_n, room_guard;
static int fw_shift, snd_raw;
static char raw_quiet;
static long quiet_w;
static void *raw_buf;
static long snd_underruns, snd_first_under = -1, snd_silent;
#include "build/raw.c"

static int fails;
static void check(int ok, const char *what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

#define N 1000
static unsigned char buf[N * 4];

/* frames numbered as written (a frame's bytes the number's), the DMA
   reading from index p; pause at p, the ring turned: the DMA from 0 then
   reads the same frames on, for every frame size and place */
static void pause_case(int sh, long p, long lead)
{
	long i, k, n = N, start = 0, w;
	int fb = 1 << sh, ok = 1;
	char what[96];
	/* frames start..start+n-1 written over the ring, frame f at f % n */
	start = 5000 + p;		/* (the frame at index p: what plays next) */
	for (i = 0; i < n; i++) {
		long f = start - p + i;	/* (index i's frame, i >= p: those to play) */
		if (i < p)
			f += n;		/* (behind the DMA: written ahead, wrapped round) */
		memset(buf + i * fb, (int)(f & 0xff), (size_t)fb);
		if (fb > 1)
			buf[i * fb] = (unsigned char)(f >> 8);
	}
	w = (p + lead) % n;		/* the next frame to write */
	ring_turn(buf, n << sh, p << sh);
	k = w - p;
	if (k < 0)
		k += n;
	for (i = 0; i < n; i++) {
		long f = start + i;
		if (buf[i * fb + (fb > 1)] != (unsigned char)(f & 0xff) ||
		    (fb > 1 && buf[i * fb] != (unsigned char)(f >> 8)))
			ok = 0;
	}
	snprintf(what, sizeof(what), "pause at %ld of %d, %d bytes a frame: plays on in order, write at %ld", p, N,
		 fb, k);
	check(ok && k == lead % n, what);
}

int main(void)
{
	int sh;
	long ps[] = { 0, 1, 2, 499, 500, 998, 999 };
	unsigned i;
	for (sh = 0; sh <= 2; sh++)
		for (i = 0; i < sizeof(ps) / sizeof(ps[0]); i++)
			pause_case(sh, ps[i], 300);

	/* snd_quiet: a ring of 1000 frames, 4 bytes a frame, the guard 125 */
	memset(buf, 0x55, sizeof(buf));
	raw_buf = buf;
	ring_n = N;
	fw_shift = 2;
	room_guard = N / 8;
	snd_raw = 1;
	wpos = 900;
	written = 900;
	played = 850;			/* 50 ahead */
	snd_quiet(40);
	check(written == 900 && !snd_underruns && !snd_silent, "40 asked, 50 ahead: nothing put in");
	snd_quiet(200);
	check(written == 1050 && wpos == 50 && snd_silent == 150 && snd_underruns == 1 && snd_first_under == 850,
	      "200 asked, 50 ahead: 150 frames of silence across the ring's end, one underrun");
	{
		int z = 1;
		long j;
		for (j = 900 * 4; j < N * 4; j++)
			z &= buf[j] == 0;
		for (j = 0; j < 50 * 4; j++)
			z &= buf[j] == 0;
		check(z && buf[50 * 4] == 0x55 && buf[899 * 4 + 3] == 0x55, "the silence where it was put, nothing else");
	}
	snd_quiet(200);
	check(snd_underruns == 1 && snd_silent == 150, "again before the DMA moved: nothing, the same stretch");
	played = 1000;
	snd_quiet(200);
	check(snd_underruns == 1 && snd_silent == 300, "the same stretch: still one underrun, 150 more");
	played = 1100;
	written = 1400;			/* (the program wrote again: 300 ahead) */
	snd_quiet(200);
	played = 1350;
	snd_quiet(200);
	check(snd_underruns == 2, "behind again after catching up: a second underrun");
	played = 1400;
	written = 1400;
	snd_silent = 0;
	snd_quiet(5000);
	check(written - played == N - N / 8, "never past the ring less its guard");
	snd_raw = 0;
	written = played;
	snd_quiet(200);
	check(written == played, "snd_open's ring: nothing");
	printf("test_raw: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
