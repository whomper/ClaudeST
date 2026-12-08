/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sndvol.c - the family's volume (snd.h: snd_vol_att, snd_set_volume,
 * snd_scale), EPlay's play.c (3 Nov 2026; logarithmic since 1.46, decided
 * 17 Nov 2026) without its ReplayGain and its FDI: 0 silent, SND_VOL_MAX
 * (24) full, 0 dB; each step 1.5 dB down from the top to 18 dB, then 3 dB
 * to 39, then 6 dB to 60 at 1. Who takes it, as EPlay found:
 *   the STE (its 68000: no gain on the samples)   its LMC1992, all of it
 *   the TT (a 68030 interpolating)                 the samples, all of it
 *   a Falcon's own sound (the matrix)              the samples, all of it, the
 *       codec at 0 dB: the matrix sends the sound to the DSP port as well
 *       as the DAC, and the codec's attenuation is the DAC's alone (EPlay,
 *       16 Nov 2026: the volume heard only at 0 on its digital output)
 *   the XBIOS's sound alone (the FireBee, a Milan) its codec to 22.5 dB, the
 *       rest on the samples
 * Silent (0): the codec's or the LMC's mute where they take part, and a
 * gain of 0. snd_scale puts a gain on a raw ring's bytes as they are
 * written: signed 8-bit through a table made at each new gain (a byte's
 * lookup, not a 68000's multiply), 16-bit big-endian by a multiply; over
 * 32768 (a program's own gain on top, EPlay's ReplayGain) clipped.
 */
#include "snd.h"

/* the step's attenuation in 1.5 dB steps (its index SND_VOL_MAX - v) */
static const unsigned char vol_att[SND_VOL_MAX] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 30, 34, 38, 40
};
/* 2^(-n/4) in Q15: each 1.505 dB, every fourth halving */
static const unsigned short quarter[4] = { 32768, 27554, 23170, 19484 };

int snd_vol_att(int v)
{
	return v >= SND_VOL_MAX ? 0 : v <= 0 ? vol_att[SND_VOL_MAX - 1] : vol_att[SND_VOL_MAX - v];
}

long snd_gain_of(int att)
{
	if (att <= 0)
		return 32768;
	if (att >= 60)
		return 0;
	return (long)(quarter[att & 3] >> (att >> 2));
}

long snd_set_att(int att, int mute)
{
	if (att < 0)
		att = 0;
	if (snd_dma8 && !snd_dma8_interp) {
		/* (the STE: its LMC1992, all of it; snd_dac_volume takes the
		   LMC's 80 dB, 2 dB steps, from 1.5 dB ones) */
		snd_dac_volume(mute ? 15 : att, mute);
		return 32768;
	}
	if (!SND_XB) {
		snd_dac_volume(0, 0);	/* (a Falcon's matrix, a TT: the samples, all of it) */
		return mute ? 0 : snd_gain_of(att);
	}
	/* the XBIOS's alone: its codec to 22.5 dB (15 steps), the rest on the samples */
	snd_dac_volume(mute ? 15 : att > 15 ? 15 : att, mute);
	return mute ? 0 : snd_gain_of(att > 15 ? att - 15 : 0);
}

long snd_set_volume(int v)
{
	return snd_set_att(snd_vol_att(v), v <= 0);
}

static signed char tab8[256];
static long tab_gain = -1;

void snd_scale(void *p, long bytes, int form, long gain)
{
	if (gain == 32768)
		return;		/* (as they are: bit for bit) */
	if (form == SND_S16_STEREO) {
		short *s = (short *)p, *e = s + bytes / 2;
		if (gain < 32768) {
			/* (below as it is: a 16 x 16 multiply, the 68000's muls.w;
			   no clipping can come) */
			short k = (short)gain;
			for (; s < e; s++)
				*s = (short)((long)*s * k >> 15);
			return;
		}
		for (; s < e; s++) {
			long x = (long)*s * gain >> 15;
			*s = (short)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
		}
		return;
	}
	if (gain != tab_gain) {
		int k;
		for (k = 0; k < 256; k++) {
			long x = (long)(signed char)k * gain >> 15;
			tab8[k] = (signed char)(x > 127 ? 127 : x < -128 ? -128 : x);
		}
		tab_gain = gain;
	}
	{
		unsigned char *b = (unsigned char *)p, *e = b + bytes;
		for (; b < e; b++)
			*b = (unsigned char)tab8[*b];
	}
}
