/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * scrfmt.h - a picture's pixels in a true colour screen's own format
 * (EPlay's, 1 Dec 2026, shared with the media library's window, libgem.c,
 * 6 Dec 2026: pictures in the screen's colours, 16, 256 or true
 * colour). The pictures are kept as 5-6-5 (art.c's cache, pic.c's); a
 * screen of more than 8 planes takes each pixel as its VDI describes it
 * (NVDI's vq_scrninfo: where each colour's bits go, and whether its bytes
 * are swapped), or, where the VDI doesn't say, as the machine's own
 * screen keeps it: the Falcon's 5-6-5, 24 bits R G B, 32 bits x R G B.
 */
#ifndef SCRFMT_H
#define SCRFMT_H

typedef struct {
	short planes;			/* 15, 16, 24 or 32 */
	short bytes;			/* a pixel's bytes: 2, 3 or 4 */
	short swap;			/* its bytes the other way round (Intel's order) */
	short plain565;			/* the Falcon's own: the picture's words as they are */
	short bits[3];			/* red, green, blue: how many bits each */
	unsigned long tr[32], tg[64], tb[32];	/* a 5-6-5 channel's value: its bits in the pixel */
	const char *from;		/* (the log) "the VDI's" or the machine's own */
} SCRFMT;

/* the format from vq_scrninfo's 272 words (info), or, info 0 or not a
   true colour answer for these planes, the default for planes; 0 where
   planes is no true colour EPlay draws (8 or fewer) */
int scrfmt_set(SCRFMT *f, int planes, const short *info);

/* n pixels of 5-6-5 (the machine's order) into dst, the screen's format */
void scrfmt_row(const SCRFMT *f, const unsigned short *src, int n, unsigned char *dst);

#endif
