/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_sndvol.c - atari/sndvol.c on the build machine, under ASan: the
 * steps EPlay's (its vol_att, byte for byte, and its play_vol_att), the
 * gain of each, the split between the hardware and the samples on each
 * kind of machine (the STE, the TT, a Falcon's matrix, the XBIOS's sound
 * alone; snd_dac_volume a stand-in that says what it was given), and the
 * scaling of a ring's bytes at 0, a middle step, as they are and over it
 * (clipped), signed 8-bit and 16-bit.
 */
#include <stdio.h>
#include <string.h>
#include "snd.h"

int snd_dma8, snd_dma8_interp, snd_xb;
static int dac_att = -1, dac_mute = -1, dac_calls;
void snd_dac_volume(int att, int mute) { dac_att = att, dac_mute = mute, dac_calls++; }

static int checks, failed;
static void check(int ok, const char *what)
{
	checks++;
	failed += !ok;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static void machine(int dma8, int interp, int xb)
{
	snd_dma8 = dma8, snd_dma8_interp = interp, snd_xb = xb;
	dac_att = dac_mute = -1, dac_calls = 0;
}

int main(void)
{
	/* EPlay's vol_att (play.c, 1.46 on), its index VOL_MAX - v */
	static const unsigned char eplay[24] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 30, 34,
						 38, 40 };
	int v, same = 1;
	long g;
	char what[120];
	for (v = 1; v <= SND_VOL_MAX; v++)
		same &= snd_vol_att(v) == eplay[SND_VOL_MAX - v];
	check(same && SND_VOL_MAX == 24, "the steps EPlay's, byte for byte (24, 1.5 dB to 18 dB, 3 dB to 39, 6 dB to 60)");
	check(snd_vol_att(0) == 40 && snd_vol_att(-3) == 40 && snd_vol_att(99) == 0, "out of range: its ends");
	check(snd_gain_of(0) == 32768 && snd_gain_of(4) == 16384 && snd_gain_of(8) == 8192 && snd_gain_of(1) == 27554 &&
	      snd_gain_of(40) == 32 && snd_gain_of(60) == 0, "the gains: 2^(-n/4) in Q15, each fourth a half");
	{
		long last = 40000;
		int down = 1;
		for (v = SND_VOL_MAX; v >= 1; v--) {
			long x = snd_gain_of(snd_vol_att(v));
			down &= x < last;
			last = x;
		}
		check(down, "each step down quieter than the one above");
	}

	/* the split */
	machine(1, 0, 0);
	g = snd_set_volume(12);
	check(g == 32768 && dac_att == snd_vol_att(12) && dac_mute == 0, "the STE: its LMC1992 takes all of it, the samples as they are");
	g = snd_set_volume(0);
	check(g == 32768 && dac_mute == 1, "the STE, silent: the LMC muted");
	machine(1, 1, 0);
	g = snd_set_volume(12);
	check(g == snd_gain_of(snd_vol_att(12)) && dac_att == 0, "the TT: all of it on the samples");
	machine(0, 0, 0);
	g = snd_set_volume(6);
	snprintf(what, sizeof(what), "a Falcon's matrix: all on the samples (%ld), the codec at 0 dB", g);
	check(g == snd_gain_of(snd_vol_att(6)) && dac_att == 0 && dac_mute == 0, what);
	g = snd_set_volume(0);
	check(g == 0 && dac_att == 0 && dac_mute == 0, "a Falcon's matrix, silent: a gain of 0, the codec as it is");
	machine(0, 0, 1);
	g = snd_set_volume(20);		/* (4 steps, 6 dB: within the codec's 15) */
	check(snd_vol_att(20) == 4 && g == 32768 && dac_att == 4, "the XBIOS's sound alone, 6 dB: the codec takes it all");
	g = snd_set_volume(3);		/* (34 steps, 51 dB: 15 on the codec, 19 on the samples) */
	check(snd_vol_att(3) == 34 && g == snd_gain_of(19) && dac_att == 15 && dac_mute == 0,
	      "the XBIOS's sound alone, 51 dB: 22.5 on the codec, the rest on the samples");
	g = snd_set_volume(0);
	check(g == 0 && dac_mute == 1, "the XBIOS's sound alone, silent: muted, a gain of 0");
	machine(0, 0, 0);
	check(snd_set_volume(SND_VOL_MAX) == 32768 && snd_set_volume(99) == 32768, "full: the samples as they are");

	/* an attenuation of its own (a program's cut added: past the table's 40) */
	machine(1, 0, 0);
	g = snd_set_att(46, 0);
	check(g == 32768 && dac_att == 46 && dac_mute == 0, "snd_set_att on the STE, 46 steps (past the table): all to its LMC");
	g = snd_set_att(46, 1);
	check(g == 32768 && dac_mute == 1, "snd_set_att muted on the STE: the LMC muted");
	machine(0, 0, 0);
	g = snd_set_att(70, 0);
	check(g == 0 && dac_att == 0, "snd_set_att on a Falcon's matrix, 70 steps (105 dB): a gain of 0, the codec at 0 dB");
	g = snd_set_att(5, 1);
	check(g == 0 && dac_mute == 0, "snd_set_att muted on a Falcon's matrix: a gain of 0");
	g = snd_set_att(-4, 0);
	check(g == 32768, "a negative attenuation taken as 0 (a boost goes on the gain returned)");
	machine(0, 0, 1);
	g = snd_set_att(50, 0);
	check(g == snd_gain_of(35) && dac_att == 15 && dac_mute == 0, "snd_set_att on the XBIOS's sound alone, 50 steps: 15 on the codec, 35 on the samples");
	g = snd_set_att(3, 1);
	check(g == 0 && dac_mute == 1 && dac_att == 15, "snd_set_att muted on the XBIOS's sound alone: muted, a gain of 0");
	machine(1, 0, 0);
	check(snd_set_volume(10) == 32768 && dac_att == snd_vol_att(10), "snd_set_volume is snd_set_att of its step");

	/* the scaling */
	{
		signed char b8[6] = { 0, 100, -100, 127, -128, 1 }, c8[6];
		short b16[6] = { 0, 30000, -30000, 32767, -32768, 1 }, c16[6];
		memcpy(c8, b8, 6), memcpy(c16, b16, 12);
		snd_scale(c8, 6, SND_S8_MONO, 32768);
		snd_scale(c16, 12, SND_S16_STEREO, 32768);
		check(!memcmp(c8, b8, 6) && !memcmp(c16, b16, 12), "as they are (32768): untouched, bit for bit");
		snd_scale(c8, 6, SND_S8_MONO, 0);
		snd_scale(c16, 12, SND_S16_STEREO, 0);
		check(!c8[0] && !c8[1] && !c8[2] && !c8[3] && !c8[4] && !c16[1] && !c16[4], "0: silence");
		memcpy(c8, b8, 6), memcpy(c16, b16, 12);
		snd_scale(c8, 6, SND_S8_STEREO, 16384);
		snd_scale(c16, 12, SND_S16_STEREO, 16384);
		check(c8[1] == 50 && c8[2] == -50 && c8[4] == -64 && c16[1] == 15000 && c16[2] == -15000 && c16[4] == -16384,
		      "a half (6 dB): halved, 8- and 16-bit");
		memcpy(c8, b8, 6), memcpy(c16, b16, 12);
		snd_scale(c8, 6, SND_S8_MONO, 65536);
		snd_scale(c16, 12, SND_S16_STEREO, 65536);
		check(c8[1] == 127 && c8[2] == -128 && c8[5] == 2 && c16[1] == 32767 && c16[2] == -32768 && c16[5] == 2,
		      "twice (a program's own gain over it): clipped, not wrapped round");
		memcpy(c8, b8, 6);
		snd_scale(c8, 6, SND_S8_MONO, 8192);
		snd_scale(c8, 6, SND_S8_MONO, 8192);
		check(c8[1] == 6 && c8[2] == -7, "the 8-bit table made again only for a new gain (twice a quarter: a sixteenth)");
	}
	printf("sndvol: %d of %d checks passed\n", checks - failed, checks);
	return failed != 0;
}
