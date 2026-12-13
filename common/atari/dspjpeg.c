/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dspjpeg.c - the Falcon's DSP56001 for pic.c's JPEGs: loads dsp/jpeg.a56
 * through the DSP's bootstrap and trades words with it through the host
 * port, as dspec.c does for the elliptic curves. The DSP is locked with
 * the XBIOS for the whole picture (a TLS handshake meanwhile does its
 * arithmetic on the 68030); a busy or missing DSP means the 68030 does
 * the picture.
 *
 * The host port is reached in supervisor mode: the scan's words go in one
 * Supexec and each MCU's pixels come back in another, so the program's
 * polls between them run in user mode as ever (Super for the whole
 * picture would have to leave it at the very stack depth it entered it).
 * jpeg.a56 is in two parts: the bootstrap loads the first, which loads
 * the rest (LOADP) into external memory.
 *
 * dsp/dither.a56 dithers pictures to the screen's pens (pic_dither) the
 * same way. A picture that ended cleanly leaves its program at its
 * commands: the next one for the same program asks it (PING, "JPG" or
 * "DTH" back) rather than resetting the DSP and loading it again; any
 * other program there (TLS's) takes the PING for nothing and doesn't
 * answer.
 */
#include "tos.h"
#include "dspjpeg.h"
#include "../dsp/jpeg_prog.h"
#include "../dsp/dither_prog.h"
#ifndef PIC_NO_PNG
#include "../dsp/png_prog.h"
#endif

#pragma GCC diagnostic ignored "-Warray-bounds"	/* fixed hardware addresses */

#define HZ200   (*(volatile unsigned long *)0x4baL)
#define HISR    (*(volatile unsigned char *)0xffffa202L)
#define HTX32   (*(volatile unsigned long *)0xffffa204L)	/* 0, then the word's 3 bytes */
#define HTXH    (*(volatile unsigned char *)0xffffa205L)	/* the word's bytes */
#define HTXM    (*(volatile unsigned char *)0xffffa206L)
#define HTXL    (*(volatile unsigned char *)0xffffa207L)
#define HTX16   (*(volatile unsigned short *)0xffffa206L)	/* its low 2 */

long get_cookie(long id);

static int lock, alive;			/* alive: the program left at its commands, + 1 */
static int held;			/* 1 from a Dsp_Lock we took to its Dsp_Unlock */
/* a Supexec's work */
static const unsigned long *io_w;
static unsigned short *io_s;
static unsigned char *io_b;
static long io_n, io_pitch;
static int io_cols, io_rows;
static const unsigned short *io_w16;
static const unsigned char *io_a;
static unsigned long io_head;		/* the MCU's word from the DSP */

int dspjpeg_present(void)
{
	return (get_cookie(0x5F534E44L) & 8) != 0;	/* _SND: a DSP56001 */
}

/* the rest in supervisor mode. A word waits at most a second: an MCU
   takes the DSP well under a millisecond */
static int wait_bit(int bit)
{
	unsigned long t0 = HZ200;
	while (!(HISR & bit))
		if (HZ200 - t0 > 200) {
			pic_dsp_failed = 1;
			return 0;
		}
	return 1;
}

static void sup_put(void)
{
	const unsigned long *w = io_w;
	long n = io_n;
	while (n-- > 0) {
		if (!(HISR & 2) && !wait_bit(2))
			return;
		HTX32 = *w++;
	}
}

/* 16-bit words: the top byte 0 once (it stays), then the low two of
   each */
static void sup_put16(void)
{
	const unsigned short *w = io_w16;
	long n = io_n;
	if (!(HISR & 2) && !wait_bit(2))
		return;
	HTXH = 0;
	while (n-- > 0) {
		if (!(HISR & 2) && !wait_bit(2))
			return;
		HTX16 = *w++;
	}
}

#ifndef PIC_NO_PNG
/* R G B bytes, three to a word (a PNG's row) */
static const unsigned char *io_b3;
static void sup_put24(void)
{
	const unsigned char *b = io_b3;
	long n = io_n;
	while (n-- > 0) {
		if (!(HISR & 2) && !wait_bit(2))
			return;
		HTXH = b[0];
		HTX16 = *(const unsigned short *)(b + 1);	/* M and L in one (the 68030 reads it unaligned) */
		b += 3;
	}
}
#endif

/* pixels: as put16, or with an alpha a 3-byte word each, its top byte
   1 for a pixel under half solid */
static void sup_putpx(void)
{
	const unsigned short *w = io_w16;
	const unsigned char *a = io_a;
	long n = io_n;
	if (a == 0) {
		sup_put16();
		return;
	}
	while (n-- > 0) {
		if (!(HISR & 2) && !wait_bit(2))
			return;
		HTXH = *a++ < 128;
		HTX16 = *w++;
	}
}

/* the MCU's word: 0, its pixels follow */
static int head(void)
{
	if (!(HISR & 1) && !wait_bit(1))
		return 0;
	io_head = (unsigned long) HTXH << 16;
	io_head |= (unsigned long) HTXM << 8;
	io_head |= HTXL;
	return io_head == 0;
}

/* A picture's destination must be memory the system gave out: the DSP's
   words are written in supervisor mode, where a NULL or stale pointer
   (a picture let go while a turn was given in the middle of its decoding)
   writes over the vectors at $0 or over ROM and nothing bombs at once
   (EWeb 0.73, a crash.log of 7 Nov 2026). ST RAM is _membot to phystop,
   TT RAM $01000000 to ramtop (when ramvalid says it); anything else is
   refused: the DSP is given up for the picture (pic_dsp_failed), the CPU
   does it, and pic_dsp_bad says which address it was. */
unsigned long pic_dsp_bad;

static int dest_ok(const void *d, long span)
{
	unsigned long a = (unsigned long) d, e = a + span;
	unsigned long membot = *(volatile unsigned long *) 0x432, phystop = *(volatile unsigned long *) 0x42E;
	if (a >= membot && e <= phystop && e >= a)
		return 1;
	if (*(volatile unsigned long *) 0x5A8 == 0x1357BD13UL) {
		unsigned long ramtop = *(volatile unsigned long *) 0x5A4;
		if (a >= 0x01000000UL && e <= ramtop && e >= a)
			return 1;
	}
	pic_dsp_bad = a ? a : 1;
	pic_dsp_failed = 1;
	return 0;
}

/* Each word is waited for: jpeg.a56 sends them from its host interrupt
   while it decodes the next MCU, so one may come late (an interrupt
   waits out a REP) */
static void sup_get16(void)
{
	unsigned short *d = io_s, *o;
	int r, c;
	if (io_rows > 0 && !dest_ok(d, (io_rows - 1) * io_pitch * 2 + io_cols * 2L))
		return;
	if (!head())
		return;
	for (r = 0; r < io_rows; r++, d += io_pitch)
		for (c = io_cols, o = d; c > 0; c--) {
			if (!(HISR & 1) && !wait_bit(1))
				return;
			*o++ = HTX16;
		}
}

static void sup_get24(void)
{
	unsigned char *d = io_b, *o;
	int r, c;
	if (io_rows > 0 && !dest_ok(d, (io_rows - 1) * io_pitch + io_cols * 3L))
		return;
	if (!head())
		return;
	for (r = 0; r < io_rows; r++, d += io_pitch)
		for (c = io_cols, o = d; c > 0; c--) {
			if (!(HISR & 1) && !wait_bit(1))
				return;
			/* its 3 bytes (a long from $A204 is 4 bus cycles, and
			   Hatari doesn't answer it) */
			*o++ = HTXH;
			*o++ = HTXM;
			*o++ = HTXL;
		}
}

/* a moment, for the reset: reads of the host port, a quarter of a
   microsecond or more each, so 1 ms at least */
static void spin(void)
{
	int i;
	for (i = 0; i < 4000; i++)
		(void) HISR;
}

static void sup_reset(void)
{
	trap14_ww(30, 0x10);			/* Ongibit: hold the DSP in reset */
	spin();
	trap14_ww(29, ~0x10);			/* Offgibit: it starts its bootstrap */
	spin();
}

/* the program there? A PING, and its name back within a millisecond */
static int io_alive;
static unsigned long io_name;
static void sup_ping(void)
{
	int i;
	io_alive = 0;
	for (i = 0; i < 4000 && !(HISR & 2); i++)
		;
	if (!(HISR & 2))
		return;
	HTX32 = 5;
	for (i = 0; i < 4000 && !(HISR & 1); i++)
		;
	if (HISR & 1) {
		unsigned long v = (unsigned long) HTXH << 16;
		v |= (unsigned long) HTXM << 8;
		v |= HTXL;
		io_alive = v == io_name;
	}
}

static void put(const unsigned long *w, long n)
{
	if (pic_dsp_failed)
		return;
	io_w = w;
	io_n = n;
	Supexec(sup_put);
}

static void put16(const unsigned short *w, long n)
{
	if (pic_dsp_failed)
		return;
	io_w16 = w;
	io_n = n;
	Supexec(sup_put16);
}

#ifndef PIC_NO_PNG
static void put24(const unsigned char *b, long n)
{
	if (pic_dsp_failed)
		return;
	io_b3 = b;
	io_n = n;
	Supexec(sup_put24);
}
#endif

static void putpx(const unsigned short *px, const unsigned char *alpha, long n)
{
	if (pic_dsp_failed)
		return;
	io_w16 = px;
	io_a = alpha;
	io_n = n;
	Supexec(sup_putpx);
}

static unsigned long get16(unsigned short *d, int cols, int rows, long pitch)
{
	if (pic_dsp_failed)
		return 0;
	io_s = d;
	io_cols = cols;
	io_rows = rows;
	io_pitch = pitch;
	io_head = 0;
	Supexec(sup_get16);
	return io_head;
}

static unsigned long get24(unsigned char *d, int cols, int rows, long pitch)
{
	if (pic_dsp_failed)
		return 0;
	io_b = d;
	io_cols = cols;
	io_rows = rows;
	io_pitch = pitch;
	io_head = 0;
	Supexec(sup_get24);
	return io_head;
}

/* a program for the DSP: the 512 words the bootstrap loads and starts,
   the rest it loads (LOADP), and the name it answers a PING with */
typedef struct {
	const unsigned long *boot, *rest;
	unsigned long at, n, name;
} DSPPROG;

static const DSPPROG prog_jpeg = { dsp_jpeg_prog, dsp_jpeg_prog_ext, DSP_JPEG_PROG_EXT_AT, DSP_JPEG_PROG_EXT_N,
				   0x4A5047UL };	/* "JPG" */
static const DSPPROG prog_dither = { dsp_dither_prog, dsp_dither_prog_ext, DSP_DITHER_PROG_EXT_AT,
				     DSP_DITHER_PROG_EXT_N, 0x445448UL };	/* "DTH" */
#ifndef PIC_NO_PNG
static const DSPPROG prog_png = { dsp_png_prog, dsp_png_prog_ext, DSP_PNG_PROG_EXT_AT, DSP_PNG_PROG_EXT_N,
				  0x504E47UL };		/* "PNG" */
#endif

static int begin_prog(int prog, const DSPPROG *pg)
{
	unsigned long ext[3];
	if (pg == 0)
		return 0;			/* not linked: the CPU's way */
	lock = (short)trap14_w(104);		/* Dsp_Lock: its word, -1 refused */
	if (lock == -1)
		return 0;			/* another program has it */
	held = lock == 0;
	pic_dsp_failed = 0;
	if (alive == prog + 1) {
		alive = 0;
		io_name = pg->name;
		Supexec(sup_ping);
		if (io_alive) {
			alive = prog + 1;
			return 2;
		}
	}
	alive = prog + 1;
	/* reset (bit 4 of the sound chip's port A, through the XBIOS: see
	   dsprsa.c); then the bootstrap loads 512 words and starts them */
	Supexec(sup_reset);
	put(pg->boot, 512);
	ext[0] = 6;				/* LOADP: the rest */
	ext[1] = pg->at;
	ext[2] = pg->n;
	put(ext, 3);
	put(pg->rest, (long) pg->n);
	return 1;
}

static int begin(int prog)
{
#ifndef PIC_NO_PNG
	if (prog == PIC_DSP_PNG)
		return begin_prog(prog, &prog_png);
#endif
	return begin_prog(prog, prog == PIC_DSP_JPEG ? &prog_jpeg : &prog_dither);
}

static int begin_jpeg(int prog)
{
	return begin_prog(prog, prog == PIC_DSP_JPEG ? &prog_jpeg : 0);
}

static void end(int clean)
{
	if (!clean || pic_dsp_failed)
		alive = 0;
	if (held) {
		held = 0;
		trap14_w(105);			/* Dsp_Unlock */
	}
}

/* for a program's terminate or crash handler: the DSP given back if a
   picture's decode holds it (a crash in the middle of one left it locked
   for every program after: EPlay's tester, 15 Nov 2026); nothing
   otherwise. The DSP's program is forgotten, so the next picture loads it
   again */
void pic_dsp_give_back(void)
{
	if (held) {
		held = 0;
		alive = 0;
		trap14_w(105);			/* Dsp_Unlock */
	}
}

#ifndef PIC_NO_PNG
const PIC_DSP dspjpeg_port = { begin, end, put, put16, putpx, get16, get24, put24 };
#else
const PIC_DSP dspjpeg_port = { begin, end, put, put16, putpx, get16, get24, 0 };	/* no PNG: no put24 */
#endif
const PIC_DSP dspjpeg_port_jpeg = { begin_jpeg, end, put, put16, putpx, get16, get24, 0 };	/* JPEG only: no put24 */
