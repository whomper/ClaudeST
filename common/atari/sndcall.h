/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * sndcall.h - the Falcon's XBIOS sound calls (Locksnd to Gpio) and their
 * constants, for snd.c and a program's own work at the matrix beyond it
 * (EPlay's FDI and its DSP's routing). From EPlay's snd.c.
 */
#ifndef SNDCALL_H
#define SNDCALL_H

#include "tos.h"

#define Locksnd()		trap14_w(128)
#define Unlocksnd()		trap14_w(129)
#define Soundcmd(m, d)		trap14_w6(130, (m), (d), 0, 0, 0, 0)
#define Setmode(m)		trap14_ww(132, (m))
#define Settracks(p, r)		trap14_w6(133, (p), (r), 0, 0, 0, 0)
#define Setmontracks(t)		trap14_ww(134, (t))
#define Buffoper(m)		trap14_ww(136, (m))
#define Devconnect(s, d, c, p, h) trap14_w6(139, (s), (d), (c), (p), (h), 0)
#define Buffptr(p)		trap14_wl(141, (long)(p))
#define Dsptristate(x, r)	trap14_w6(137, (x), (r), 0, 0, 0, 0)
#define Gpio(m, d)		trap14_w6(138, (m), (d), 0, 0, 0, 0)

#define DMAPLAY		0
#define DSPXMIT		1
#define DSPRECV		2
#define EXTOUT		4
#define DAC		8
#define CLK25M		0
#define CLKEXT		1
#define NO_SHAKE	1
#define STEREO8		0	/* (Setmode's) */
#define STEREO16	1
#define MONO8		2
#define PLAY_ENABLE	1
#define PLAY_REPEAT	2

/* four stereo tracks a frame, the music in the first: with one, the DMA
   put the left channel in the DSP port's other six slots as well, heard on
   the Analog 8's channels 3 to 8 (EPlay 0.19, a left-right test). The other
   three are zeros, written once when the ring is taken */
#define TRACKS		4

#endif
