/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * voltime.c - VOLT.PRG: snd_scale's time on the machine (run.py, an 8 MHz
 * ST): a second of 8-bit mono at 12.5 kHz (12,517 bytes) at a middle step,
 * a second of 8-bit stereo at 25 kHz, and a quarter second of 16-bit stereo
 * at 49 kHz, each 20 times, by the 200 Hz clock; the table's making apart.
 * NatFeats: "VOLT ...", then "VOLT done".
 */
#include <stdio.h>
#include "tos.h"
#include "snd.h"

long nf_on = 1;
static unsigned char buf[50068];

/* (sndvol.c's split isn't timed here: the hardware's stand-ins) */
int snd_dma8, snd_dma8_interp, snd_xb;
void snd_dac_volume(int att, int mute) { (void)att, (void)mute; }

static void timed(const char *what, long bytes, int form, long gain)
{
	char l[120];
	u32 t0;
	int i;
	snd_scale(buf, 2, form, gain);	/* (the table made first, for 8-bit) */
	t0 = tos_hz200();
	for (i = 0; i < 20; i++)
		snd_scale(buf, bytes, form, gain);
	snprintf(l, sizeof(l), "VOLT %s: %ld ms a second of sound\n", what, (long)(tos_hz200() - t0) * 5 / 20 * (form == SND_S16_STEREO ? 4 : 1));
	nf_debug(l);
}

int main(void)
{
	char l[80];
	u32 t0;
	int i;
	for (i = 0; i < (int)sizeof(buf); i++)
		buf[i] = (unsigned char)i;
	t0 = tos_hz200();
	for (i = 0; i < 20; i++) {
		snd_scale(buf, 2, SND_S8_MONO, 8192 + i);	/* (a new gain each: the table made again) */
	}
	snprintf(l, sizeof(l), "VOLT the 8-bit table: %ld ms each\n", (long)(tos_hz200() - t0) * 5 / 20);
	nf_debug(l);
	timed("8-bit mono, 12517 Hz", 12517, SND_S8_MONO, 16384);
	timed("8-bit stereo, 25033 Hz", 50066, SND_S8_STEREO, 16384);
	timed("16-bit stereo, 49170 Hz (a quarter second, times 4)", 49170, SND_S16_STEREO, 16384);
	nf_debug("VOLT done\n");
	return 0;
}
