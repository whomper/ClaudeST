/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * vdecovl.h - VDEC.OVL as a program loads it (vdec.h's decoding, FFmpeg's
 * in an overlay: vdecovl/, two, each shipped as VDEC.OVL: vdec.ovl, the
 * standard package's, for a 68060 (the CT63), a 68040 or the V4SA's
 * 68080; vdecfb.ovl, the FireBee package's, for its ColdFire). Its text
 * starts with VDEC_OVL; what it takes of the program (memory, strings,
 * printf: common's libc) is placed when it is loaded by common's ovl_imports (tools/mkovl.py's list vdec_imports).
 * Loaded when a video opens and let go when it closes: its 380 KB of
 * tables (BSS) held only while a video plays.
 */
#ifndef VDECOVL_H
#define VDECOVL_H

#include "vdec.h"

#define VDEC_OVL_MAGIC 0x56444331UL	/* "VDC1" */
#define VDEC_OVL_ABI   1		/* vdec.h's calls as they are */

typedef struct {
	unsigned long magic, abi;
	const char *version;		/* "1.00 (FFmpeg 7.1)" */
	VDEC *(*open)(VDEC_READ read, void *u, long size, int want, VDEC_INFO *info, char *err, int errlen);
	int (*next)(VDEC *d, VDEC_OUT *o, char *err, int errlen);
	int (*seek)(VDEC *d, long ms);
	void (*close)(VDEC *d);
} VDEC_OVL;

#endif
