/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * g711.h - G.711's u-law and A-law, one byte a sample with about 14 bits'
 * range, decoded by a table: a code's 16-bit sample, as FFmpeg's pcm_mulaw
 * and pcm_alaw give it. EVideo's Gateway sends its sound so (videogate's
 * snd=m8m, m8s: a quarter of 16-bit stereo's bytes); the Atari expands it
 * into the DMA's 16-bit ring, a lookup a sample, no multiply (68000-clean).
 * The tables are tools/mkg711.py's (src/g711.c), checked by tests/g711.
 */
#ifndef G711_H
#define G711_H

extern const short g711_ulaw[256];	/* u-law code -> sample (-32124 .. 32124) */
extern const short g711_alaw[256];	/* A-law code -> sample (-32256 .. 32256) */

#endif
