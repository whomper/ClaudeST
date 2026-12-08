/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_route.c - where the matrix sends the sound (atari/sndroute.h, from EPlay): the
 * Falcon's own output (the codec) only on its own clock, or on an external
 * clock with no FDI's driver; on the FDI's clock the DSP port alone, a WAV
 * or AIFF played by the DMA at its own rate as much as an MP3 (the codec on
 * the FDI's clock plays white noise).
 *
 * Then snd_route against a model of the matrix as the Falcon has it: each
 * destination keeps its source until a Devconnect names that destination,
 * each source its clock. The codec plays noise when its adder takes the
 * matrix and the DAC's source runs on the FDI's clock. EPlay 1.69 sent the sound
 * to the port alone and left the DAC on the source it had: after a play
 * on the Falcon's clock the codec still took the DMA, now on the FDI's
 * clock, and the Falcon's analogue output gave noise (the owner, 4 Dec
 * 2026). The model plays 1.69's way first and must find that noise.
 */
#include <stdio.h>
#include "sndroute.h"

#define DMAPLAY 0
#define DSPXMIT 1

static int dest_src[4] = { 0, 0, 0, 0 };	/* DMAREC, DSPRECV, EXTOUT, DAC: the source each takes (TOS's start: the DMA) */
static int src_clk[4];				/* each source's clock */
static int adder_on = 1;			/* the codec's adder takes the matrix */

static void sr_connect(int src, int dst, int clk, int pre)
{
	int b;
	(void)pre;
	src_clk[src] = clk;
	for (b = 0; b < 4; b++)
		if (dst & (1 << b))
			dest_src[b] = src;
}

static void sr_dac_away(int away)
{
	adder_on = !away;
}

/* 1.69's: the port alone, the DAC left as it was */
static void route_169(int src, int ext, int fdi, int pre)
{
	sr_connect(src, snd_to_dac(ext, fdi) ? SR_DAC | SR_EXTOUT : SR_EXTOUT, ext ? SR_CLKEXT : SR_CLK25M, pre);
}

/* the Falcon's analogue output: noise when the codec takes a source on the external clock */
static int noise(void)
{
	return adder_on && src_clk[dest_src[3]] == SR_CLKEXT;
}

static void reset(void)
{
	int i;
	for (i = 0; i < 4; i++) {
		dest_src[i] = 0;
		src_clk[i] = SR_CLK25M;
	}
	adder_on = 1;
}

int main(void)
{
	static const struct {
		int ext, fdi, dac;
		const char *what;
	} t[] = {
		{ 0, 0, 1, "the Falcon's clock, no FDI: the codec" },
		{ 0, 1, 1, "the Falcon's clock, the FDI there (a rate it hasn't): the codec" },
		{ 1, 0, 1, "an external clock alone (a CAC): the codec, as Cubase Audio" },
		{ 1, 1, 0, "the FDI's clock (a WAV, an AIFF or an MP3 at 44.1 or 48 kHz): the port alone" },
	};
	int i, bad = 0;
	for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++) {
		int got = snd_to_dac(t[i].ext, t[i].fdi);
		printf("%s  %s\n", got == t[i].dac ? "ok  " : "FAIL", t[i].what);
		bad += got != t[i].dac;
	}
	{
		/* plays one after another: src, ext, fdi */
		static const struct {
			int n, p[3][3];
			const char *what;
		} q[] = {
			{ 2, { { DMAPLAY, 0, 1 }, { DMAPLAY, 1, 1 } }, "a WAV on the Falcon's clock, then a WAV on the FDI's" },
			{ 2, { { DSPXMIT, 0, 1 }, { DMAPLAY, 1, 1 } }, "an MP3 resampled, then a WAV on the FDI's clock" },
			{ 2, { { DMAPLAY, 0, 1 }, { DSPXMIT, 1, 1 } }, "a WAV on the Falcon's clock, then an MP3 on the FDI's" },
			{ 3, { { DMAPLAY, 1, 1 }, { DSPXMIT, 1, 1 }, { DMAPLAY, 1, 1 } }, "the FDI's clock throughout" },
		};
		for (i = 0; i < (int)(sizeof(q) / sizeof(q[0])); i++) {
			int k, n169, n;
			reset();
			for (k = 0; k < q[i].n; k++)
				route_169(q[i].p[k][0], q[i].p[k][1], q[i].p[k][2], 1);
			n169 = noise();
			reset();
			for (k = 0; k < q[i].n; k++)
				snd_route(q[i].p[k][0], q[i].p[k][1], q[i].p[k][2], 1);
			n = noise();
			printf("%s  %s: silent (1.69's way: %s)\n", n ? "FAIL" : "ok  ", q[i].what, n169 ? "noise" : "silent");
			bad += n;
			if (i == 0 && !n169) {
				printf("FAIL  the model doesn't show 1.69's noise\n");
				bad++;
			}
		}
		/* and back on the Falcon's clock: the codec takes the sound again */
		reset();
		snd_route(DMAPLAY, 1, 1, 1);
		snd_route(DMAPLAY, 0, 1, 1);
		{
			int ok = adder_on && dest_src[3] == DMAPLAY && src_clk[DMAPLAY] == SR_CLK25M;
			printf("%s  the FDI's clock, then the Falcon's: the codec plays the DMA again\n", ok ? "ok  " : "FAIL");
			bad += !ok;
		}
		reset();
		snd_route(DSPXMIT, 1, 1, 1);
		snd_route(DSPXMIT, 1, 0, 1);
		{
			int ok = adder_on && dest_src[3] == DSPXMIT;
			printf("%s  an external clock with no FDI (a CAC): the codec too, as Cubase Audio\n", ok ? "ok  " : "FAIL");
			bad += !ok;
		}
	}
	printf(bad ? "test_route: %d failed\n" : "test_route: all passed\n", bad);
	return bad != 0;
}
