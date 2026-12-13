/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_pic.c - the pictures (src/pic.c) on the build machine, for run.py:
 *
 *   test_pic FILE W H OUT     decoded at W x H (0 0: its own size) into
 *                             OUT: "w h how scale\n", then R G B A bytes
 *                             ("-": nothing written, for counting the
 *                             decoder's instructions under QEMU)
 *   test_pic -d FILE W H OUT  the same, then dithered to the 16 colours
 *                             of the Falcon's standard palette: OUT gets
 *                             each pixel's pen colour (-D: to 256, a 6x6x6
 *                             cube, greys and the 16)
 *   test_pic -X FILE...       (test_pic_dsp) each picture dithered on the
 *                             DSP and on the 68030, to 4, 16 and 256
 *                             colours, at its size and at 61 x 37: the
 *                             same pens to the bit; prints how many
 *   test_pic -T A W H B W H   (test_pic_dsp, test_pic_tjdsp) A's DSP
 *                             decode stopped at each of its turns, B
 *                             decoded after each: still on the DSP
 *   test_pic -r FILE...       robustness: each file cut short at many
 *                             lengths and with bytes changed, decoded at
 *                             three sizes (AddressSanitizer and UBSan
 *                             watch); prints how many decoded
 *
 * Built with WITH_DSP_SIM (test_pic_dsp), libjpeg-turbo's JPEGs go to
 * dsp/jpeg.a56 on Hatari's DSP core (dsp_sim.c); PIC_DSP_CYCLES=1 prints
 * its cycles and the words each way to stderr.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pic.h"

#ifdef WITH_DSP_SIM
const PIC_DSP *sim_dsp(void);
extern unsigned long long sim_cycles, sim_pc[1536];
extern unsigned long sim_in, sim_out;
#endif

static unsigned char *load(const char *path, long *n)
{
	FILE *f = fopen(path, "rb");
	unsigned char *d;
	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	*n = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc((size_t) *n + 1);
	if (d != NULL && fread(d, 1, (size_t) *n, f) != (size_t) *n) {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

static const unsigned char vga16[16][3] = {
	{ 255, 255, 255 }, { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 },
	{ 0, 255, 255 }, { 170, 170, 170 }, { 85, 85, 85 }, { 170, 0, 0 }, { 0, 170, 0 }, { 170, 170, 0 },
	{ 0, 0, 170 }, { 170, 0, 170 }, { 0, 170, 170 }, { 0, 0, 0 }
};

/* -m's two pens: black and white, the order a monochrome screen has */
static const unsigned char bw[2][3] = { { 255, 255, 255 }, { 0, 0, 0 } };

/* -D's 256 colours */
static unsigned char pal256[256][3];

static void make256(void)
{
	int k;
	memcpy(pal256, vga16, sizeof vga16);
	for (k = 0; k < 216; k++) {
		pal256[16 + k][0] = (unsigned char) (k / 36 * 51);
		pal256[16 + k][1] = (unsigned char) (k / 6 % 6 * 51);
		pal256[16 + k][2] = (unsigned char) (k % 6 * 51);
	}
	for (k = 232; k < 256; k++)
		pal256[k][0] = pal256[k][1] = pal256[k][2] = (unsigned char) ((k - 232) * 11);
}

static int one(const char *file, int w, int h, const char *out, int dither)
{
	long n, i;
	int why;
	unsigned char *d = load(file, &n), *pens = NULL;
	PIC *p;
	FILE *f;
	if (d == NULL) {
		fprintf(stderr, "%s: can't read\n", file);
		return 2;
	}
	p = pic_decode(d, n, w, h, 16L << 20, &why);
	free(d);
	if (p == NULL) {
		printf("%s: %s\n", file, pic_why_text(why));
		return 1;
	}
	if (dither) {
		static PIC_PAL pal;
		if (dither == 3) {
			pic_pal_init(&pal, 2, bw);
		} else if (dither == 2) {
			make256();
			pic_pal_init(&pal, 256, (const unsigned char (*)[3]) pal256);
		} else {
			pic_pal_init(&pal, 16, vga16);
		}
		pens = malloc((size_t) p->w * p->h);
		pic_dither(p, &pal, pens);
	}
	if (strcmp(out, "-") == 0) {
		free(pens);
		pic_free(p);
		return 0;
	}
	f = fopen(out, "wb");
	fprintf(f, "%d %d %d %d\n", p->w, p->h, p->how, p->scale);
	for (i = 0; i < (long) p->w * p->h; i++) {
		unsigned v = p->px[i];
		unsigned char px[4];
		if (pens != NULL) {
			memcpy(px, dither == 3 ? bw[pens[i]] : dither == 2 ? pal256[pens[i]] : vga16[pens[i]], 3);
		} else {
			/* 5-6-5 back to 8 bits a component, the top bits repeated */
			px[0] = (unsigned char) (((v >> 8) & 0xF8) | (v >> 13));
			px[1] = (unsigned char) (((v >> 3) & 0xFC) | ((v >> 9) & 3));
			px[2] = (unsigned char) (((v << 3) & 0xF8) | ((v >> 2) & 7));
		}
		px[3] = p->alpha != NULL ? p->alpha[i] : 255;
		fwrite(px, 1, 4, f);
	}
	fclose(f);
	free(pens);
	pic_free(p);
	return 0;
}

static int robust(int argc, char **argv)
{
	static const int sizes[3][2] = { { 0, 0 }, { 13, 7 }, { 300, 200 } };
	long tried = 0, decoded = 0;
	int a;
	for (a = 0; a < argc; a++) {
		long n, cut, k;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL)
			continue;
		for (cut = 0; cut <= n; cut += cut < 64 ? 1 : n / 40 + 1) {
			for (k = 0; k < 3; k++) {
				PIC *p = pic_decode(d, cut, sizes[k][0], sizes[k][1], 4L << 20, NULL);
				tried++;
				if (p != NULL)
					decoded++;
				pic_free(p);
			}
		}
		/* bytes changed: a few at a time, from a fixed seed */
		srand(1);
		for (k = 0; k < 60; k++) {
			unsigned char *e = malloc((size_t) n);
			int j;
			PIC *p;
			memcpy(e, d, (size_t) n);
			for (j = 0; j < 4; j++)
				e[rand() % n] = (unsigned char) rand();
			p = pic_decode(e, n, sizes[k % 3][0], sizes[k % 3][1], 4L << 20, NULL);
			tried++;
			if (p != NULL)
				decoded++;
			pic_free(p);
			free(e);
		}
		free(d);
	}
	printf("robust: %ld tries, %ld decoded\n", tried, decoded);
	return 0;
}

/* pic_poll for -s: counts its calls; 0 at call stop_at (0: never) */
static long polls, stop_at;

static int count_poll(void)
{
	return ++polls != stop_at;
}

/* in slices: each picture decoded and dithered with turns taken comes
   out as without them; turns come every 16 rows or fewer (a picture of
   48 rows or more has some), and a turn that says stop stops the decode
   (PIC_STOPPED) and the dither */
static int slices(int argc, char **argv)
{
	static PIC_PAL pal;
	long tried = 0, bad = 0, stopped = 0, every_row = 0, every_16 = 0;
	int a, k;
#ifdef WITH_DSP_SIM
	pic_dsp_dither = 0;	/* the 68030's (the DSP's takes no turns: -X compares it) */
#endif
	make256();
	for (a = 0; a < argc; a++) {
		long n;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL)
			continue;
		for (k = 0; k < 2; k++) {
			int why, w = k ? 61 : 0, h = k ? 37 : 0;
			PIC *p, *q;
			size_t np;
			unsigned char *x, *y;
			long dp;
			pic_poll = NULL;
			p = pic_decode(d, n, w, h, 4L << 20, &why);
			if (p == NULL)
				continue;
			polls = 0;
			stop_at = 0;
			pic_poll = count_poll;
			q = pic_decode(d, n, w, h, 4L << 20, &why);
			tried++;
			np = (size_t) p->w * p->h;
			if (q == NULL || q->w != p->w || q->h != p->h || memcmp(p->px, q->px, np * 2) != 0 ||
			    (p->alpha == NULL) != (q->alpha == NULL) ||
			    (p->alpha != NULL && memcmp(p->alpha, q->alpha, np) != 0)) {
				printf("FAIL %s %dx%d: not the same with turns\n", argv[a], w, h);
				bad++;
			}
			pic_free(q);
			if (k) {
				/* the scaler's turns every row (pic_scale_poll_rows 1): the same
				   picture, and never fewer turns than every 16 */
				long p16 = polls;
				pic_scale_poll_rows = 1;
				polls = 0;
				q = pic_decode(d, n, w, h, 4L << 20, &why);
				pic_scale_poll_rows = 16;
				if (q == NULL || memcmp(p->px, q->px, np * 2) != 0) {
					printf("FAIL %s %dx%d: not the same with a turn every row\n", argv[a], w, h);
					bad++;
				}
				if (polls < p16) {
					printf("FAIL %s %dx%d: %ld turns every row, %ld every 16\n", argv[a], w, h, polls, p16);
					bad++;
				}
				every_row += polls;
				every_16 += p16;
				pic_free(q);
			}
			pic_pal_init(&pal, 256, (const unsigned char (*)[3]) pal256);
			x = malloc(np);
			y = malloc(np);
			pic_poll = NULL;
			pic_dither(p, &pal, x);
			polls = 0;
			pic_poll = count_poll;
			if (!pic_dither(p, &pal, y) || memcmp(x, y, np) != 0) {
				printf("FAIL %s %dx%d: dithered not the same with turns\n", argv[a], p->w, p->h);
				bad++;
			}
			dp = polls;
			if (p->h >= 48 && dp == 0) {
				printf("FAIL %s %dx%d: no turn while dithering\n", argv[a], p->w, p->h);
				bad++;
			}
			if (p->h >= 48) {
				/* a turn that says stop */
				polls = 0;
				stop_at = 2;
				q = pic_decode(d, n, w, h, 4L << 20, &why);
				if (q != NULL || why != PIC_STOPPED) {
					printf("FAIL %s %dx%d: not stopped (%s)\n", argv[a], w, h,
					       q != NULL ? "decoded" : pic_why_text(why));
					bad++;
				} else {
					stopped++;
				}
				pic_free(q);
				polls = 0;
				if (pic_dither(p, &pal, y) != 0 || polls != 2) {
					printf("FAIL %s %dx%d: dither not stopped\n", argv[a], p->w, p->h);
					bad++;
				}
			}
			pic_poll = NULL;
			free(x);
			free(y);
			pic_free(p);
		}
		free(d);
	}
	pic_pal_free(&pal);
#ifdef WITH_DSP_SIM
	pic_dsp_dither = 1;
#endif
	if (every_row <= every_16) {
		printf("FAIL the scaler took no more turns with pic_scale_poll_rows 1 (%ld) than 16 (%ld)\n", every_row, every_16);
		bad++;
	}
	printf("in slices: %ld pictures, %ld stopped, %ld failed (scaler turns: %ld every row, %ld every 16)\n", tried, stopped, bad, every_row, every_16);
	return bad != 0;
}

/* a row at a time (pic_jpeg_rows): each JPEG pic_decode makes, read in
   pieces of 1 to 997 bytes, comes out as the same rows, each once and in
   order; at its size, a third, 61 x 37 and twice its size */
typedef struct {
	const unsigned char *d;
	long n, at, k;
} FEED;

static long feed(void *u, unsigned char *buf, long n)
{
	FEED *f = u;
	long m = 1 + (f->k++ * 7919) % 997;
	if (m > n)
		m = n;
	if (m > f->n - f->at)
		m = f->n - f->at;
	memcpy(buf, f->d + f->at, (size_t) m);
	f->at += m;
	return m;
}

typedef struct {
	const PIC *p;
	long next, bad;
} TAKE;

static void take(void *u, long y, const unsigned short *px, const unsigned char *alpha)
{
	TAKE *t = u;
	const PIC *p = t->p;
	long x;
	if (y != t->next++) {
		t->bad++;
		return;
	}
	if (p == NULL)
		return;
	if (memcmp(px, p->px + y * p->w, (size_t) p->w * 2) != 0)
		t->bad++;
	else
		for (x = 0; x < p->w; x++)
			if ((p->alpha != NULL ? p->alpha[y * p->w + x] : 255) != alpha[x]) {
				t->bad++;
				break;
			}
}

static int rows(int argc, char **argv)
{
	long tried = 0, whole = 0, bad = 0;
	int a, k;
	for (a = 0; a < argc; a++) {
		long n, sw, sh;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL || pic_kind(d, n) != PIC_JPEG || !pic_size(d, n, &sw, &sh)) {
			free(d);
			continue;
		}
		for (k = 0; k < 4; k++) {
			int why = 0, r, w = (int) sw, h = (int) sh;
			FEED f = { d, n, 0, (long) a * 31 + k };
			TAKE t;
			PIC *p = NULL;
			if (k == 1)
				w = (int) (sw / 3 > 0 ? sw / 3 : 1), h = (int) (sh / 3 > 0 ? sh / 3 : 1);
			else if (k == 2)
				w = 61, h = 37;
			else if (k == 3)
				w = (int) sw * 2, h = (int) sh * 2;
			if ((long) w * h > (4L << 20))
				continue;
			p = pic_decode(d, n, w, h, 4L << 20, &why);
			if (p == NULL)
				continue;
			memset(&t, 0, sizeof t);
			t.p = p;
			r = pic_jpeg_rows(feed, &f, w, h, take, &t, &why);
			tried++;
			if (r < 0) {
				whole++;
#ifndef PIC_LIBJPEG			/* (libjpeg's builds take every JPEG whole) */
				if (p != NULL && p->how != PIC_JPEG_AVG) {
					printf("FAIL %s %dx%d: not made a row at a time\n", argv[a], w, h);
					bad++;
				}
#endif
			} else if (r == 0 || t.bad || t.next != h) {
				printf("FAIL %s %dx%d: %s, %ld rows of %d, %ld wrong\n", argv[a], w, h,
				       r ? "made" : pic_why_text(why), t.next, h, t.bad);
				bad++;
			}
			pic_free(p);
		}
		free(d);
	}
	printf("a row at a time: %ld tried, %ld whole (progressive, CMYK...), %ld failed\n", tried, whole, bad);
#ifdef PIC_CHECK_HEADERS
	/* the DSP's headers read both ways (libjpeg's, pic.c's own) */
	printf("headers both ways: %ld the same, %ld libjpeg's only (extended), %ld differ\n", pic_hdr_same,
	       pic_hdr_lj_only, pic_hdr_differ);
	if (pic_hdr_differ)
		bad++;
#endif
	return bad != 0;
}

#ifdef WITH_DSP_SIM
/* -N: each PNG on the DSP (dsp/png.a56) and on the 68030, at its size,
   a third, two thirds, half as big again, 61 x 37 and 7 x 300: the same
   pixels to the bit; prints how many, and the DSP's cycles for each */
extern unsigned long long sim_cycles;
static int nsame(int argc, char **argv)
{
	long tried = 0, dsp = 0, differ = 0;
	int a, k;
	pic_dsp_png_min = 0;	/* the small ones on the DSP too */
	for (a = 0; a < argc; a++) {
		long n;
		unsigned char *d = load(argv[a], &n);
		long sw, sh;
		if (d == NULL || !pic_size(d, n, &sw, &sh))
			continue;
		for (k = 0; k < 6; k++) {
			static const int num[4][2] = { { 1, 1 }, { 1, 3 }, { 2, 3 }, { 3, 2 } };
			int w = k < 4 ? (int) (sw * num[k][0] / num[k][1]) : k == 4 ? 61 : 7;
			int h = k < 4 ? (int) (sh * num[k][0] / num[k][1]) : k == 4 ? 37 : 300;
			int why1, why2;
			PIC *p, *q;
			unsigned long long c0 = sim_cycles;
			const char *st;
			if (w < 1 || h < 1)
				continue;
			pic_dsp_png = 1;
			p = pic_decode(d, n, w, h, 16L << 20, &why1);
			st = pic_png_state();
			pic_dsp_png = 0;
			q = pic_decode(d, n, w, h, 16L << 20, &why2);
			pic_dsp_png = 1;
			tried++;
			if ((p == NULL) != (q == NULL) || (p != NULL && ((p->alpha == NULL) != (q->alpha == NULL) ||
			    memcmp(p->px, q->px, (size_t) p->w * p->h * 2) != 0 ||
			    (p->alpha != NULL && memcmp(p->alpha, q->alpha, (size_t) p->w * p->h) != 0)))) {
				printf("FAIL %s %dx%d: the DSP's PNG not the 68030's (%s)\n", argv[a], w, h, st);
				differ++;
			} else if (sim_cycles - c0 > 0 && p != NULL) {
				dsp++;
				if (getenv("PIC_DSP_CYCLES"))
					printf("  %s %dx%d: %llu cycles\n", argv[a], w, h, sim_cycles - c0);
			}
			pic_free(p);
			pic_free(q);
		}
		free(d);
	}
	printf("PNG on the DSP: %ld decodes, %ld through the DSP, %ld differ (%s)\n", tried, dsp, differ,
	       pic_png_state());
	return differ != 0;
}

static int dsame(int argc, char **argv)
{
	static const unsigned char four[4][3] = { { 255, 255, 255 }, { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 0 } };
	static const int sizes[2][2] = { { 0, 0 }, { 61, 37 } };
	static PIC_PAL pals[3];
	long tried = 0, differ = 0;
	int a, s, j, k;
	make256();
	pic_pal_init(&pals[0], 4, four);
	pic_pal_init(&pals[1], 16, vga16);
	pic_pal_init(&pals[2], 256, (const unsigned char (*)[3]) pal256);
	for (a = 0; a < argc; a++) {
		long n;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL)
			continue;
		for (s = 0; s < 2; s++) {
			int why;
			PIC *p = pic_decode(d, n, sizes[s][0], sizes[s][1], 4L << 20, &why);
			if (p == NULL)
				continue;
			/* each palette at the shares pic_pal_soft takes (16: all, as
			   ever; 12 and 8 EContact's; 4): the DSP's and the 68030's
			   the same pens at each */
			for (j = 0; j < 4; j++)
			for (k = 0; k < 3; k++) {
				static const int shares[4] = { 16, 12, 8, 4 };
				size_t np = (size_t) p->w * p->h;
				unsigned char *x = malloc(np), *y = malloc(np);
				int share = shares[j];
#ifdef PIC_OVL_BUILD
				extern int pic_ovl_soft;
				pic_ovl_soft = share;
#endif
				pic_pal_soft(&pals[k], share);
				pic_dsp_dither = 1;
#ifdef PIC_OVL_BUILD
				/* PIC.OVL's entries (common/picovl): its check, then the
				   DSP's dither alone; a palette of 2 is the 68030's there */
				{
					/* (the DSP takes 1024 pixels or more, rows to 1280) */
					int want = pals[k].n != 2 && (long) p->w * p->h >= 1024 && p->w <= 1280;
					if (pic_dither_dsp_prepare(&pals[k]) != (pals[k].n != 2) ||
					    pic_dither_dsp(p, &pals[k], x) != want) {
						printf("FAIL %s %d colours: PIC.OVL's DSP dither %s\n", argv[a], pals[k].n,
						       want ? "not had" : "had where it shouldn't");
						differ++;
					}
					if (!want)
						pic_dither(p, &pals[k], x);
				}
				if (0)
#endif
				pic_dither(p, &pals[k], x);
				pic_dsp_dither = 0;
				pic_dither(p, &pals[k], y);
				pic_dsp_dither = 1;
				tried++;
				if (memcmp(x, y, np) != 0) {
					size_t i;
					for (i = 0; i < np && x[i] == y[i]; i++)
						;
					differ++;
					printf("FAIL %s %dx%d %d colours, share %d/16: pixel %ld,%ld: %d, the 68030's %d\n", argv[a],
					       p->w, p->h, pals[k].n, share, (long) (i % p->w), (long) (i / p->w), x[i], y[i]);
				}
				free(x);
				free(y);
				pic_pal_soft(&pals[k], 16);
			}
			pic_free(p);
		}
		free(d);
	}
	printf("dithered on the DSP: %ld, %ld differ (%s)\n", tried, differ, pic_dsp_state());
	return differ != 0;
}
#endif

/* Sharp (pic_dither_sharp): each pixel its nearest pen, on 2 and 16 pens,
   and a dither's row (the default) not that on a gradient */
static int sharp(void)
{
	static PIC_PAL pal[2];
	unsigned short px[256];
	unsigned char a[256], b[256];
	int k, x, bad = 0, differs = 0;
	pic_pal_init(&pal[0], 2, bw);
	pic_pal_init(&pal[1], 16, vga16);
	for (x = 0; x < 256; x++)
		px[x] = (unsigned short) (((x >> 3) << 11) | ((x >> 2) << 5) | ((255 - x) >> 3));
	for (k = 0; k < 2; k++) {
		PIC_DITHER *d = pic_dither_open(256, &pal[k]), *s = pic_dither_open(256, &pal[k]);
		int y;
		if (d == NULL || s == NULL)
			return 1;
		pic_dither_sharp(s);
		for (y = 0; y < 4; y++) {
			pic_dither_row(d, px, NULL, a);
			pic_dither_row(s, px, NULL, b);
			for (x = 0; x < 256; x++) {
				unsigned v = px[x];
				int r = ((v >> 8) & 0xF8) | (v >> 13), g = ((v >> 3) & 0xFC) | ((v >> 9) & 3), bl = ((v << 3) & 0xF8) | ((v >> 2) & 7);
				if (b[x] != pic_pal_nearest(&pal[k], r, g, bl)) {
					if (!bad)
						printf("FAIL sharp, %d pens: pixel %d pen %d, its nearest %d\n", pal[k].n, x, b[x],
						       pic_pal_nearest(&pal[k], r, g, bl));
					bad++;
				}
				differs += a[x] != b[x];
			}
		}
		pic_dither_close(d);
		pic_dither_close(s);
	}
	if (!differs) {
		printf("FAIL sharp: the same pens as the dither's on a gradient\n");
		bad++;
	}
	printf("sharp: %s (%d pens differ from the dither's)\n", bad ? "FAIL" : "ok", differs);
	return bad != 0;
}
#ifndef PIC_NO_GIF
/* -G: each GIF decoded by gif_own and by libnsgif (pic_gif_own 0), at its
   size, a third, half as big again and 61 x 37: the same pixels to the
   bit, or both refusing it */
static int gsame(int argc, char **argv)
{
	long tried = 0, own = 0, differ = 0;
	int a, k;
	for (a = 0; a < argc; a++) {
		long n, sw, sh;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL)
			continue;
		if (!pic_size(d, n, &sw, &sh))
			sw = sh = 30;
		for (k = 0; k < 4; k++) {
			static const int num[3][2] = { { 1, 1 }, { 1, 3 }, { 3, 2 } };
			int w = k < 3 ? (int) (sw * num[k][0] / num[k][1]) : 61;
			int h = k < 3 ? (int) (sh * num[k][0] / num[k][1]) : 37;
			int why1 = 0, why2 = 0;
			PIC *p, *q;
			if (w < 1 || h < 1)
				continue;
			pic_gif_own = 1;
			p = pic_decode(d, n, w, h, 16L << 20, &why1);
			pic_gif_own = 0;
			q = pic_decode(d, n, w, h, 16L << 20, &why2);
			pic_gif_own = 1;
			tried++;
			if ((p == NULL) != (q == NULL) || (p == NULL && why1 != why2) ||
			    (p != NULL && (p->w != q->w || p->h != q->h || (p->alpha == NULL) != (q->alpha == NULL) ||
			     memcmp(p->px, q->px, (size_t) p->w * p->h * 2) != 0 ||
			     (p->alpha != NULL && memcmp(p->alpha, q->alpha, (size_t) p->w * p->h) != 0)))) {
				printf("FAIL %s %dx%d: gif_own not libnsgif's (%d %d)\n", argv[a], w, h, why1, why2);
				differ++;
			} else if (p != NULL)
				own++;
			pic_free(p);
			pic_free(q);
		}
		free(d);
	}
	printf("GIF: %ld decodes, %ld shown, %ld differ\n", tried, own, differ);
	return differ != 0;
}
#endif


#ifdef PIC_OVL_BUILD
static int steps(int argc, char **argv);
#endif
static int cleared(int argc, char **argv);
#ifdef WITH_DSP_SIM
static int stop_then(int argc, char **argv);
#endif

static int run(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "-S") == 0)
		return sharp();
	if (argc >= 2 && strcmp(argv[1], "-r") == 0)
		return robust(argc - 2, argv + 2);
	if (argc >= 2 && strcmp(argv[1], "-s") == 0)
		return slices(argc - 2, argv + 2);
	if (argc >= 2 && strcmp(argv[1], "-R") == 0)
		return rows(argc - 2, argv + 2);
	if (argc >= 2 && strcmp(argv[1], "-C") == 0)
		return cleared(argc - 2, argv + 2);
#ifndef PIC_NO_GIF
	if (argc >= 2 && strcmp(argv[1], "-G") == 0)
		return gsame(argc - 2, argv + 2);
#endif
#ifdef WITH_DSP_SIM
	if (argc >= 2 && strcmp(argv[1], "-X") == 0)
		return dsame(argc - 2, argv + 2);
	if (argc >= 2 && strcmp(argv[1], "-N") == 0)
		return nsame(argc - 2, argv + 2);
	if (argc >= 2 && strcmp(argv[1], "-T") == 0)
		return stop_then(argc - 2, argv + 2);
#endif
#ifdef PIC_OVL_BUILD
	if (argc >= 2 && strcmp(argv[1], "-P") == 0)
		return steps(argc - 2, argv + 2);
#endif
	if (argc == 6 && (strcmp(argv[1], "-d") == 0 || strcmp(argv[1], "-D") == 0 || strcmp(argv[1], "-m") == 0))
		return one(argv[2], atoi(argv[3]), atoi(argv[4]), argv[5], argv[1][1] == 'D' ? 2 : argv[1][1] == 'm' ? 3 : 1);
	if (argc == 5)
		return one(argv[1], atoi(argv[2]), atoi(argv[3]), argv[4], 0);
	fprintf(stderr, "test_pic FILE W H OUT | -d|-D|-m FILE W H OUT | -r FILE... | -s FILE...\n");
	return 2;
}

int main(int argc, char **argv)
{
	int r;
#ifdef WITH_DSP_SIM
	pic_dsp = sim_dsp();
	if (getenv("PIC_DSP_SHRINK"))		/* 0: the scaler shrinks, as before */
		pic_dsp_shrink = atoi(getenv("PIC_DSP_SHRINK"));
#endif
	r = run(argc, argv);
#ifdef WITH_DSP_SIM
	if (getenv("PIC_DSP_CYCLES"))
		fprintf(stderr, "dsp: %s, %llu cycles, %lu words in, %lu out\n", pic_dsp_state(), sim_cycles, sim_in,
			sim_out);
	if (getenv("PIC_DSP_PROFILE")) {
		/* each address's cycles, for tools to name from a56's labels */
		FILE *f = fopen(getenv("PIC_DSP_PROFILE"), "w");
		int a;
		for (a = 0; f != NULL && a < 1536; a++)
			if (sim_pc[a])
				fprintf(f, "%04x %llu\n", a < 512 ? a : 0x7000 + a - 512, sim_pc[a]);
		if (f != NULL)
			fclose(f);
	}
#endif
	return r;
}

#ifdef PIC_OVL_BUILD
/* PIC.OVL's prepare_step (pic_dither_dsp_prepare_step) against its
   prepare: the same answer, the same table of nearest pens after it and
   the same pens for every picture after it, at 2, 4, 16 and 256 colours;
   once more with a check stopped part way (NULL) and begun again */
static int steps(int argc, char **argv)
{
	static const unsigned char two[2][3] = { { 255, 255, 255 }, { 0, 0, 0 } };
	static const unsigned char four[4][3] = { { 255, 255, 255 }, { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 0 } };
	const unsigned char (*rgb[4])[3] = { two, four, vga16, (const unsigned char (*)[3]) pal256 };
	static const int ns[4] = { 2, 4, 16, 256 };
	long bad = 0, tried = 0;
	int k, way, a;
	make256();
	pic_dsp_dither = 1;
	for (k = 0; k < 4; k++) {
		static unsigned char near0[32768], near1[32768];
		unsigned char *outs0[64] = { 0 };
		int r0 = -2, n0 = 0;
		for (way = 0; way < 3; way++) {
			PIC_PAL pal;
			unsigned char *outs[64] = { 0 };
			int r, n = 0, nout = 0;
			memset(&pal, 0, sizeof pal);
			pic_pal_init(&pal, ns[k], rgb[k]);
			pic_dither_dsp_forget();
			if (way == 0)
				r = pic_dither_dsp_prepare(&pal);
			else {
				if (way == 2) {
					/* three steps, stopped, then from the start */
					for (n = 0; n < 3 && pic_dither_dsp_prepare_step(&pal) < 0; n++)
						;
					pic_dither_dsp_prepare_step(NULL);
				}
				for (n = 0; (r = pic_dither_dsp_prepare_step(&pal)) < 0; n++)
					if (n > 100)
						break;
			}
			/* the table as the check left it */
			memset(way ? near1 : near0, 0, 32768);
			if (pal.near != NULL)
				memcpy(way ? near1 : near0, pal.near, 32768);
			for (a = 0; a < argc && nout < 64; a++) {
				long len;
				int why;
				unsigned char *d = load(argv[a], &len);
				PIC *p = d != NULL ? pic_decode(d, len, 61, 37, 4L << 20, &why) : NULL;
				if (p != NULL) {
					outs[nout] = malloc((size_t) p->w * p->h);
					pic_dither(p, &pal, outs[nout]);
					nout++;
					pic_free(p);
				}
				free(d);
			}
			if (way == 0) {
				r0 = r;
				n0 = nout;
				memcpy(outs0, outs, sizeof outs);
			} else {
				int i, same = r == r0 && nout == n0 && memcmp(near0, near1, 32768) == 0;
				for (i = 0; same && i < nout; i++)
					same = memcmp(outs[i], outs0[i], 61 * 37) == 0;
				tried++;
				if (!same) {
					bad++;
					printf("FAIL %d colours: %s: %d, prepare's %d (%d steps)\n", ns[k],
					       way == 1 ? "in steps" : "stopped and begun again", r, r0, n);
				} else
					printf("%d colours: in steps%s the same as prepare (%d, %d steps, %d pictures)\n",
					       ns[k], way == 2 ? ", stopped and begun again," : "", r, n, nout);
				for (i = 0; i < nout; i++)
					free(outs[i]);
			}
			pic_pal_free(&pal);
		}
		for (a = 0; a < n0; a++)
			free(outs0[a]);
	}
	pic_dsp_dither = 0;
	printf("prepare in steps: %ld tried, %ld differ\n", tried, bad);
	return bad != 0;
}
#endif

#ifdef WITH_DSP_SIM
/* -T A W H B W H: a DSP decode of A at W x H stopped by pic_poll at its
   Nth turn (every N of a whole decode's, at most 48 of them spread over
   it), each time followed by B decoded: B still on the DSP (its cycles
   counted), the very pixels it had before any stop, and pic_dsp_failed
   never set by a stop (EChat's photo stopped part way, after which every
   photo went to the 68030). The first decode of all (the DSP's check
   among it) is stopped too, at its second turn */
static int stop_then(int argc, char **argv)
{
	long na, nb, total, n, step, tried = 0, bad = 0;
	int wa, ha, wb, hb, why;
	unsigned char *da, *db;
	PIC *ref, *q;
	unsigned long long c0;
	if (argc != 6) {
		fprintf(stderr, "test_pic -T A W H B W H\n");
		return 2;
	}
	da = load(argv[0], &na);
	db = load(argv[3], &nb);
	wa = atoi(argv[1]);
	ha = atoi(argv[2]);
	wb = atoi(argv[4]);
	hb = atoi(argv[5]);
	if (da == NULL || db == NULL) {
		fprintf(stderr, "can't read %s or %s\n", argv[0], argv[3]);
		return 2;
	}
	pic_dsp_dither = 0;
	/* the first decode, stopped in the DSP's check or just after it */
	polls = 0;
	stop_at = 2;
	pic_poll = count_poll;
	q = pic_decode(da, na, wa, ha, 16L << 20, &why);
	if (q != NULL || why != PIC_STOPPED) {
		printf("FAIL the first decode not stopped (%s)\n", q != NULL ? "decoded" : pic_why_text(why));
		bad++;
	}
	pic_free(q);
	pic_poll = NULL;
	c0 = sim_cycles;
	ref = pic_decode(db, nb, wb, hb, 16L << 20, &why);
	if (ref == NULL || sim_cycles == c0 || strcmp(pic_dsp_state(), "DSP") != 0 || pic_dsp_failed) {
		printf("FAIL %s after the first decode stopped: %s, on the %s, pic_dsp_failed %d\n", argv[3],
		       ref != NULL ? "decoded" : pic_why_text(why), pic_dsp_state(), pic_dsp_failed);
		free(da);
		free(db);
		pic_free(ref);
		return 1;
	}
	/* A whole: its turns */
	polls = 0;
	stop_at = 0;
	pic_poll = count_poll;
	q = pic_decode(da, na, wa, ha, 16L << 20, &why);
	total = polls;
	pic_free(q);
	step = total > 48 ? total / 48 : 1;
	for (n = 1; n <= total; n += step) {
		PIC *b;
		polls = 0;
		stop_at = n;
		pic_poll = count_poll;
		q = pic_decode(da, na, wa, ha, 16L << 20, &why);
		pic_poll = NULL;
		tried++;
		if (q != NULL || why != PIC_STOPPED) {
			printf("FAIL %s stopped at turn %ld of %ld: %s\n", argv[0], n, total,
			       q != NULL ? "decoded" : pic_why_text(why));
			bad++;
		} else if (pic_dsp_failed) {
			printf("FAIL %s stopped at turn %ld of %ld: pic_dsp_failed set\n", argv[0], n, total);
			bad++;
		}
		pic_free(q);
		c0 = sim_cycles;
		b = pic_decode(db, nb, wb, hb, 16L << 20, &why);
		if (b == NULL || sim_cycles == c0 || strcmp(pic_dsp_state(), "DSP") != 0 || pic_dsp_failed ||
		    b->w != ref->w || b->h != ref->h || memcmp(b->px, ref->px, (size_t) b->w * b->h * 2) != 0) {
			printf("FAIL %s after %s stopped at turn %ld of %ld: %s, on the %s, pic_dsp_failed %d\n", argv[3],
			       argv[0], n, total, b == NULL ? pic_why_text(why) : sim_cycles == c0 ? "not by the DSP" :
			       "decoded", pic_dsp_state(), pic_dsp_failed);
			bad++;
			pic_free(b);
			break;		/* (the 68030's from here on) */
		}
		pic_free(b);
	}
	pic_dsp_dither = 1;
	printf("stopped on the DSP: %s %dx%d stopped at %ld of its %ld turns, %s %dx%d after each: %ld failed\n",
	       argv[0], wa, ha, tried, total, argv[3], wb, hb, bad);
	free(da);
	free(db);
	pic_free(ref);
	return bad != 0;
}
#endif

/* a JPEG stopped part way, the picture kept: pic_decode clears nothing
   before a JPEG (its decode writes every row), so what a decode ended part
   way didn't reach must be cleared after it: TJpgDec's clear rows after a
   JPEG cut short, stopped by a turn among them. Each JPEG cut at a third
   and at a half, at its size, 61 x 37 and half as big again, stopped at
   each of its last 8 turns and at 24 others: each picture that still comes
   is the whole decode's rows and clear ones (pixel 0, alpha 0 or none),
   and at most one other (shrunk from rows made and not). run.py has
   AddressSanitizer fill malloc's memory (ASAN_OPTIONS' malloc_fill_byte),
   so that a row left as malloc gave it shows */
static int cleared(int argc, char **argv)
{
	long tried = 0, kept = 0, bad = 0;
	int a, filled;
	const char *asan = getenv("ASAN_OPTIONS");
	filled = asan != NULL && strstr(asan, "malloc_fill_byte") != NULL;
	for (a = 0; a < argc; a++) {
		long n, c, sw, sh;
		unsigned char *d = load(argv[a], &n);
		if (d == NULL || pic_kind(d, n) != PIC_JPEG) {
			free(d);
			continue;
		}
		for (c = 0; c < 2; c++) {
			long cut = c ? n / 2 : n / 3;
			int k;
			if (!pic_size(d, cut, &sw, &sh))
				continue;
			for (k = 0; k < 3; k++) {
				int w = k == 0 ? 0 : k == 1 ? 61 : (int) (sw * 3 / 2), h = k == 0 ? 0 : k == 1 ? 37 : (int) (sh * 3 / 2);
				int why;
				long total, s;
				PIC *ref, *q;
				pic_poll = NULL;
				ref = pic_decode(d, cut, w, h, 16L << 20, &why);
				if (ref == NULL)
					continue;
				polls = 0;
				stop_at = 0;
				pic_poll = count_poll;
				pic_free(pic_decode(d, cut, w, h, 16L << 20, &why));
				total = polls;
				for (s = 1; s <= total; s++) {
					long y, x, other = 0, clear = 0, rw = ref->w;
					if (s <= total - 8 && s % (total / 24 + 1) != 0)
						continue;	/* (the last 8 turns, where TJpgDec's clear rows go, and 24 more) */
					polls = 0;
					stop_at = s;
					q = pic_decode(d, cut, w, h, 16L << 20, &why);
					tried++;
					if (q == NULL) {
						if (why != PIC_STOPPED) {
							printf("FAIL %s cut to %ld, %dx%d, stopped at turn %ld: %s\n", argv[a], cut, w, h,
							       s, pic_why_text(why));
							bad++;
						}
						continue;
					}
					if (q->w != ref->w || q->h != ref->h) {
						printf("FAIL %s cut to %ld, %dx%d, stopped at turn %ld: %dx%d\n", argv[a], cut, w, h, s,
						       q->w, q->h);
						bad++;
						pic_free(q);
						continue;
					}
					for (y = 0; y < q->h; y++) {
						const unsigned short *qp = q->px + y * rw, *rp = ref->px + y * rw;
						int same = 1, zero = 1;
						for (x = 0; x < rw; x++) {
							int qa = q->alpha != NULL ? q->alpha[y * rw + x] : 255;
							int ra = ref->alpha != NULL ? ref->alpha[y * rw + x] : 255;
							same &= qp[x] == rp[x] && qa == ra;
							zero &= qp[x] == 0 && (q->alpha == NULL || qa == 0);
						}
						if (!same && zero)
							clear++;
						else if (!same)
							other++;
					}
					kept++;
					if (other > 1) {
						printf("FAIL %s cut to %ld, %dx%d, stopped at turn %ld: %ld rows neither made nor clear\n",
						       argv[a], cut, w, h, s, other);
						bad++;
					}
					pic_free(q);
				}
				pic_poll = NULL;
				pic_free(ref);
			}
		}
		free(d);
	}
	pic_poll = NULL;
	stop_at = 0;
	printf("stopped part way: %ld decodes stopped, %ld of them kept with rows not reached, %ld failed%s\n", tried,
	       kept, bad, filled ? "" : " (ASAN_OPTIONS without malloc_fill_byte: a row left unwritten may not show)");
	return bad != 0;
}
