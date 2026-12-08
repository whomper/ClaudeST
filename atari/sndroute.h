/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sndroute.h - where the matrix sends the sound: the Falcon's own output
 * (the codec, DAC) or the DSP port alone (EXTOUT).
 *
 * The codec runs on the clock the matrix gives it. On the Falcon's own
 * clock it plays the sound; on the FDI's clock (44.1 or 48 kHz from its
 * receiver) it plays white noise (0.9, an MP3; 3 Dec 2026, a WAV or AIFF
 * played by the DMA at its own rate). So with the FDI's driver there the
 * port alone takes a sound on the external clock, whichever way it is
 * played; an external clock with no FDI's driver (a clock alone, such as
 * Cubase Audio's CAC: nothing digital to take the port's sound) the codec
 * too, as Cubase Audio plays there.
 */
#ifndef SNDROUTE_H
#define SNDROUTE_H

/* 1 when the codec takes the sound: ext, the external clock; fdi, the FDI's driver answers */
static inline int snd_to_dac(int ext, int fdi)
{
	return !ext || !fdi;
}

/* the matrix's numbers (XBIOS Devconnect) */
#define SR_ADC 3		/* a source: the codec's own input */
#define SR_EXTOUT 4		/* destinations */
#define SR_DAC 8
#define SR_CLK25M 0
#define SR_CLKEXT 1

/* the includer's: Devconnect(src, dst, clk, pre, NO_SHAKE); the codec's
   adder told to take nothing (away 1) or as the volume has it (0) */
static void sr_connect(int src, int dst, int clk, int pre);
static void sr_dac_away(int away);

/*
 * The sound from src (the DMA or the DSP) to the matrix. The matrix keeps
 * each destination's source until a Devconnect names that destination:
 * src sent to the port alone left the codec taking what it took before,
 * the DMA or the DSP of an earlier play on the Falcon's clock, now on the
 * FDI's, and the Falcon's analogue output gave noise still (1.69, 4 Dec
 * 2026). So where the codec can't take the sound it is given the ADC, on
 * the Falcon's own clock, and its adder takes nothing: silent.
 */
static inline void snd_route(int src, int ext, int fdi, int pre)
{
	if (snd_to_dac(ext, fdi)) {
		sr_connect(src, SR_DAC | SR_EXTOUT, ext ? SR_CLKEXT : SR_CLK25M, pre);
		sr_dac_away(0);
	} else {
		sr_connect(SR_ADC, SR_DAC, SR_CLK25M, 1);
		sr_dac_away(1);
		sr_connect(src, SR_EXTOUT, SR_CLKEXT, pre);
	}
}

#endif
