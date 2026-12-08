/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * VIDBENCH.TTP: how fast an Atari shows video a Pi has already decoded,
 * scaled, reduced to the screen's own format and coded as the 16-pixel
 * groups that changed (videnc.py's .VID). 68000 code for every machine.
 * It plays the file in a window at the screen's top left, in the mode the
 * desktop is in (run.py boots the machine in the mode the format needs),
 * setting the palette for st4 and f8, as fast as it can, three ways:
 *   mem   the frames already in memory (as many as fit): the copy alone;
 *   copy  each frame copied from memory into a buffer first, then shown:
 *         a network stack handing over what it received costs at least
 *         that copy;
 *   disk  each frame read with Fread as it is shown (on Hatari's GEMDOS
 *         drive the transfer itself costs no emulated time: this is the
 *         calls' cost, not a disk's).
 * Each on the 200 Hz clock: frames, ms, frames a second, average and
 * worst ms a frame, bytes; the window's words added after the last frame
 * against the sum videnc.py worked out (the frames shown right). Lines go
 * to the emulator's console as "VID ...", the last "VID done".
 *
 *   VIDBENCH.TTP [file]     (every C:\VID\*.VID by name when none is given)
 */
#include <stdio.h>
#include <string.h>
#include "tos.h"

long nf_on = 1;		/* a test program: NatFeats always (nf.S's is 0) */

const u8 *vid_frame(const u8 *src, u8 *row, long stride, long upr, long shift);

static char line[200];
static u8 hdr[64];
static u8 pal[768];
static u8 *scr;			/* the window's first byte */
static long stride;		/* the screen's bytes a line */
static int fmt, w, h, nframes, key, npal, upr, shift, gbytes;
static u32 want_sum;
static long vdo;

static void say(const char *s)
{
	nf_debug(s);
	nf_debug("\n");
}

static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static u32 be32(const u8 *p) { return (u32)be16(p) << 16 | be16(p + 2); }

/* Line-A's variables: planes, bytes a line, the screen's size */
static char *linea(void)
{
	register char *a0 __asm__("a0");
	__asm__ volatile(".word 0xa000" : "=r"(a0) : : "d0", "d1", "d2", "a1", "a2", "memory", "cc");
	return a0;
}

static void hide_mouse(void)
{
	__asm__ volatile(".word 0xa00a" : : : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

static void show_mouse(void)
{
	char *la = linea();
	(*(short **)(la + 8))[0] = 0;	/* INTIN[0] 0: shown whatever the count of hides */
	__asm__ volatile(".word 0xa009" : : : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}

/* the palette, straight into the hardware's registers (and back after) */
static unsigned long saved[256];
static int pal_n;

static void sup_pal_set(void)
{
	int i;
	for (i = 0; i < pal_n; i++) {
		int r = pal[i * 3], g = pal[i * 3 + 1], b = pal[i * 3 + 2];
		if (vdo >= 0x30000L) {		/* Falcon: RRRRRR00 GGGGGG00 00000000 BBBBBB00 */
			volatile unsigned long *f = (volatile unsigned long *)0xffff9800L;
			saved[i] = f[i];
			f[i] = (unsigned long)(r & 0xfc) << 24 | (unsigned long)(g & 0xfc) << 16 | (b & 0xfc);
		} else if (vdo >= 0x20000L) {	/* TT: 0RGB, 4 bits a gun */
			volatile unsigned short *t = (volatile unsigned short *)0xffff8400L;
			saved[i] = t[i];
			t[i] = (unsigned short)((r >> 4) << 8 | (g >> 4) << 4 | (b >> 4));
		} else {			/* ST, STE: each gun's 4 bits as 3210 -> 0321 */
			volatile unsigned short *s = (volatile unsigned short *)0xffff8240L;
#define STE(v) ((((v) >> 5) & 7) | (((v) >> 4) & 1) << 3)
			saved[i] = s[i];
			s[i] = (unsigned short)(STE(r) << 8 | STE(g) << 4 | STE(b));
		}
	}
}

static void sup_pal_back(void)
{
	int i;
	for (i = 0; i < pal_n; i++) {
		if (vdo >= 0x30000L)
			((volatile unsigned long *)0xffff9800L)[i] = saved[i];
		else if (vdo >= 0x20000L)
			((volatile unsigned short *)0xffff8400L)[i] = (unsigned short)saved[i];
		else
			((volatile unsigned short *)0xffff8240L)[i] = (unsigned short)saved[i];
	}
}

static void clear(void)
{
	int y;
	for (y = 0; y < h; y++)
		memset(scr + y * stride, 0, (size_t)(upr << shift));
}

static u32 screen_sum(void)
{
	u32 s = 0;
	int y, x;
	for (y = 0; y < h; y++) {
		const u16 *p = (const u16 *)(scr + y * stride);
		for (x = 0; x < (upr << shift) / 2; x++)
			s += p[x];
	}
	return s;
}

static u32 t_all, worst, nbytes;
static int shown;
static u32 t_last;

static void begin(void)
{
	clear();
	t_all = t_last = tos_ms();
	worst = nbytes = 0;
	shown = 0;
}

static void one(const u8 *rec)
{
	u32 now;
	vid_frame(rec + 4, scr, stride, upr, shift);
	nbytes += be32(rec) + 4;
	shown++;
	now = tos_ms();
	if (now - t_last > worst)
		worst = now - t_last;
	t_last = now;
}

static void report(const char *how, int all)
{
	u32 ms = t_last - t_all, s = screen_sum();
	unsigned long fps100 = ms ? (unsigned long)shown * 100000UL / ms : 0;
	snprintf(line, sizeof(line), "VID %s: %d frames, %lu ms, %lu.%02lu fps, average %lu ms, worst %lu ms, %lu bytes, %s",
		 how, shown, (unsigned long)ms, fps100 / 100, fps100 % 100,
		 (unsigned long)(shown ? ms / shown : 0), (unsigned long)worst, (unsigned long)nbytes,
		 !all ? "sum not checked (not every frame)" : s == want_sum ? "sum ok" : "SUM WRONG");
	say(line);
}

static long biggest(void)
{
	long st, tt;
	if (vdo < 0x20000L)		/* TOS 1.0x has no Mxalloc */
		return (long)Malloc(-1L);
	st = (long)Mxalloc(-1L, 0);
	tt = (long)Mxalloc(-1L, 1);
	return tt > st ? tt : st;
}

static void *take(long n)
{
	void *p = 0;
	if (vdo >= 0x20000L)
		p = Mxalloc(n, 3);	/* TT RAM where there is some: no screen to share the bus with */
	if (!p || (long)p < 0)
		p = Malloc(n);
	return (long)p > 0 ? p : 0;
}

static int play(const char *name)
{
	char *la;
	int planes, sw, sh, i, all;
	long fh, n, room, maxrec, used;
	u8 *buf, *stage, *p;
	u32 off;

	tos_ms();			/* the clock measured before anything is timed */
	vdo = get_cookie(0x5F56444FL);	/* _VDO */
	la = linea();
	planes = *(short *)la;
	stride = *(short *)(la + 2);
	sw = *(short *)(la - 12);
	sh = *(short *)(la - 4);
	fh = Fopen(name, 0);
	if (fh < 0) {
		snprintf(line, sizeof(line), "VID no %s", name);
		say(line);
		return 1;
	}
	Fread((short)fh, 64, hdr);
	fmt = be16(hdr + 6);
	w = be16(hdr + 8);
	h = be16(hdr + 10);
	nframes = be16(hdr + 14);
	key = be16(hdr + 16);
	npal = be16(hdr + 18);
	want_sum = be32(hdr + 20);
	if (npal)
		Fread((short)fh, (npal * 3 + 1) & ~1, pal);
	off = 64 + ((npal * 3 + 1) & ~1);
	upr = w / 16;
	gbytes = fmt * 2;
	for (shift = 0; (1 << shift) < gbytes; shift++)
		;
	snprintf(line, sizeof(line), "VID %s: format %d, %dx%d, %d frames at %u.%02u fps, %s; screen %dx%d, %d planes, "
		 "%ld bytes a line, _VDO %08lx", name, fmt, w, h, nframes, be16(hdr + 12) / 100, be16(hdr + 12) % 100,
		 key ? "key" : "delta", sw, sh, planes, stride, (unsigned long)vdo);
	say(line);
	if (memcmp(hdr, "AVID", 4) || planes != fmt || sw < w || sh < h) {
		say("VID the screen doesn't hold this format");
		Fclose((short)fh);
		return 1;
	}
	scr = (u8 *)trap14_w(2);	/* Physbase */
	maxrec = 4 + 2 + (long)h * (4 + (upr << shift));
	stage = take(maxrec);
	room = biggest() - 96 * 1024L;	/* some left for TOS */
	buf = room > maxrec ? take(room) : 0;
	if (!stage || !buf) {
		say("VID not enough memory");
		if (stage)
			Mfree(stage);
		Fclose((short)fh);
		return 1;
	}
	/* as many whole frames as fit */
	n = Fread((short)fh, room, buf);
	used = 0;
	for (i = 0, p = buf; i < nframes; i++) {
		if (p + 4 > buf + n || p + 4 + be32(p) > buf + n)
			break;
		p += 4 + be32(p);
	}
	used = i;
	all = used == nframes;
	snprintf(line, sizeof(line), "VID in memory: %ld of %d frames (%ld KB free for them)", used, nframes, room / 1024);
	say(line);

	hide_mouse();
	Cconws("\033f");		/* the console's cursor off: its blink writes into the window */
	pal_n = npal;
	if (npal)
		Supexec(sup_pal_set);

	begin();
	for (i = 0, p = buf; i < used; i++, p += 4 + be32(p))
		one(p);
	report("mem", all);

	begin();
	for (i = 0, p = buf; i < used; i++, p += 4 + be32(p)) {
		memcpy(stage, p, 4 + be32(p));
		one(stage);
	}
	report("copy", all);

	begin();
	Fseek((long)off, (short)fh, 0);
	for (i = 0; i < nframes; i++) {
		if (Fread((short)fh, 4, stage) != 4)
			break;
		if (be32(stage) > (u32)maxrec - 4 || Fread((short)fh, (long)be32(stage), stage + 4) != (long)be32(stage))
			break;
		one(stage);
	}
	report("disk", i == nframes);
	Fclose((short)fh);

	if (npal)
		Supexec(sup_pal_back);
	show_mouse();
	Cconws("\033e");
	Mfree(buf);
	Mfree(stage);
	return 0;
}

static char names[16][16];

int main(void)
{
	const char *arg = cmd_line();
	static DTA dta;
	static char path[40];
	int n = 0, i;
	if (*arg) {
		play(arg);
		say("VID done");
		return 0;
	}
	/* no file named: every C:\VID\*.VID in turn, by name */
	Fsetdta(&dta);
	if (Fsfirst("C:\\VID\\*.VID", 0) == 0)
		do
			strcpy(names[n++], dta.d_fname);
		while (n < 16 && Fsnext() == 0);
	for (i = 0; i < n; i++) {
		int j, k = i;
		for (j = i + 1; j < n; j++)
			if (strcmp(names[j], names[k]) < 0)
				k = j;
		if (k != i) {
			strcpy(path, names[i]);
			strcpy(names[i], names[k]);
			strcpy(names[k], path);
		}
		snprintf(path, sizeof(path), "C:\\VID\\%s", names[i]);
		play(path);
	}
	if (!n)
		say("VID no C:\\VID\\*.VID");
	say("VID done");
	return 0;
}
