/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * pic.c - pictures (pic.h): JPEG, PNG and GIF (and WebP, built with
 * PIC_LIBWEBP) decoded to the size they are shown at, and the screen's own
 * colours for them.
 *
 * Each decoder gives its rows in turn, at its own size, to the scaler,
 * which makes the picture's rows as they come: a shrinking picture is
 * averaged (each pixel shown is the mean of the pixels it covers,
 * weighted by how solid they are), an enlarged one repeats its pixels.
 * So only the shown picture is kept whole, never the file's: a 1000x750
 * photo shown at 320x240 takes 230 KB, not 3 MB. A JPEG is first
 * unpacked at 1/2, 1/4 or 1/8 when it is shown that small or smaller,
 * which skips most of the work.
 *
 * The scaler's columns come from a table made once a picture, and its
 * sums are 32-bit additions: the only divisions are one a component of
 * each pixel shown.
 *
 * PIC_NO_PNG and PIC_NO_GIF leave a decoder out, for a program whose
 * pictures are never of that kind (EPDF: a PDF's are JPEG or its own
 * streams); such a file is then PIC_UNSUPPORTED. Each is some 8 KB of a
 * program's resident size (png.c; nsgif's gif.c and lzw.c), which NVDI's
 * menus under four accessories on a 4 MB Falcon want (2 Nov 2026).
 * PIC_NO_FAST_ROWS leaves out row_many's loops for a picture with no
 * alpha (row_near, row_few: some 1.9 KB): the general loop gives the same
 * pens, slower. For a program that always passes alpha, or whose memory
 * counts more than that speed (EContact on a 1 MB ST, 19 Nov 2026).
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pic.h"
#include "png.h"
#include "nsgif.h"
#ifdef PIC_LIBJPEG
#include <stdio.h>		/* jpeglib.h names FILE */
#define JPEG_INTERNALS		/* the natural order, for the DSP's way */
#include "jpeglib.h"
#include "jerror.h"
#else
#include "jpegdc.h"
#include "tjpgd.h"
#endif
#ifdef PIC_LIBWEBP
/* libwebp's decoder (third_party/libwebp): its own calls too, for a lossy
   picture's rows as they come */
#include "src/dec/vp8i_dec.h"
#include "src/dec/webpi_dec.h"
#include "src/dsp/dsp.h"
#include "src/webp/decode.h"
#endif

int (*pic_poll)(void);
int pic_scale_poll_rows = 16;

/* ---------------------------------------------------------------- kinds */

int pic_kind(const unsigned char *d, long n)
{
	long i;
	if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
		return PIC_JPEG;
	if (n >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0)
		return PIC_PNG;
	if (n >= 6 && (memcmp(d, "GIF87a", 6) == 0 || memcmp(d, "GIF89a", 6) == 0))
		return PIC_GIF;
	if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0)
		return PIC_WEBP;
	if (n >= 12 && memcmp(d + 4, "ftyp", 4) == 0 && (memcmp(d + 8, "avif", 4) == 0 || memcmp(d + 8, "avis", 4) == 0))
		return PIC_AVIF;
	if (n >= 2 && d[0] == 'B' && d[1] == 'M')
		return PIC_BMP;
	if (n >= 4 && d[0] == 0 && d[1] == 0 && d[2] == 1 && d[3] == 0)
		return PIC_ICO;
	for (i = 0; i + 4 <= n && i < 1024; i++)
		if (memcmp(d + i, "<svg", 4) == 0)
			return PIC_SVG;
	return PIC_NONE;
}

const char *pic_kind_name(int kind)
{
	switch (kind) {
	case PIC_JPEG: return "JPEG";
	case PIC_PNG: return "PNG";
	case PIC_GIF: return "GIF";
	case PIC_BMP: return "BMP";
	case PIC_WEBP: return "WebP";
	case PIC_AVIF: return "AVIF";
	case PIC_SVG: return "SVG";
	case PIC_ICO: return "icon";
	}
	return "unknown";
}

const char *pic_why_text(int why)
{
	switch (why) {
	case PIC_OK: return "decoded";
	case PIC_DAMAGED: return "damaged";
	case PIC_UNSUPPORTED: return "a kind of picture that can't be shown";
	case PIC_MEMORY: return "not enough memory";
	case PIC_TOO_BIG: return "too big";
	case PIC_STOPPED: return "stopped";
	}
	return "not decoded";
}

/* a JPEG's size, from its frame header (SOF0..SOF15 but DHT, JPG, DAC) */
static int jpeg_size(const unsigned char *d, long n, long *w, long *h)
{
	long p = 2;
	while (p + 4 <= n) {
		int m;
		long len;
		if (d[p] != 0xFF) {
			p++;
			continue;
		}
		m = d[p + 1];
		if (m == 0xFF) {
			p++;
			continue;
		}
		if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
			p += 2;
			continue;
		}
		len = ((long) d[p + 2] << 8) | d[p + 3];
		if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
			if (p + 9 > n)
				return 0;
			*h = ((long) d[p + 5] << 8) | d[p + 6];
			*w = ((long) d[p + 7] << 8) | d[p + 8];
			return *w > 0 && *h > 0;
		}
		if (m == 0xD9 || m == 0xDA || len < 2)
			return 0;
		p += 2 + len;
	}
	return 0;
}

int pic_size(const unsigned char *d, long n, long *w, long *h)
{
	switch (pic_kind(d, n)) {
	case PIC_JPEG:
		return jpeg_size(d, n, w, h);
#ifndef PIC_NO_PNG
	case PIC_PNG:
		return png_size(d, n, w, h) && *w > 0 && *h > 0;
#endif
#ifndef PIC_NO_GIF
	case PIC_GIF:
		if (n < 10)
			return 0;
		*w = d[6] | ((long) d[7] << 8);
		*h = d[8] | ((long) d[9] << 8);
		return *w > 0 && *h > 0;
#endif
#ifdef PIC_LIBWEBP
	case PIC_WEBP: {
		int ww, hh;
		if (!WebPGetInfo(d, (size_t) n, &ww, &hh))
			return 0;
		*w = ww;
		*h = hh;
		return *w > 0 && *h > 0;
	}
#endif
	}
	return 0;
}

/* ---------------------------------------------------------------- the scaler */

typedef struct {
	PIC *pic;
	long sw, sh;			/* the rows that come */
	int down_x, down_y;		/* shrinking (else the same or enlarging) */
	short *xmap;			/* down_x: each column's pixel shown; else each shown pixel's column */
	unsigned long *sum;		/* down: dw * 5 (r, g, b weighted by alpha; alpha; pixels) */
	long dy;			/* the row shown being made */
	long y;				/* rows taken */
	int any_alpha;
	int polls;
	int solid;			/* every row came by sc_row_rgb: no alpha in the sums */
	/* solid rows whose sums fit 16 bits (a JPEG's): R G B sums of 16
	   bits, a third of the memory the 5 longs take, and the counts
	   from the columns (cw) and the rows taken (ny) */
	int s16;
	unsigned short *sum16;		/* dw * 3 */
	short *xm3;			/* xmap * 3 (down_x: the sums' place; else the pixel's) */
	unsigned short *cw;		/* each column shown: the columns in it */
	int ny;				/* rows in the sums */
	int maxcw;
	unsigned char *rgb;		/* sw * 3: an opaque R G B A row as R G B */
	/* rows mode (pic_jpeg_rows): the picture holds one row, and each row
	   made goes to row() as it is finished; NULL: the whole picture */
	void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha);
	void *ru;
	long next;			/* rows mode: the next row to hand on */
	long made;			/* the picture's rows made, from the top (what a JPEG
					   stopped part way leaves to clear: pic_decode) */
} SCALER;

/* where row y is in the picture: in rows mode the picture is one row */
#define AT(s, y) ((s)->row != NULL ? 0L : (long) (y) * (s)->pic->w)

/* rows mode: row y, made, handed on */
static void handed(SCALER *s, long y)
{
	if (s->row != NULL && y == s->next) {
		s->row(s->ru, y, s->pic->px, s->pic->alpha);
		s->next++;
	}
}

/* a 16 x 16 product: a 68000's mulu.w (GCC calls its 32-bit routine for
   one followed by a shift, though both are 16 bits) */
#if defined(__mc68000__) && !defined(__mc68020__) && !defined(__mc68030__) && !defined(__mc68040__) && \
    !defined(__mc68060__)
static unsigned long mul16(unsigned short a, unsigned short b)
{
	unsigned long r = a;
	__asm__("mulu.w %1,%0" : "+d" (r) : "dmi" (b));
	return r;
}
#else
#define mul16(a, b) ((unsigned long) (unsigned short) (a) * (unsigned short) (b))
#endif

/* n source pixels to m shown, by their centres: down, each source
   pixel's pixel shown; else each shown pixel's source */
static long centre(long i, long from, long to)
{
	return ((2 * i + 1) * to) / (2 * from);
}

static short *map(long n, long m, int down)
{
	long i, cnt = down ? n : m;
	short *t = malloc((size_t) cnt * sizeof *t);
	if (t == NULL)
		return NULL;
	for (i = 0; i < cnt; i++)
		t[i] = (short) (down ? centre(i, n, m) : centre(i, m, n));
	return t;
}

static int sc_init(SCALER *s, PIC *p, long sw, long sh)
{
	memset(s, 0, sizeof *s);
	s->pic = p;
	s->sw = sw;
	s->sh = sh;
	s->down_x = sw > p->w;
	s->down_y = sh > p->h;
	s->xmap = map(sw, p->w, s->down_x);
	s->sum = calloc((size_t) p->w * 5, sizeof *s->sum);
	return s->xmap != NULL && s->sum != NULL;
}

static void sc_free(SCALER *s)
{
	free(s->xmap);
	free(s->sum);
	free(s->sum16);
	free(s->xm3);
	free(s->cw);
	free(s->rgb);
}

/* the 16-bit sums for solid rows, when each pixel shown is made of 257
   or fewer: 1 (else the 5 longs, as for any picture) */
static int sc_16(SCALER *s)
{
	long x, y, w = s->pic->w, run = 0, maxny = 1, last = -1;
	/* (again where the DSP's way looked first and left it: dp_begin) */
	free(s->sum16);
	free(s->xm3);
	free(s->cw);
	s->sum16 = calloc((size_t) w * 3, sizeof *s->sum16);
	s->xm3 = malloc((size_t) (s->down_x ? s->sw : w) * sizeof *s->xm3);
	s->cw = calloc((size_t) w + 1, sizeof *s->cw);
	if (s->sum16 == NULL || s->xm3 == NULL || s->cw == NULL)
		return 0;
	if (s->down_x) {
		for (x = 0; x < s->sw; x++) {
			s->xm3[x] = (short) (s->xmap[x] * 3);
			s->cw[s->xmap[x]]++;
		}
	} else {
		for (x = 0; x < w; x++) {
			s->xm3[x] = (short) (s->xmap[x] * 3);
			s->cw[x] = 1;
		}
	}
	s->maxcw = 1;
	for (x = 0; x < w; x++)
		if (s->cw[x] > s->maxcw)
			s->maxcw = s->cw[x];
	if (s->down_y)
		for (y = 0; y < s->sh; y++) {
			long dy = centre(y, s->sh, s->pic->h);
			run = dy == last ? run + 1 : 1;
			last = dy;
			if (run > maxny)
				maxny = run;
		}
	return (long) s->maxcw * maxny <= 257;
}

/* pixel i of the picture shown */
static void put(SCALER *s, long i, int r, int g, int b, int a)
{
	s->pic->px[i] = (unsigned short) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
	if (s->pic->alpha != NULL)	/* (NULL: a solid GIF's, gif_own) */
		s->pic->alpha[i] = (unsigned char) a;
	if (a != 255)
		s->any_alpha = 1;
}


/* 65536 / n, rounded, for averaging n pixels with a 16 x 16 multiply
   (a 68000 divides 32 bits in software: three to a pixel were most of
   the scaler's time); made the first time it is needed */
static unsigned short recip[258];

/* the sums made into row dy, and cleared */
static void flush_in(SCALER *s, long dy)
{
	long x, i = AT(s, dy);
	unsigned long *q = s->sum;
	if (dy >= s->made)
		s->made = dy + 1;
	if (recip[2] == 0)
		for (x = 2; x < 258; x++)
			recip[x] = (unsigned short) ((65536L + x / 2) / x);
	if (s->s16) {
		/* each column's divisor for these rows, the mean rounded */
		unsigned short k[258], *o = s->pic->px + i, *q16 = s->sum16;
		int c;
		for (c = 1; c <= s->maxcw; c++)
			k[c] = c * s->ny > 1 ? recip[c * s->ny] : 0;
		for (x = 0; x < s->pic->w; x++, q16 += 3) {
			unsigned r, g, b;
			unsigned short kk = k[s->cw[x]];
			if (kk == 0) {
				r = q16[0];
				g = q16[1];
				b = q16[2];
			} else {
				r = (unsigned) ((mul16(q16[0], kk) + 32768UL) >> 16);
				g = (unsigned) ((mul16(q16[1], kk) + 32768UL) >> 16);
				b = (unsigned) ((mul16(q16[2], kk) + 32768UL) >> 16);
			}
			o[x] = (unsigned short) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
			q16[0] = q16[1] = q16[2] = 0;
		}
		if (s->pic->alpha != NULL)
			memset(s->pic->alpha + i, 255, (size_t) s->pic->w);
		s->ny = 0;
		return;
	}
	if (s->solid) {
		/* solid rows (a JPEG's): sums of at most 257 pixels fit 16 bits,
		   the mean rounded */
		unsigned short *o = s->pic->px + i;
		for (x = 0; x < s->pic->w; x++, q += 5) {
			unsigned n = (unsigned) q[4], r, g, b;
			if (n == 0) {
				r = g = b = 0;
			} else if (n == 1) {
				r = (unsigned) q[0];
				g = (unsigned) q[1];
				b = (unsigned) q[2];
			} else if (n < 258) {
				unsigned short k = recip[n];
				r = (unsigned) ((mul16((unsigned short) q[0], k) + 32768UL) >> 16);
				g = (unsigned) ((mul16((unsigned short) q[1], k) + 32768UL) >> 16);
				b = (unsigned) ((mul16((unsigned short) q[2], k) + 32768UL) >> 16);
			} else {
				r = (unsigned) (q[0] / n);
				g = (unsigned) (q[1] / n);
				b = (unsigned) (q[2] / n);
			}
			o[x] = (unsigned short) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
			q[0] = q[1] = q[2] = q[3] = q[4] = 0;
		}
		if (s->pic->alpha != NULL)
			memset(s->pic->alpha + i, 255, (size_t) s->pic->w);
		return;
	}
	for (x = 0; x < s->pic->w; x++, q += 5, i++) {
		unsigned long n = q[4], a = q[3];
		if (n == 0) {
			put(s, i, 0, 0, 0, 0);
		} else if (n == 1) {
			/* one pixel (enlarging): as it is, no divide (a 68000's are
			   in software) */
			if (a == 255)
				put(s, i, (int) q[0], (int) q[1], (int) q[2], 255);
			else if (a == 0)
				put(s, i, 0, 0, 0, 0);
			else {
				unsigned long r = q[0] * 255 / a, g = q[1] * 255 / a, b = q[2] * 255 / a;
				put(s, i, r > 255 ? 255 : (int) r, g > 255 ? 255 : (int) g, b > 255 ? 255 : (int) b, (int) a);
			}
		} else if (a == 255 * n) {
			put(s, i, (int) (q[0] / n), (int) (q[1] / n), (int) (q[2] / n), 255);
		} else if (a == 0) {
			put(s, i, 0, 0, 0, 0);
		} else {
			/* the colour as solid, weighted by alpha: sum (c * (a + 1) >> 8) / sum a */
			unsigned long r = q[0] * 255 / a, g = q[1] * 255 / a, b = q[2] * 255 / a;
			put(s, i, r > 255 ? 255 : (int) r, g > 255 ? 255 : (int) g, b > 255 ? 255 : (int) b,
			    (int) (a / n));
		}
		q[0] = q[1] = q[2] = q[3] = q[4] = 0;
	}
}

static void flush(SCALER *s, long dy)
{
	flush_in(s, dy);
	handed(s, dy);
}

/* enlarging n rows to m: the first row shown whose source is row i or
   later, the least d with centre(d, m, n) >= i */
static long first_shown(long i, long n, long m)
{
	long d = (2 * i * m - m + 2 * n - 1) / (2 * n);
	if (d < 0)
		d = 0;
	while (d > 0 && centre(d - 1, m, n) >= i)
		d--;
	while (d < m && centre(d, m, n) < i)
		d++;
	return d;
}

static void sc_rows(SCALER *s);

/* a row of a solid picture, R G B (a JPEG's): no alpha to weigh */
static int sc_row_rgb(SCALER *s, const unsigned char *rgb)
{
	long x, w = s->pic->w;
	unsigned long *q;
	if (pic_poll != NULL && ++s->polls >= pic_scale_poll_rows) {
		s->polls = 0;
		if (!pic_poll())
			return 0;
	}
	if (s->y >= s->sh)
		return 1;
	if (s->y == 0) {
		s->solid = 1;
		s->s16 = (s->sw != w || s->sh != s->pic->h) && sc_16(s);
	}
	if (s->s16) {
		unsigned short *q16 = s->sum16;
		const short *m = s->xm3;
		if (s->down_x) {
			for (x = 0; x < s->sw; x++, rgb += 3) {
				unsigned short *e = q16 + m[x];
				e[0] += rgb[0];
				e[1] += rgb[1];
				e[2] += rgb[2];
			}
		} else {
			for (x = 0; x < w; x++, q16 += 3) {
				const unsigned char *c = rgb + m[x];
				q16[0] += c[0];
				q16[1] += c[1];
				q16[2] += c[2];
			}
		}
		s->ny++;
		sc_rows(s);
		return 1;
	}
	if (s->sw == w && s->sh == s->pic->h) {
		long at = s->row != NULL ? 0L : (long) mul16((unsigned short) s->y, (unsigned short) w);
		unsigned short *o = s->pic->px + at;
		for (x = 0; x < w; x++, rgb += 3)
			o[x] = (unsigned short) (((rgb[0] & 0xF8) << 8) | ((rgb[1] & 0xFC) << 3) | (rgb[2] >> 3));
		/* solid, for when clear rows follow (a JPEG cut short) */
		if (s->pic->alpha != NULL)
			memset(s->pic->alpha + at, 255, (size_t) w);
		s->made = s->y + 1;
		handed(s, s->y);
		s->y++;
		return 1;
	}
	if (s->down_x) {
		const short *m = s->xmap;
		for (x = 0; x < s->sw; x++, rgb += 3) {
			q = s->sum + m[x] * 5;
			q[0] += rgb[0];
			q[1] += rgb[1];
			q[2] += rgb[2];
			q[3] += 255;
			q[4]++;
		}
	} else {
		for (x = 0, q = s->sum; x < w; x++, q += 5) {
			const unsigned char *c = rgb + s->xmap[x] * 3;
			q[0] += c[0];
			q[1] += c[1];
			q[2] += c[2];
			q[3] += 255;
			q[4]++;
		}
	}
	sc_rows(s);
	return 1;
}

/* a row of the decoded picture, R G B A */
static int sc_row(SCALER *s, const unsigned char *rgba)
{
	long x, w = s->pic->w;
	if ((s->y == 0 || s->solid) && s->y < s->sh) {
		/* while every row is opaque (most PNGs and GIFs), the solid
		   rows' sums: no alpha to weigh, no divides */
		const unsigned char *c = rgba;
		unsigned char *o = s->rgb;
		if (o == NULL && (o = s->rgb = malloc((size_t) s->sw * 3)) == NULL)
			goto rgba;
		for (x = 0; x < s->sw && c[3] == 255; x++, c += 4, o += 3) {
			o[0] = c[0];
			o[1] = c[1];
			o[2] = c[2];
		}
		if (x == s->sw)
			return sc_row_rgb(s, s->rgb);
	}
rgba:
	if (s->s16) {
		/* the 16-bit sums so far into the longs */
		for (x = 0; x < w; x++) {
			unsigned long n = (unsigned long) s->cw[x] * s->ny;
			s->sum[5 * x] = s->sum16[3 * x];
			s->sum[5 * x + 1] = s->sum16[3 * x + 1];
			s->sum[5 * x + 2] = s->sum16[3 * x + 2];
			s->sum[5 * x + 3] = 255 * n;
			s->sum[5 * x + 4] = n;
		}
		s->s16 = 0;
	}
	s->solid = 0;		/* the sums weigh alpha from now on */
	if (pic_poll != NULL && ++s->polls >= pic_scale_poll_rows) {
		s->polls = 0;
		if (!pic_poll())
			return 0;
	}
	if (s->y >= s->sh)
		return 1;
	if (s->sw == w && s->sh == s->pic->h) {
		/* the size it is: as it is */
		const unsigned char *q = rgba;
		unsigned short *o = s->pic->px + AT(s, s->y);
		unsigned char *a = s->pic->alpha;
		unsigned all = 255;
		if (a != NULL) {
			a += AT(s, s->y);
			for (x = 0; x < w; x++, q += 4) {
				o[x] = (unsigned short) (((q[0] & 0xF8) << 8) | ((q[1] & 0xFC) << 3) | (q[2] >> 3));
				a[x] = q[3];
				all &= q[3];
			}
		} else
			for (x = 0; x < w; x++, q += 4) {
				o[x] = (unsigned short) (((q[0] & 0xF8) << 8) | ((q[1] & 0xFC) << 3) | (q[2] >> 3));
				all &= q[3];
			}
		if (all != 255)
			s->any_alpha = 1;
		s->made = s->y + 1;
		handed(s, s->y);
		s->y++;
		return 1;
	}
	{
		/* the row's pixels to the columns shown */
		unsigned long *q;
		if (s->down_x) {
			const unsigned char *c = rgba;
			for (x = 0; x < s->sw; x++, c += 4) {
				q = s->sum + s->xmap[x] * 5;
				if (c[3] == 255) {
					q[0] += c[0];
					q[1] += c[1];
					q[2] += c[2];
					q[3] += 255;
				} else if (c[3] != 0) {
					unsigned a1 = (unsigned) c[3] + 1;
					q[0] += (c[0] * a1) >> 8;
					q[1] += (c[1] * a1) >> 8;
					q[2] += (c[2] * a1) >> 8;
					q[3] += c[3];
				}
				q[4]++;
			}
		} else {
			for (x = 0, q = s->sum; x < w; x++, q += 5) {
				const unsigned char *c = rgba + s->xmap[x] * 4;
				if (c[3] == 255) {
					q[0] += c[0];
					q[1] += c[1];
					q[2] += c[2];
					q[3] += 255;
				} else if (c[3] != 0) {
					unsigned a1 = (unsigned) c[3] + 1;
					q[0] += (c[0] * a1) >> 8;
					q[1] += (c[1] * a1) >> 8;
					q[2] += (c[2] * a1) >> 8;
					q[3] += c[3];
				}
				q[4]++;
			}
		}
	}
	sc_rows(s);
	return 1;
}

/* the rows shown that the row summed finishes (shrinking: when the next
   one's first row comes; enlarging: each whose centre falls in it), and
   the next row */
static void sc_rows(SCALER *s)
{
	long w = s->pic->w;
	if (s->down_y) {
		/* rows shown are made when the next one's first row comes */
		long dy = s->y + 1 < s->sh ? centre(s->y + 1, s->sh, s->pic->h) : -1;
		if (dy != s->dy) {
			flush(s, s->dy);
			s->dy = dy;
		}
	} else {
		/* every row shown whose centre falls in this one: those from
		   dy0 to before dy1 */
		long dy0 = first_shown(s->y, s->sh, s->pic->h), dy1 = first_shown(s->y + 1, s->sh, s->pic->h), dy;
		if (dy1 > dy0) {
			flush(s, dy0);
			for (dy = dy0 + 1; dy < dy1; dy++)
				if (s->row != NULL)
					handed(s, dy);	/* the row is still the one made */
				else {
					memcpy(s->pic->px + dy * w, s->pic->px + dy0 * w, (size_t) w * 2);
					if (s->pic->alpha != NULL)
						memcpy(s->pic->alpha + dy * w, s->pic->alpha + dy0 * w, (size_t) w);
				}
			s->made = dy1;
		} else if (s->s16) {
			memset(s->sum16, 0, (size_t) w * 3 * sizeof *s->sum16);
			s->ny = 0;
		} else {
			memset(s->sum, 0, (size_t) w * 5 * sizeof *s->sum);
		}
	}
	s->y++;
}

/* ---------------------------------------------------------------- JPEG */

#ifdef PIC_LIBJPEG
/* libjpeg-turbo (third_party/libjpeg-turbo), the library NetSurf takes:
   every kind of JPEG a page has (progressive ones too), unpacked by its
   IDCT straight at n/8 of the size (n from 1 to 8), the smallest still
   as big as shown; on a 68030 1.8 times as quick as TJpgDec at the same
   size, and six times on a big photo shown small */

typedef struct {
	struct jpeg_error_mgr pub;
	void *jmp[5];			/* __builtin_setjmp's */
} LJERR;

static void lj_exit(j_common_ptr c)
{
	__builtin_longjmp(((LJERR *) c->err)->jmp, 1);
}

static void lj_emit(j_common_ptr c, int level)
{
	(void) c;
	(void) level;
}

static void lj_output(j_common_ptr c)
{
	(void) c;
}

static void lj_format(j_common_ptr c, char *buf)
{
	(void) c;
	buf[0] = 0;
}

static void lj_reset(j_common_ptr c)
{
	c->err->num_warnings = 0;
	c->err->msg_code = 0;
}

/* libjpeg's error handling without its jerror.c (which prints to stderr
   and calls exit(), neither of which the Atari's runtime has): no
   messages, and a failure jumps back to decode_jpeg */
static struct jpeg_error_mgr *lj_errors(struct jpeg_error_mgr *e)
{
	memset(e, 0, sizeof *e);
	e->error_exit = lj_exit;
	e->emit_message = lj_emit;
	e->output_message = lj_output;
	e->format_message = lj_format;
	e->reset_error_mgr = lj_reset;
	return e;
}

/* the file, in memory: cut short, it ends there (libjpeg makes the rest
   grey, as browsers show it) */
static void src_init(j_decompress_ptr c)
{
	(void) c;
}

static boolean src_fill(j_decompress_ptr c)
{
	static const JOCTET eoi[2] = { 0xFF, JPEG_EOI };
	c->src->next_input_byte = eoi;
	c->src->bytes_in_buffer = 2;
	return TRUE;
}

static void src_skip(j_decompress_ptr c, long n)
{
	if (n <= 0)
		return;
	if ((size_t) n > c->src->bytes_in_buffer) {
		src_fill(c);
		return;
	}
	c->src->next_input_byte += n;
	c->src->bytes_in_buffer -= (size_t) n;
}

static void src_term(j_decompress_ptr c)
{
	(void) c;
}

/* what a decode holds, kept off the stack that __builtin_longjmp leaves */
typedef struct {
	struct jpeg_decompress_struct ci;
	LJERR err;
	struct jpeg_source_mgr src;
	unsigned char *row;
	int stopped;
	int dsp_on;			/* the DSP is held (let go if libjpeg gives up) */
	struct jpeg_progress_mgr prog;
} LJ;

/* libjpeg's progress hook, before each row of MCUs it reads: a
   progressive picture's scans are all read first, in one call
   (jpeg_read_coefficients, jpeg_start_decompress), and a 320 by 240 one
   was 1.2 s of a stock Falcon without a turn (EWeb's speed rig, 31 Oct
   2026): pic_poll's turn there too, and stopped as anywhere else */
static void lj_progress(j_common_ptr c)
{
	LJ *j = (LJ *) (void *) c;	/* (ci is its first) */
	if (pic_poll != NULL && !pic_poll()) {
		j->stopped = 1;
		__builtin_longjmp(j->err.jmp, 1);
	}
}

#endif /* PIC_LIBJPEG */

#if defined(PIC_LIBJPEG) || defined(PIC_TJPGD_DSP)
/* ---------------------------------------------------------------- JPEG on the DSP */

/* dsp/jpeg.a56 decodes a baseline JPEG itself: libjpeg reads the headers
   (a TJpgDec build with PIC_TJPGD_DSP: jh_read, the baseline ones jpeg.a56
   takes),
   the 68030 sends the scan's bytes when the DSP asks for them and reads
   each MCU's pixels back. The DSP unpacks the Huffman codes, dequantises,
   transforms straight to n/8 of the size (each pixel the mean of those
   it covers), makes the colours (the chroma over the luma it covers) */

const PIC_DSP *pic_dsp;
int pic_dsp_failed;
int pic_dsp_shrink = 1;
int pic_dsp_dither = 1;
static int dsp_state;			/* 0: not checked yet, 1: checked, -1: the 68030 does it */
static int dsp_testing;			/* the check: 1 its DSP decodes, 2 its 68030 ones */

/* jpeg.a56's commands and memory */
#define D_LOADX  1
#define D_LOADY  4
#define D_DECODE 7
#define D_VARS   0x00			/* x: the variables */
#define D_PRED   0x20			/* x: the DC predictors */
#define D_BLK    0x40			/* x: the block */
#define D_ZZ     0xc0			/* x: the natural order */
#define D_TRM    0x600			/* x: the colour terms */
#define D_TR     0x2000			/* x, y, y: the colour tables */
#define D_TG     0x2000
#define D_TB     0x2400
#define D_FT     0x2a00			/* x, y: the fast AC tables (made by jpeg.a56) */
#define D_HLA    0x1000			/* x, y: the Huffman tables, $200 a component */
#define D_SPLIT  0x1e00			/* x, y: AC symbols' runs and sizes */
#define D_TAB    0x1f00			/* x, y: the small tables */
#define D_BT     (D_TAB + 0x20)		/* x: the block table */
#define D_QT     0x40			/* y: the quantisers, 64 a component */
#define D_YPL    0x200			/* y: the MCU's luma */
#define D_CBP    0x300			/* y: its Cb, Cr */
#define D_CRP    0x340
#define D_CONST  0x500			/* y: the format's constants */
#define D_KT     0x900			/* y: shrinking's divisors */
#define D_SHRINK 0x3000			/* y: shrinking's tables, 4096 words at most */

/* the natural order of the coefficients, from the zigzag (libjpeg's
   jpeg_natural_order, for the builds without it) */
static const unsigned char dsp_zz[64] = {
	0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
	28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61,
	54, 47, 55, 62, 63
};

/* the 8-point inverse DCT: B[x][u] = C(u) / 2 * cos((2x + 1) u pi / 16),
   times 2^23 */
static const long dsp_basis[8][8] = {
	{  2965821,  4113712,  3875032,  3487436,  2965821,  2330230,  1605091,   818268 },
	{  2965821,  3487436,  1605091,  -818268, -2965821, -4113712, -3875032, -2330230 },
	{  2965821,  2330230, -1605091, -4113712, -2965821,   818268,  3875032,  3487436 },
	{  2965821,   818268, -3875032, -2330230,  2965821,  3487436, -1605091, -4113712 },
	{  2965821,  -818268, -3875032,  2330230,  2965821, -3487436, -1605091,  4113712 },
	{  2965821, -2330230, -1605091,  4113712, -2965821,  -818268,  3875032, -3487436 },
	{  2965821, -3487436,  1605091,   818268, -2965821,  4113712, -3875032,  2330230 },
	{  2965821, -4113712,  3875032, -3487436,  2965821, -2330230,  1605091,  -818268 }
};

/* each format's 9 constants (jpeg.a56's colour tables): for R, G and B
   its mask, how far it moves down (halved: jpeg.a56 doubles the product,
   so R G B's R, which stays, is exact) and what puts its top bit right */
static const unsigned long dsp_565[9] = {
	0xF80000, 0x004000, 0x008000, 0xFC0000, 0x000200, 0x000400, 0xF80000, 0x000008, 0x000010
};
static const unsigned long dsp_rgb[9] = {
	0xFF0000, 0x400000, 0x800000, 0xFF0000, 0x004000, 0x008000, 0xFF0000, 0x000040, 0x000080
};

/* the M x 8 transform to M pixels a block: pixel i the mean of the
   8/M pixels it covers (parts of them at the ends), twice the true
   one (so each entry is below 1, as the DSP's fractions are) */
static void dsp_matrix(unsigned long *w, int m)
{
	int i, u, x;
	for (i = 0; i < m; i++)
		for (u = 0; u < 8; u++) {
			long sum = 0;
			for (x = 0; x < 8; x++) {
				/* how much of source pixel x is in pixel i, in M-ths:
				   [mx, mx + m) against [8i, 8i + 8) */
				int lo = m * x > 8 * i ? m * x : 8 * i, hi = m * x + m < 8 * i + 8 ? m * x + m : 8 * i + 8;
				if (hi > lo)
					sum += (hi - lo) * dsp_basis[x][u];
			}
			/* weights (hi - lo) / 8, times 2 */
			sum = sum >= 0 ? (sum + 2) >> 2 : -((-sum + 2) >> 2);
			*w++ = (unsigned long) sum & 0xFFFFFFUL;
		}
}

/* words into the DSP's X or Y memory */
static void dsp_load(int cmd, unsigned addr, const unsigned long *w, long n)
{
	unsigned long h[3];
	h[0] = (unsigned long) cmd;
	h[1] = addr;
	h[2] = (unsigned long) n;
	pic_dsp->put(h, 3);
	pic_dsp->put(w, n);
}

/* a Huffman table for jpeg.a56: the length and symbol of the code each
   byte the bits may start with begins with (0: longer than 8 bits) at
   base; maxcode[l] and valoff[l] for the longer ones, and the symbols, at
   base + $800 (as libjpeg's jpeg_make_d_derived_tbl) */
/* the words decode_dsp builds and sends (tables, the scan's lots): taken
   for a picture, not resident (6.9 KB of bss before; EPDF under NVDI on a
   full Falcon, 1 Nov 2026) */
typedef struct {
	unsigned long a[256], b[256], c[64], d[256];
	unsigned short w[256];
} DSPTMP;

static void dsp_huff(const unsigned char *bits, const unsigned char *val, unsigned base, DSPTMP *m)
{
	unsigned long *len = m->a, *sym = m->b, *mv = m->c, *hv = m->d;
	long code = 0;
	int l, i, p = 0;
	memset(len, 0, sizeof m->a);
	memset(sym, 0, sizeof m->b);
	memset(hv, 0, sizeof m->d);
	for (i = 0; i < 64; i++)
		mv[i] = 0xFFFFFFUL;	/* maxcode -1: none */
	for (l = 1; l <= 16; l++) {
		mv[32 + l] = (unsigned long) (p - code) & 0xFFFFFFUL;	/* valoff */
		for (i = 0; i < bits[l] && p < 256; i++, p++, code++) {
			hv[p] = val[p];
			if (l <= 8) {
				int sfx, n = 1 << (8 - l);
				for (sfx = 0; sfx < n; sfx++) {
					int at = (int) ((code << (8 - l)) | sfx) & 255;
					len[at] = (unsigned long) l;
					sym[at] = val[p];
				}
			}
		}
		if (bits[l])
			mv[l] = (unsigned long) (code - 1);
		code <<= 1;
	}
	mv[17] = 0x7FFFFFUL;
	dsp_load(D_LOADX, base, len, 256);
	dsp_load(D_LOADY, base, sym, 256);
	dsp_load(D_LOADX, base + 0x800, mv, 64);
	dsp_load(D_LOADY, base + 0x800, hv, 256);
}

/* the tables every picture has the same (the natural order, AC symbols
   split, the shifts and masks, the rows and columns used up to each
   coefficient) */
static void dsp_fixed(DSPTMP *m)
{
	unsigned long *t = m->a, *u = m->b;
	int i, r, c;
	for (i = 0; i < 64; i++)
		t[i] = (unsigned long) dsp_zz[i];
	dsp_load(D_LOADX, D_ZZ, t, 64);
	for (i = 0; i < 256; i++) {
		t[i] = (unsigned long) (i >> 4);
		u[i] = (unsigned long) (i & 15);
	}
	dsp_load(D_LOADX, D_SPLIT, t, 256);
	dsp_load(D_LOADY, D_SPLIT, u, 256);
	for (i = 0; i <= 16; i++) {
		t[i] = (1UL << i) - 1;				/* x: 2^s - 1 */
		u[i] = i ? 1UL << (i - 1) : 0;			/* y: 2^(s - 24), as a fraction */
		u[0x20 + i] = i ? 1UL << (i - 1) : 0;		/* y: 2^(s - 1) */
	}
	for (i = 0; i <= 17; i++)
		u[0x40 + i] = i >= 2 ? 1UL << (24 - i) : 0;	/* y: the refill's shift */
	for (i = 0, r = c = 0; i < 64; i++) {
		int n = dsp_zz[i];
		r = n >> 3 > r ? n >> 3 : r;
		c = (n & 7) > c ? n & 7 : c;
		t[0x80 + i] = (unsigned long) r;	/* x: the last row to coefficient k */
		u[0x80 + i] = (unsigned long) c;	/* y: the last column */
	}
	dsp_load(D_LOADX, D_TAB, t, 17);
	dsp_load(D_LOADX, D_TAB + 0x80, t + 0x80, 64);
	dsp_load(D_LOADY, D_TAB, u, 0xc0);
}

/* the scan's bytes for jpeg.a56, two to a word (b0 << 8 | b1): the 0
   after each $FF taken out, the data ending at a marker (a restart's
   RST, or the end), and 0s past it. Or (coef not NULL) a progressive
   JPEG's coefficients, as libjpeg read them: for each block of each MCU
   in turn, K and its first K in zigzag order (to the last other than 0) */
typedef struct {
	const unsigned char *p, *end;
	int stop;
	/* the scan read through fill a piece at a time (TJpgDec's builds, a
	   JPEG streamed): buf, cap bytes, holds p to end */
	long (*fill)(void *u, unsigned char *buf, long n);
	void *fu;
	unsigned char *buf;
	long cap;
	int eof;
#ifdef PIC_LIBJPEG
	j_decompress_ptr c;
	jvirt_barray_ptr *coef;
	JBLOCKARRAY rows[3];		/* this row of MCUs' blocks, each component's */
#endif
	long mx, my, mcols, mrows;	/* the next block's MCU, and how many */
	int b, nb, hy, vy;		/* the block in it, of nb (hy x vy of luma) */
	int bi, bn;			/* the words of the block being sent */
	unsigned short bw[65];
	unsigned short *w;		/* a lot of 256 words (DSPTMP's) */
} DSPSRC;

/* streamed: what is left of buf moved to its start and buf filled again */
static void dsp_more(DSPSRC *s)
{
	long left = (long) (s->end - s->p), k;
	if (s->fill == NULL || s->eof)
		return;
	memmove(s->buf, s->p, (size_t) left);
	s->p = s->buf;
	s->end = s->buf + left;
	while (left < s->cap) {
		k = s->fill(s->fu, s->buf + left, s->cap - left);
		if (k <= 0) {
			s->eof = 1;
			break;
		}
		left += k;
	}
	s->end = s->buf + left;
}

#ifdef PIC_LIBJPEG
/* the next block's words, into bw */
static void dsp_block(DSPSRC *s)
{
	JCOEFPTR q;
	int ci, bx, by, k, n;
	s->bi = 0;
	s->bn = 1;
	s->bw[0] = 0;				/* (past the last: 0s) */
	if (s->my >= s->mrows)
		return;
	if (s->b == 0 && s->mx == 0)
		for (ci = 0; ci < (s->nb == 1 ? 1 : 3); ci++) {
			int v = ci == 0 ? s->vy : 1;
			s->rows[ci] = (*s->c->mem->access_virt_barray)((j_common_ptr) s->c, s->coef[ci],
								      (JDIMENSION) (s->my * v), (JDIMENSION) v, FALSE);
		}
	if (s->b < s->hy * s->vy) {
		ci = 0;
		bx = (int) (s->mx * s->hy) + s->b % s->hy;
		by = s->b / s->hy;
	} else {
		ci = s->b - s->hy * s->vy + 1;
		bx = (int) s->mx;
		by = 0;
	}
	q = s->rows[ci][by][bx];
	for (k = 63; k > 0 && q[dsp_zz[k]] == 0; k--)
		;
	n = k + 1;
	s->bw[0] = (unsigned short) n;
	for (k = 0; k < n; k++)
		s->bw[1 + k] = (unsigned short) q[dsp_zz[k]];
	s->bn = n + 1;
	if (++s->b == s->nb) {
		s->b = 0;
		if (++s->mx == s->mcols) {
			s->mx = 0;
			s->my++;
		}
	}
}

#endif

static int dsp_byte(DSPSRC *s)
{
	for (;;) {
		if (s->end - s->p < 2)
			dsp_more(s);
		if (s->stop || s->p >= s->end) {
			s->stop = 1;
			return 0;
		}
		if (*s->p != 0xFF)
			return *s->p++;
		if (s->p + 1 >= s->end) {
			s->stop = 1;
			return 0;
		}
		if (s->p[1] == 0x00) {
			s->p += 2;
			return 0xFF;
		}
		if (s->p[1] == 0xFF) {		/* fill */
			s->p++;
			continue;
		}
		s->stop = 1;			/* a marker */
		return 0;
	}
}

/* 256 words the DSP asked for; restart: from after the next RST marker */
static void dsp_feed(DSPSRC *s, int restart)
{
	unsigned short *w = s->w;
	int i;
#ifdef PIC_LIBJPEG
	if (s->coef != NULL) {
		for (i = 0; i < 256; i++) {
			if (s->bi == s->bn)
				dsp_block(s);
			w[i] = s->bw[s->bi++];
		}
		pic_dsp->put16(w, 256);
		return;
	}
#endif
	if (restart) {
		/* to the next RSTn, past it (as libjpeg, given a good file) */
		for (;;) {
			if (s->end - s->p < 2)
				dsp_more(s);
			if (s->p + 1 >= s->end || (s->p[0] == 0xFF && s->p[1] >= 0xD0 && s->p[1] <= 0xD7))
				break;
			s->p++;
		}
		s->p += 2;
		s->stop = s->p > s->end;
	}
	for (i = 0; i < 256; i++) {
		const unsigned char *q;
		unsigned b0;
		if (s->end - s->p < 2)
			dsp_more(s);
		q = s->p;
		if (!s->stop && q + 1 < s->end && q[0] != 0xFF && q[1] != 0xFF) {
			w[i] = (unsigned short) (q[0] << 8 | q[1]);	/* the most */
			s->p = q + 2;
			continue;
		}
		b0 = (unsigned) dsp_byte(s);
		w[i] = (unsigned short) (b0 << 8 | (unsigned) dsp_byte(s));
	}
	pic_dsp->put16(w, 256);
}

/* the DSP shrinking the picture too: each source pixel in the box of the
   pixel shown it falls in (the scaler's centre mapping), each pixel shown
   the mean of its box, rounded as the scaler's 16-bit way does: the same
   pixels, with only those shown coming back. jpeg.a56's tables (at
   D_SHRINK, in the order of the variables V_SCM to V_SMR), and for the
   68030 each MCU's rectangle of pixels shown: from (xa, ya), ce x re of
   them (the last column or row of boxes may go on into the next MCU) */
typedef struct {
	short *xa, *ce, *ya, *re;
	unsigned long *t;
	long at[7], n;			/* each table's place in t; t's length */
} DSPSHR;

static void dsp_shrink_free(DSPSHR *s)
{
	free(s->xa);
	free(s->ya);
	free(s->t);
	memset(s, 0, sizeof *s);
}

/* the tables, or 0: the picture isn't shrunk (or its boxes are over 16
   pixels, or the tables over 4096 words) */
static int dsp_shrink_plan(DSPSHR *s, long ow, long oh, int mw, int mh, long nmx, long nmy, long w, long h)
{
	long x, y, i, maxw = 0, maxh = 0;
	short *cx = NULL, *cy = NULL;
	unsigned long *t;
	memset(s, 0, sizeof *s);
	s->at[0] = 0;				/* SCM: each source column's box */
	s->at[1] = s->at[0] + ow;		/* SRM: each source row's, x 16 */
	s->at[2] = s->at[1] + oh;		/* SWC: each column shown's width - 1, x 16 */
	s->at[3] = s->at[2] + w;		/* SWR: each row shown's height - 1 */
	s->at[4] = s->at[3] + h;		/* SCR: carried down (the DSP clears it) */
	s->at[5] = s->at[4] + 2 * w;		/* SMC: each MCU column's */
	s->at[6] = s->at[5] + 3 * nmx;		/* SMR: each MCU row's */
	s->n = s->at[6] + 3 * nmy;
	if (ow < w || oh < h || (ow == w && oh == h) || s->n > 4096)
		return 0;
	s->t = t = calloc((size_t) s->n, sizeof *t);
	s->xa = malloc((size_t) nmx * 2 * sizeof *s->xa);
	s->ya = malloc((size_t) nmy * 2 * sizeof *s->ya);
	cx = malloc((size_t) ow * sizeof *cx);
	cy = malloc((size_t) oh * sizeof *cy);
	if (t == NULL || s->xa == NULL || s->ya == NULL || cx == NULL || cy == NULL)
		goto no;
	s->ce = s->xa + nmx;
	s->re = s->ya + nmy;
	for (x = 0; x < ow; x++) {
		cx[x] = (short) centre(x, ow, w);
		t[s->at[2] + cx[x]] += 16;
	}
	for (y = 0; y < oh; y++) {
		cy[y] = (short) centre(y, oh, h);
		t[s->at[3] + cy[y]]++;
	}
	for (i = 0; i < w; i++) {
		maxw = (long) t[s->at[2] + i] > maxw ? (long) t[s->at[2] + i] : maxw;
		t[s->at[2] + i] -= 16;
	}
	for (i = 0; i < h; i++) {
		maxh = (long) t[s->at[3] + i] > maxh ? (long) t[s->at[3] + i] : maxh;
		t[s->at[3] + i]--;
	}
	if ((maxw / 16) * maxh > 16)
		goto no;
	for (x = 0; x < ow; x++)
		t[s->at[0] + x] = (unsigned long) (cx[x] - cx[x - x % mw]);
	for (y = 0; y < oh; y++)
		t[s->at[1] + y] = (unsigned long) (cy[y] - cy[y - y % mh]) * 16;
	for (i = 0; i < nmx; i++) {
		long x0 = i * mw, x1 = (x0 + mw < ow ? x0 + mw : ow) - 1;
		int out = x1 + 1 < ow && cx[x1 + 1] == cx[x1];
		unsigned long *e = t + s->at[5] + 3 * i;
		e[0] = (unsigned long) cx[x0];
		e[1] = (unsigned long) (cx[x1] - cx[x0] + 1);
		e[2] = (unsigned long) out;
		s->xa[i] = cx[x0];
		s->ce[i] = (short) (e[1] - (unsigned long) out);
	}
	for (i = 0; i < nmy; i++) {
		long y0 = i * mh, y1 = (y0 + mh < oh ? y0 + mh : oh) - 1;
		int out = y1 + 1 < oh && cy[y1 + 1] == cy[y1];
		unsigned long *e = t + s->at[6] + 3 * i;
		e[0] = (unsigned long) cy[y0];
		e[1] = (unsigned long) (cy[y1] - cy[y0] + 1);
		e[2] = (unsigned long) out;
		s->ya[i] = cy[y0];
		s->re[i] = (short) (e[1] - (unsigned long) out);
	}
	free(cx);
	free(cy);
	return 1;
no:
	free(cx);
	free(cy);
	dsp_shrink_free(s);
	return 0;
}

/* the sums' tables (R << 12 in X; G, B in Y: a pixel's X R << 12 + G,
   its Y B) and, 16 on (jpeg.a56 reads
   each 9 as a ring), the bits shown, 5-6-5, for shrinking: the constants
   of dsp_565's kind */
static const unsigned long dsp_sums[25] = {
	0xFF0000, 0x040000, 0x080000, 0xFF0000, 0x000040, 0x000080, 0xFF0000, 0x000040, 0x000080,
	0, 0, 0, 0, 0, 0, 0,
	0xF80000, 0x004000, 0x008000, 0xFC0000, 0x000200, 0x000400, 0xF80000, 0x000008, 0x000010
};

/* an MCU's pixels from the DSP, into the picture (5-6-5) or the band of
   R G B rows, after the 256-word lots it asks for */
static void dsp_read(PIC *p, long ow, unsigned char *band, DSPSRC *src, long x, long y, int cols, int rows)
{
	unsigned long h;
	for (;;) {
		if (band == NULL)
			h = pic_dsp->get16(p->px + y * p->w + x, cols, rows, p->w);
		else
			h = pic_dsp->get24(band + x * 3, cols, rows, ow * 3);
		if (h == 0 || pic_dsp_failed)
			return;
		if (h != 1 && h != 2) {
			pic_dsp_failed = 1;
			return;
		}
		dsp_feed(src, h == 2);
	}
}

/* what decode_dsp needs of a JPEG, from libjpeg's headers (dsp_from_lj)
   or a TJpgDec build's (jh_read) */
typedef struct {
	int grey;			/* one component; else Y Cb Cr */
	int direct;			/* the DSP's pixels are the picture's, 5-6-5 */
	int k;				/* n/8 of the size */
	int hy, vy;			/* the luma's sampling */
	int nb;				/* blocks in an MCU */
	int bci[10];			/* each block's component */
	int cr_own;			/* Cr has an AC table of its own */
	long ow, oh;			/* the size at k/8 */
	long mcols, mrows;		/* MCUs across and down */
	long ri;			/* the restart interval */
	const unsigned char *dcb[3], *dcv[3], *acb[3], *acv[3];	/* each component's Huffman tables: bits[17], values */
	const unsigned short *q[3];	/* its quantisers, in the natural order */
	/* the scan: in memory from p to end, or (fill) streamed, its first
	   bytes from p to end */
	const unsigned char *p, *end;
	long (*fill)(void *u, unsigned char *buf, long n);
	void *fu;
	/* the rows shown to row() as they are made (pic_jpeg_rows); NULL:
	   into the picture */
	void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha);
	void *ru;
	int *on;			/* set while the DSP is held */
#ifdef PIC_LIBJPEG
	j_decompress_ptr c;
	jvirt_barray_ptr *coef;		/* a progressive JPEG's coefficients, or NULL */
#endif
} DSPJ;

/* 1 decoded, 0 not (why), -1 the DSP stopped answering, -2 it couldn't
   be had */
/* a turn between the set-up's steps (the Huffman tables, the fast AC tables,
   the quantisers: 70 ms together on a stock Falcon, before the first MCU's
   poll; EPlay, 3 Nov 2026); the DSP waits for the host meanwhile */
#define SETUP_TURN() \
	do { \
		if (pic_poll != NULL && !pic_poll()) { \
			*why = PIC_STOPPED; \
			goto out; \
		} \
	} while (0)

static int decode_dsp(DSPJ *dj, PIC *p, SCALER *sc, int *why)
{
	int grey = dj->grey, direct = dj->direct, k = dj->k;
	int hy = dj->hy, vy = dj->vy, nb = dj->nb;
	int mw = hy * k, mh = vy * k, b, i, ci, seen = 0, ok = 0, ft[3], coefs = 0;
	long ow = dj->ow, oh = dj->oh, mx, my;
	long mcols = dj->mcols, mrows = dj->mrows;
	unsigned long w[64 * 3];
	unsigned char *band = NULL, *bal = NULL;
	unsigned short *bpx = NULL;
	PIC bp;
	DSPSRC src;
	DSPSHR shr;
	DSPTMP *tmp;
	int shrink = !direct && pic_dsp_shrink && dsp_shrink_plan(&shr, ow, oh, mw, mh, mcols, mrows, p->w, p->h);
	int rows_mode = dj->row != NULL && (direct || shrink);
#ifdef PIC_LIBJPEG
	coefs = dj->coef != NULL;
#endif

	memset(&src, 0, sizeof src);
	if (!direct && !shrink) {
		band = malloc((size_t) ow * mh * 3);
		if (band == NULL || !sc_init(sc, p, ow, oh)) {
			free(band);
			*why = PIC_MEMORY;
			return 0;
		}
		sc->row = dj->row;
		sc->ru = dj->ru;
	} else if (rows_mode) {
		/* the rows an MCU row makes, handed on after it */
		long lines = mh;
		if (shrink)
			for (my = 0; my < mrows; my++)
				if (shr.re[my] > lines)
					lines = shr.re[my];
		bpx = malloc((size_t) p->w * (size_t) lines * 2);
		bal = malloc((size_t) p->w);
		if (bpx == NULL || bal == NULL) {
			free(bpx);
			free(bal);
			if (shrink)
				dsp_shrink_free(&shr);
			*why = PIC_MEMORY;
			return 0;
		}
		memset(bal, 255, (size_t) p->w);
		bp = *p;
		bp.px = bpx;
	}
	if (dj->fill != NULL) {
		/* streamed: the scan's first bytes, and the rest as it is read */
		long have = (long) (dj->end - dj->p);
		src.cap = have > 4096 ? have : 4096;
		src.buf = malloc((size_t) src.cap);
		if (src.buf == NULL) {
			free(band);
			free(bpx);
			free(bal);
			if (shrink)
				dsp_shrink_free(&shr);
			*why = PIC_MEMORY;
			return 0;
		}
		memcpy(src.buf, dj->p, (size_t) have);
		src.fill = dj->fill;
		src.fu = dj->fu;
	}
	if (pic_poll != NULL && !pic_poll()) {
		/* (the headers read and the buffers had: a turn before the DSP's
		   program loads, 65 ms of a stock Falcon in one piece before) */
		free(band);
		free(bpx);
		free(bal);
		free(src.buf);
		if (shrink)
			dsp_shrink_free(&shr);
		*why = PIC_STOPPED;
		return 0;
	}
	if ((tmp = malloc(sizeof *tmp)) == NULL || !pic_dsp->begin(PIC_DSP_JPEG)) {
		int had = tmp != NULL;
		free(tmp);
		free(band);
		free(bpx);
		free(bal);
		free(src.buf);
		if (shrink)
			dsp_shrink_free(&shr);
		if (!had)
			*why = PIC_MEMORY;
		return had ? -2 : 0;
	}
	src.w = tmp->w;
	if (dj->on != NULL)
		*dj->on = 1;
	pic_dsp_failed = 0;
	/* (its program loaded, 30 to 45 ms of a stock Falcon: a turn; a stop
	   there is taken at once, not left to the rows: a poll that said stop
	   once needn't say it again, tests/pic's slices) */
	if (pic_poll != NULL && !pic_poll()) {
		*why = PIC_STOPPED;
		goto out;
	}

	/* the setup: the variables (jpeg.a56's V_M to V_TB) */
	memset(w, 0, sizeof w);
	w[0x00] = (unsigned long) k;
	w[0x01] = (unsigned long) nb;
	w[0x02] = (unsigned long) mw;
	w[0x03] = (unsigned long) hy;
	w[0x04] = (unsigned long) vy;
	w[0x05] = grey ? 1 : 3;
	w[0x06] = direct ? 0 : 1;
	w[0x09] = (unsigned long) mcols;
	w[0x0a] = (unsigned long) mrows;
	w[0x0b] = (unsigned long) (ow - (mcols - 1) * mw);
	w[0x0c] = (unsigned long) mw * 3;
	w[0x0e] = (unsigned long) (oh - (mrows - 1) * mh);
	w[0x0f] = (unsigned long) mh;
	w[0x13] = coefs ? 0 : (unsigned long) dj->ri;
	/* the fast AC tables jpeg.a56 makes: Cr's is Cb's when they share
	   their Huffman table, as they mostly do */
	ft[0] = 0;
	ft[1] = 1;
	ft[2] = grey || dj->cr_own ? 2 : 1;
	w[0x2b] = grey ? 1 : (unsigned long) ft[2] + 1;
	w[0x2c] = coefs ? 2 : 0;		/* V_SCALE: the coefficients come */
	if (shrink) {
		/* V_SCALE, the tables' places, the width shown */
		w[0x2c] |= 1;
		for (i = 0; i < 7; i++)
			w[0x2d + i] = (unsigned long) (D_SHRINK + shr.at[i]);
		w[0x34] = (unsigned long) p->w;
	}
	dsp_load(D_LOADX, D_VARS, w, 0x35);
	/* each block's quantisers, where its pixels go, the pitch, the bias,
	   its Huffman tables and DC predictor */
	for (b = 0; b < nb; b++) {
		unsigned long *e = w + 8 * b;
		ci = dj->bci[b];
		e[0] = (unsigned long) (D_QT + 64 * ci);
		if (ci == 0) {
			e[1] = (unsigned long) (D_YPL + (seen / hy) * k * mw + (seen % hy) * k);
			e[2] = (unsigned long) (mw - k);
			e[3] = 0x4000;		/* the DC + 4: each pixel + 1/2, rounded */
			seen++;
		} else {
			e[1] = ci == 1 ? D_CBP : D_CRP;
			e[2] = 0;
			e[3] = 0;
		}
		e[4] = (unsigned long) (D_HLA + 0x200 * ci);
		e[5] = (unsigned long) (D_HLA + 0x100 + 0x200 * ci);
		e[6] = (unsigned long) (D_PRED + ci);
		e[7] = (unsigned long) (D_FT + 0x200 * ft[ci]);	/* its fast AC table */
	}
	dsp_load(D_LOADX, D_BT, w, 8L * nb);
	memset(w, 0, sizeof w);
	dsp_load(D_LOADX, D_BLK, w, 64);
	if (grey) {
		for (i = 0; i < k * k * 3; i += 3) {
			w[i] = D_TR + 384;
			w[i + 1] = D_TG + 384;
			w[i + 2] = D_TB + 384;
		}
		dsp_load(D_LOADX, D_TRM, w, (long) k * k * 3);
	}
	dsp_fixed(tmp);
	SETUP_TURN();
	for (ci = 0; ci < (grey ? 1 : 3) && !coefs; ci++) {
		dsp_huff(dj->dcb[ci], dj->dcv[ci], D_HLA + 0x200 * ci, tmp);
		dsp_huff(dj->acb[ci], dj->acv[ci], D_HLA + 0x100 + 0x200 * ci, tmp);
		SETUP_TURN();
	}
	/* the transform, the quantisers (Q * 2048), the format's constants */
	dsp_matrix(w, k);
	dsp_load(D_LOADY, 0, w, 8L * k);
	for (ci = 0; ci < (grey ? 1 : 3); ci++) {
		const unsigned short *q = dj->q[ci];
		for (i = 0; i < 64; i++) {
			unsigned long v = (unsigned long) q[i] * 2048;
			w[64 * ci + i] = v > 0x7FFFFFUL ? 0x7FFFFFUL : v;
		}
	}
	dsp_load(D_LOADY, D_QT, w, grey ? 64 : 3 * 64);
	SETUP_TURN();
	if (shrink) {
		unsigned long *kt = tmp->a;
		/* each box's divisor: 65536 / n rounded (the scaler's), x 64; a
		   box's columns - 1 x 16 + its rows - 1 */
		for (i = 0; i < 256; i++) {
			long n = (long) (i / 16 + 1) * (i % 16 + 1);
			kt[i] = n > 16 ? 0 : n == 1 ? 65536UL * 64 : (unsigned long) ((65536L + n / 2) / n) * 64;
		}
		dsp_load(D_LOADY, D_KT, kt, 256);
		dsp_load(D_LOADY, D_SHRINK, shr.t, shr.at[4]);
		dsp_load(D_LOADY, (unsigned) (D_SHRINK + shr.at[5]), shr.t + shr.at[5], shr.n - shr.at[5]);
		dsp_load(D_LOADY, D_CONST, dsp_sums, 25);
	} else {
		dsp_load(D_LOADY, D_CONST, direct ? dsp_565 : dsp_rgb, 9);
	}

	/* the scan, from where the headers end */
	if (src.buf != NULL) {
		src.p = src.buf;
		src.end = src.buf + (dj->end - dj->p);
	} else {
		src.p = dj->p;
		src.end = dj->end;
	}
#ifdef PIC_LIBJPEG
	src.c = dj->c;
	src.coef = dj->coef;
#endif
	src.mcols = mcols;
	src.mrows = mrows;
	src.nb = nb;
	src.hy = hy;
	src.vy = vy;
	w[0] = D_DECODE;
	pic_dsp->put(w, 1);
	for (my = 0; my < mrows && !pic_dsp_failed; my++) {
		int rows = (int) (oh - my * mh < mh ? oh - my * mh : mh);
		/* rows mode: the rows this MCU row makes, from y0 */
		long y0 = rows_mode ? (shrink ? shr.ya[my] : my * mh) : 0;
		for (mx = 0; mx < mcols && !pic_dsp_failed; mx++) {
			if (shrink)
				dsp_read(rows_mode ? &bp : p, ow, NULL, &src, shr.xa[mx], shr.ya[my] - y0, shr.ce[mx], shr.re[my]);
			else
				dsp_read(rows_mode ? &bp : p, ow, band, &src, mx * mw, my * mh - y0,
					 (int) (ow - mx * mw < mw ? ow - mx * mw : mw), rows);
			/* a turn every 8 MCUs inside a wide row too (a 500-wide cover at
			   2/8 left 75 ms between turns on a stock Falcon: EPlay, 3 Nov
			   2026); the DSP waits for the next scan words meanwhile, as it
			   does between rows. From a progressive JPEG's coefficients a
			   turn every MCU: each is up to 6 blocks of 65 words from the
			   68030, and 8 of them were the longest stretch of its decode
			   (30 ms on Hatari's Falcon, about 115 ms reported of a stock
			   Falcon for a 572 by 429 photo; tests/pic/hatari, 13 Dec 2026) */
			if (pic_poll != NULL && (coefs || (mx & 7) == 7) && mx + 1 < mcols && !pic_dsp_failed && !pic_poll()) {
				*why = PIC_STOPPED;
				goto out;
			}
		}
		if (rows_mode && !pic_dsp_failed) {
			int r, n = shrink ? shr.re[my] : rows;
			for (r = 0; r < n; r++)
				dj->row(dj->ru, y0 + r, bpx + (long) r * p->w, bal);
		}
		if (band != NULL && !pic_dsp_failed) {
			for (i = 0; i < rows; i++)
				if (!sc_row_rgb(sc, band + (long) i * ow * 3)) {
					*why = PIC_STOPPED;
					goto out;
				}
		} else if (pic_poll != NULL && !pic_poll()) {
			*why = PIC_STOPPED;
			goto out;
		}
	}
	ok = 1;
	if (band == NULL && !rows_mode)
		sc->made = p->h;	/* (each row of the picture from the DSP itself) */
out:
	pic_dsp->end(ok && !pic_dsp_failed);
	if (dj->on != NULL)
		*dj->on = 0;
	free(tmp);
	free(band);
	free(bpx);
	free(bal);
	free(src.buf);
	if (shrink)
		dsp_shrink_free(&shr);
	return pic_dsp_failed ? -1 : ok;
}

/* the check, the first time: a known picture (32 x 24, smooth colours,
   4:2:0) decoded on the DSP and on the 68030, at its size (5-6-5 from the
   DSP) and at 10 x 7 (from 3/8 by the scaler): the same within a step or
   two of 5-6-5 (the DSP repeats the chroma where libjpeg's 68030 way
   blends it, and its transform is exact) */
static const unsigned char dsp_test_jpg[] = {
	0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
	0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x03, 0x02, 0x02, 0x03, 0x02, 0x02, 0x03,
	0x03, 0x03, 0x03, 0x04, 0x03, 0x03, 0x04, 0x05, 0x08, 0x05, 0x05, 0x04, 0x04, 0x05, 0x0a, 0x07,
	0x07, 0x06, 0x08, 0x0c, 0x0a, 0x0c, 0x0c, 0x0b, 0x0a, 0x0b, 0x0b, 0x0d, 0x0e, 0x12, 0x10, 0x0d,
	0x0e, 0x11, 0x0e, 0x0b, 0x0b, 0x10, 0x16, 0x10, 0x11, 0x13, 0x14, 0x15, 0x15, 0x15, 0x0c, 0x0f,
	0x17, 0x18, 0x16, 0x14, 0x18, 0x12, 0x14, 0x15, 0x14, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x03, 0x04,
	0x04, 0x05, 0x04, 0x05, 0x09, 0x05, 0x05, 0x09, 0x14, 0x0d, 0x0b, 0x0d, 0x14, 0x14, 0x14, 0x14,
	0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
	0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
	0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0xff, 0xc0,
	0x00, 0x11, 0x08, 0x00, 0x18, 0x00, 0x20, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
	0x01, 0xff, 0xc4, 0x00, 0x1f, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
	0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
	0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
	0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23,
	0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17,
	0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,
	0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,
	0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
	0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
	0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7,
	0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5,
	0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1,
	0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xc4, 0x00, 0x1f, 0x01, 0x00, 0x03,
	0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x11, 0x00,
	0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
	0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
	0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15,
	0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27,
	0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
	0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
	0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
	0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6,
	0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4,
	0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2,
	0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9,
	0xfa, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0xfa,
	0x97, 0x47, 0xb5, 0x8e, 0xe6, 0x35, 0xe0, 0x1c, 0xd6, 0xac, 0xde, 0x19, 0x8e, 0x78, 0xf8, 0x41,
	0xd3, 0xd2, 0xb8, 0x7f, 0x08, 0x78, 0x95, 0x24, 0x54, 0xcb, 0x57, 0xa8, 0xe9, 0x5a, 0x94, 0x73,
	0xc6, 0x39, 0x07, 0x22, 0xbf, 0x9b, 0xe1, 0x83, 0xad, 0x87, 0x9e, 0x88, 0xf4, 0x70, 0xf9, 0x4d,
	0x4c, 0xb3, 0x5b, 0x6c, 0x79, 0xd6, 0xbf, 0xe0, 0x85, 0x65, 0x6c, 0x47, 0xfa, 0x57, 0x92, 0xf8,
	0xb3, 0xc1, 0x7e, 0x5e, 0xfc, 0x27, 0xe9, 0x5f, 0x54, 0x5e, 0xdb, 0xc5, 0x71, 0x19, 0xe0, 0x1a,
	0xf3, 0xff, 0x00, 0x14, 0xf8, 0x7d, 0x25, 0x57, 0xc2, 0xd7, 0xeb, 0x5c, 0x3b, 0x8c, 0xa9, 0x4e,
	0x51, 0x52, 0x3e, 0x9e, 0x8f, 0x15, 0xcb, 0x00, 0xb9, 0x5c, 0x8f, 0x9e, 0x7c, 0x27, 0xe3, 0x13,
	0x0e, 0xc0, 0x5f, 0x1f, 0x8d, 0x7a, 0xff, 0x00, 0x87, 0x3c, 0x74, 0xbb, 0x53, 0x32, 0x7e, 0xb4,
	0x51, 0x5e, 0xbd, 0x6c, 0xbf, 0x0e, 0xf5, 0x71, 0x3f, 0x58, 0xe2, 0x2c, 0x0d, 0x08, 0x53, 0x6d,
	0x44, 0xee, 0xac, 0x7c, 0x5d, 0x1c, 0xe8, 0x32, 0xe0, 0xfe, 0x34, 0xb7, 0xba, 0x8c, 0x77, 0x48,
	0x79, 0x06, 0x8a, 0x2b, 0x7c, 0x1e, 0x0e, 0x95, 0x39, 0xae, 0x54, 0x7f, 0x1b, 0xf1, 0x65, 0x49,
	0x51, 0x94, 0xb9, 0x1d, 0x8f, 0xff, 0xd9
};

static int dsp_close(const PIC *a, const PIC *b)
{
	long i, n = (long) a->w * a->h, sum = 0;
	if (a->w != b->w || a->h != b->h)
		return 0;
	for (i = 0; i < n; i++) {
		int d1 = ((a->px[i] >> 11) & 31) - ((b->px[i] >> 11) & 31);
		int d2 = ((a->px[i] >> 5) & 63) - ((b->px[i] >> 5) & 63);
		int d3 = (a->px[i] & 31) - (b->px[i] & 31);
		d1 = d1 < 0 ? -d1 : d1;
		d2 = d2 < 0 ? -d2 : d2;
		d3 = d3 < 0 ? -d3 : d3;
		if (d1 > 3 || d2 > 6 || d3 > 3)
			return 0;
		sum += d1 + d2 / 2 + d3;
	}
	return sum <= n * 3;		/* a step in each component at most, on the whole */
}

/* the check takes the program's turns but isn't stopped by one: a stop
   there gave the check's picture back unmade, which made the DSP's verdict
   "no" for good, and every picture after went to the CPU (EChat's photos,
   13 Dec 2026). The stop is held (dsp_check_poll) and taken by the
   picture that asked for the check, once the check has its answer */
static int (*dsp_check_was)(void);
static int dsp_check_stop;
static int dsp_check_poll(void);

static int dsp_check(void)
{
	static const short size[2][2] = { { 32, 24 }, { 10, 7 } };
	int s, ok = 1, why;
	dsp_check_was = pic_poll;
	if (pic_poll != NULL)
		pic_poll = dsp_check_poll;
	for (s = 0; s < 2 && ok; s++) {
		PIC *a, *b;
		dsp_testing = 1;
		a = pic_decode(dsp_test_jpg, (long) sizeof dsp_test_jpg, size[s][0], size[s][1], 1024, &why);
		dsp_testing = 2;
		b = pic_decode(dsp_test_jpg, (long) sizeof dsp_test_jpg, size[s][0], size[s][1], 1024, &why);
		ok = a != NULL && b != NULL && dsp_close(a, b);
		pic_free(a);
		pic_free(b);
	}
	dsp_testing = 0;
	pic_poll = dsp_check_was;
	return ok;
}

/* 1 the DSP may take the picture; 0 not, and *stopped set when a turn in
   the check said stop (the picture is then stopped, PIC_STOPPED) */
static int dsp_usable(int *stopped)
{
	*stopped = 0;
	if (pic_dsp == NULL || dsp_state < 0 || dsp_testing == 2)
		return 0;
	if (dsp_testing == 1 || dsp_state > 0)
		return 1;
	dsp_check_stop = 0;
	dsp_state = dsp_check() ? 1 : -1;
	if (dsp_check_stop) {
		*stopped = 1;
		return 0;
	}
	return dsp_state > 0;
}

#ifdef PIC_LIBJPEG
#define DSP_CPU "68030"
#else
#define DSP_CPU "68000"
#endif

const char *pic_dsp_state(void)
{
	return pic_dsp == NULL || dsp_state < 0 ? DSP_CPU : dsp_state > 0 ? "DSP" : "-";
}

#if defined(PIC_TJPGD_DSP) || defined(PIC_CHECK_HEADERS)
/* ---- a baseline JPEG's headers for the DSP, without libjpeg (TJpgDec's
   builds with PIC_TJPGD_DSP: a 68000 program on a Falcon) ---- */

/* the markers up to the scan, read through fill: the tables decode_dsp
   needs, and SOI with every segment TJpgDec reads (not APPn, COM) kept
   in rep, to give it again (with what was read of the scan) if the DSP
   doesn't take the picture */
typedef struct {
	long (*fill)(void *u, unsigned char *buf, long n);
	void *fu;
	unsigned char in[1024];		/* read ahead: in[at] to in[n] */
	int at, n, eof;
	unsigned char rep[4096];
	int nrep, over;			/* over: rep ran out (the picture can't be given again) */
	unsigned char seg[1100];	/* a segment being read (APPn and COM aren't kept) */
	int sof, prec, w, h, nc, id[3], hs[3], vs[3], tq[3];
	int ns, sid[3], td[3], ta[3];
	int jfif, adobe, transform;
	unsigned char hb[2][4][17], hv[2][4][256], hok[2][4];
	unsigned short qv[4][64];
	unsigned char qok[4];
	long ri;
} JH;

static int jh_byte(JH *j)
{
	if (j->at == j->n) {
		long k;
		if (j->eof)
			return -1;
		k = j->fill(j->fu, j->in, (long) sizeof j->in);
		if (k <= 0) {
			j->eof = 1;
			return -1;
		}
		j->n = (int) k;
		j->at = 0;
	}
	return j->in[j->at++];
}

static void jh_keep(JH *j, const unsigned char *b, int n)
{
	if (j->over || j->nrep + n > (int) sizeof j->rep) {
		j->over = 1;
		return;
	}
	memcpy(j->rep + j->nrep, b, (size_t) n);
	j->nrep += n;
}

/* 1 read to the scan, 0 damaged (or a segment too long to keep) */
static int jh_read(JH *j)
{
	int c, m, len, i;
	if (jh_byte(j) != 0xFF || jh_byte(j) != 0xD8)
		return 0;
	jh_keep(j, (const unsigned char *) "\xFF\xD8", 2);
	for (;;) {
		unsigned char mk[4];
		do
			c = jh_byte(j);
		while (c == 0xFF);
		if (c < 0)
			return 0;
		m = c;
		if (m == 0xD9 || (m >= 0xD0 && m <= 0xD8) || m == 0x01)
			return 0;		/* the end, or a marker with no length, before the scan */
		if ((c = jh_byte(j)) < 0 || (len = jh_byte(j)) < 0)
			return 0;
		len |= c << 8;
		if (len < 2)
			return 0;
		len -= 2;
		if ((m >= 0xE0 && m <= 0xEF) || m == 0xFE) {
			/* APPn, COM: JFIF's and Adobe's say what the colours are */
			for (i = 0; i < len; i++) {
				if ((c = jh_byte(j)) < 0)
					return 0;
				if (i < 12)
					j->seg[i] = (unsigned char) c;
			}
			if (m == 0xE0 && len >= 5 && memcmp(j->seg, "JFIF\0", 5) == 0)
				j->jfif = 1;
			if (m == 0xEE && len >= 12 && memcmp(j->seg, "Adobe", 5) == 0) {
				j->adobe = 1;
				j->transform = j->seg[11];
			}
			continue;
		}
		if (len > (int) sizeof j->seg)
			return 0;
		for (i = 0; i < len; i++) {
			if ((c = jh_byte(j)) < 0)
				return 0;
			j->seg[i] = (unsigned char) c;
		}
		mk[0] = 0xFF;
		mk[1] = (unsigned char) m;
		mk[2] = (unsigned char) ((len + 2) >> 8);
		mk[3] = (unsigned char) (len + 2);
		jh_keep(j, mk, 4);
		jh_keep(j, j->seg, len);
		if (m == 0xDB) {		/* DQT: the quantisers, zigzag to the natural order */
			int at = 0;
			while (at < len) {
				int pq = j->seg[at] >> 4, tq = j->seg[at] & 15, k;
				if (tq > 3 || at + 1 + (pq ? 128 : 64) > len)
					return 0;
				for (k = 0; k < 64; k++)
					j->qv[tq][dsp_zz[k]] = pq ? (unsigned short) (j->seg[at + 1 + 2 * k] << 8 | j->seg[at + 2 + 2 * k]) :
						j->seg[at + 1 + k];
				j->qok[tq] = (unsigned char) (pq ? 2 : 1);	/* (16 bits: not baseline) */
				at += 1 + (pq ? 128 : 64);
			}
		} else if (m == 0xC4) {		/* DHT */
			int at = 0;
			while (at + 17 <= len) {
				int tc = j->seg[at] >> 4, th = j->seg[at] & 15, k, n = 0;
				if (tc > 1 || th > 3)
					return 0;
				j->hb[tc][th][0] = 0;
				for (k = 1; k <= 16; k++)
					n += j->hb[tc][th][k] = j->seg[at + k];
				if (n > 256 || at + 17 + n > len)
					return 0;
				memcpy(j->hv[tc][th], j->seg + at + 17, (size_t) n);
				j->hok[tc][th] = 1;
				at += 17 + n;
			}
		} else if (m == 0xDD) {		/* DRI */
			if (len < 2)
				return 0;
			j->ri = (long) j->seg[0] << 8 | j->seg[1];
		} else if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {	/* SOFn */
			if (len < 6)
				return 0;
			j->sof = m;
			j->prec = j->seg[0];
			j->h = j->seg[1] << 8 | j->seg[2];
			j->w = j->seg[3] << 8 | j->seg[4];
			j->nc = j->seg[5];
			if (len < 6 + 3 * j->nc)
				return 0;
			for (i = 0; i < j->nc && i < 3; i++) {
				j->id[i] = j->seg[6 + 3 * i];
				j->hs[i] = j->seg[7 + 3 * i] >> 4;
				j->vs[i] = j->seg[7 + 3 * i] & 15;
				j->tq[i] = j->seg[8 + 3 * i];
			}
		} else if (m == 0xDA) {		/* SOS: the scan follows */
			if (len < 1)
				return 0;
			j->ns = j->seg[0];
			if (len < 1 + 2 * j->ns + 3)
				return 0;
			for (i = 0; i < j->ns && i < 3; i++) {
				j->sid[i] = j->seg[1 + 2 * i];
				j->td[i] = j->seg[2 + 2 * i] >> 4;
				j->ta[i] = j->seg[2 + 2 * i] & 15;
			}
			return 1;
		}
	}
}

/* decode_dsp's description of the picture (shown at w x h): 1, or 0 when
   jpeg.a56 doesn't take it (as libjpeg's dsp_takes: baseline, 8 bits, a
   scan of every component, grey or Y Cb Cr with the luma at 1 or 2 and
   the chroma at 1, every table there) */
static int jh_dsp(JH *j, int w, int h, DSPJ *dj)
{
	int i, k, nb = 0;
	memset(dj, 0, sizeof *dj);
	if (j->sof != 0xC0 || j->prec != 8 || (j->nc != 1 && j->nc != 3) || j->ns != j->nc || j->w <= 0 || j->h <= 0)
		return 0;
	for (i = 0; i < j->nc; i++)
		if (j->sid[i] != j->id[i] || j->tq[i] > 3 || j->qok[j->tq[i]] != 1 || j->td[i] > 3 || j->ta[i] > 3 ||
		    !j->hok[0][j->td[i]] || !j->hok[1][j->ta[i]])
			return 0;
	if (j->nc == 3) {
		/* RGB, not Y Cb Cr: Adobe's transform 0, or (neither JFIF nor
		   Adobe) components named R, G, B (libjpeg's choice) */
		if ((j->adobe && j->transform == 0) ||
		    (!j->jfif && !j->adobe && j->id[0] == 'R' && j->id[1] == 'G' && j->id[2] == 'B'))
			return 0;
		if (j->hs[0] < 1 || j->hs[0] > 2 || j->vs[0] < 1 || j->vs[0] > 2 || j->hs[1] != 1 || j->vs[1] != 1 ||
		    j->hs[2] != 1 || j->vs[2] != 1)
			return 0;
	}
	/* n/8 of the size: the least n still as big as shown (libjpeg's) */
	for (k = 1; k < 8; k++)
		if (((long) j->w * k + 7) / 8 >= w && ((long) j->h * k + 7) / 8 >= h)
			break;
	if (k < 2)
		return 0;		/* at 1/8 the 68000's is quick (the blocks' averages, no IDCT) */
	dj->grey = j->nc == 1;
	dj->k = k;
	dj->hy = dj->grey ? 1 : j->hs[0];
	dj->vy = dj->grey ? 1 : j->vs[0];
	dj->ow = ((long) j->w * k + 7) / 8;
	dj->oh = ((long) j->h * k + 7) / 8;
	dj->direct = dj->ow == w && dj->oh == h;
	dj->mcols = ((long) j->w + 8 * dj->hy - 1) / (8 * dj->hy);
	dj->mrows = ((long) j->h + 8 * dj->vy - 1) / (8 * dj->vy);
	for (i = 0; i < dj->hy * dj->vy; i++)
		dj->bci[nb++] = 0;
	if (!dj->grey) {
		dj->bci[nb++] = 1;
		dj->bci[nb++] = 2;
	}
	dj->nb = nb;
	dj->ri = j->ri;
	dj->cr_own = !dj->grey && j->ta[2] != j->ta[1];
	for (i = 0; i < j->nc; i++) {
		dj->dcb[i] = j->hb[0][j->td[i]];
		dj->dcv[i] = j->hv[0][j->td[i]];
		dj->acb[i] = j->hb[1][j->ta[i]];
		dj->acv[i] = j->hv[1][j->ta[i]];
		dj->q[i] = j->qv[j->tq[i]];
	}
	/* the scan's first bytes, read already */
	dj->p = j->in + j->at;
	dj->end = j->in + j->n;
	dj->fill = j->fill;
	dj->fu = j->fu;
	return 1;
}

/* a file in memory, read through a fill */
typedef struct {
	const unsigned char *d;
	long left;
} MEMF;

static long mem_fill(void *u, unsigned char *buf, long n)
{
	MEMF *m = u;
	if (n > m->left)
		n = m->left;
	memcpy(buf, m->d, (size_t) n);
	m->d += n;
	m->left -= n;
	return n;
}
#endif

#ifndef PIC_LIBJPEG
/* the JPEG given again to TJpgDec, after the DSP didn't take it: the
   segments kept, what was read of the scan, then the rest from fill */
typedef struct {
	JH *j;
	int at;				/* in rep, then in in */
	int part;
} REPLAY;

static long replay_fill(void *u, unsigned char *buf, long n)
{
	REPLAY *r = u;
	JH *j = r->j;
	long k;
	if (r->part == 0) {
		k = j->nrep - r->at;
		if (k > n)
			k = n;
		memcpy(buf, j->rep + r->at, (size_t) k);
		r->at += (int) k;
		if (r->at == j->nrep) {
			r->part = 1;
			r->at = j->at;
		}
		if (k > 0)
			return k;
	}
	if (r->part == 1) {
		k = j->n - r->at;
		if (k > n)
			k = n;
		memcpy(buf, j->in + r->at, (size_t) k);
		r->at += (int) k;
		if (r->at == j->n)
			r->part = 2;
		if (k > 0)
			return k;
	}
	return j->eof ? 0 : j->fill(j->fu, buf, n);
}

/* the JPEG on the DSP when it takes it: 1 made, 0 not (why); -1 the DSP
   didn't take it or couldn't be had, and nothing of the scan was read
   (*j for the replay); -2 the DSP stopped answering in the scan (from now
   on the 68000 does them) */
static int jpeg_on_dsp(JH *j, PIC *p, SCALER *sc, int w, int h,
		       void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha), void *ru, int *why)
{
	DSPJ dj;
	int ok, stopped;
	if (!dsp_usable(&stopped)) {
		if (!stopped)
			return -1;
		*why = PIC_STOPPED;
		return 0;
	}
	if (!jh_read(j)) {
		*why = PIC_DAMAGED;
		return j->over ? -2 : -1;	/* (TJpgDec, from the replay, says what is wrong) */
	}
	if (!jh_dsp(j, w, h, &dj))
		return -1;
	dj.row = row;
	dj.ru = ru;
	p->how = PIC_JPEG;
	p->scale = dj.k;
	ok = decode_dsp(&dj, p, sc, why);
	if (ok == -2)
		return -1;		/* not had: nothing of the scan was sent */
	if (ok < 0) {
		if (dsp_testing == 0)
			dsp_state = -1;
		return -2;
	}
	return ok;
}
#endif

#endif /* PIC_LIBJPEG || PIC_TJPGD_DSP */

#ifdef PIC_LIBJPEG
/* the JPEGs it takes: 8-bit baseline (Huffman, one scan) of grey or of
   Y Cb Cr with the chroma at most halved each way, shown at 2/8 of the
   size or more (at 1/8 there is no transform to speak of) */
static int dsp_takes(j_decompress_ptr c, int k)
{
	jpeg_component_info *ci = c->comp_info;
	int i;
	if (k < 2 || c->data_precision != 8 || c->progressive_mode || c->arith_code || c->master->lossless ||
	    c->inputctl->has_multiple_scans || c->blocks_in_MCU > 6)
		return 0;
	for (i = 0; i < c->num_components; i++)
		if (c->dc_huff_tbl_ptrs[ci[i].dc_tbl_no] == NULL || c->ac_huff_tbl_ptrs[ci[i].ac_tbl_no] == NULL ||
		    ci[i].quant_table == NULL)
			return 0;
	if (c->num_components == 1)
		return c->jpeg_color_space == JCS_GRAYSCALE;
	return c->num_components == 3 && c->jpeg_color_space == JCS_YCbCr && c->comps_in_scan == 3 &&
	       ci[0].h_samp_factor <= 2 && ci[0].v_samp_factor <= 2 && ci[1].h_samp_factor == 1 &&
	       ci[1].v_samp_factor == 1 && ci[2].h_samp_factor == 1 && ci[2].v_samp_factor == 1;
}

/* a JPEG libjpeg reads into coefficients (progressive or
   arithmetic-coded), whose transform and colours the DSP may take: the
   kinds it takes from the scan otherwise */
static int dsp_takes_coef(j_decompress_ptr c, int k)
{
	jpeg_component_info *ci = c->comp_info;
	int i;
	if (k < 2 || c->data_precision != 8 || c->master->lossless || !(c->progressive_mode || c->arith_code))
		return 0;
	for (i = 0; i < c->num_components; i++)
		if (ci[i].quant_table == NULL && c->quant_tbl_ptrs[ci[i].quant_tbl_no] == NULL)
			return 0;
	if (c->num_components == 1)
		return c->jpeg_color_space == JCS_GRAYSCALE;
	return c->num_components == 3 && c->jpeg_color_space == JCS_YCbCr && ci[0].h_samp_factor <= 2 &&
	       ci[0].v_samp_factor <= 2 && ci[1].h_samp_factor == 1 && ci[1].v_samp_factor == 1 &&
	       ci[2].h_samp_factor == 1 && ci[2].v_samp_factor == 1;
}

/* decode_dsp's description of a JPEG from libjpeg's headers; coef: a
   progressive one's coefficients, or NULL */
static void dsp_from_lj(LJ *j, int k, jvirt_barray_ptr *coef, DSPJ *dj)
{
	j_decompress_ptr c = &j->ci;
	int b, ci;
	memset(dj, 0, sizeof *dj);
	dj->grey = c->num_components == 1;
	dj->direct = c->out_color_space == JCS_RGB565;
	dj->k = k;
	dj->hy = dj->grey ? 1 : c->comp_info[0].h_samp_factor;
	dj->vy = dj->grey ? 1 : c->comp_info[0].v_samp_factor;
	dj->nb = coef == NULL ? c->blocks_in_MCU : dj->hy * dj->vy + (dj->grey ? 0 : 2);
	dj->ow = (long) c->output_width;
	dj->oh = (long) c->output_height;
	/* MCUs across and down: the scan's, or (coefficients, read from
	   every scan) the frame's */
	dj->mcols = coef == NULL ? (long) c->MCUs_per_row : ((long) c->image_width + 8 * dj->hy - 1) / (8 * dj->hy);
	dj->mrows = coef == NULL ? (long) c->MCU_rows_in_scan : ((long) c->image_height + 8 * dj->vy - 1) / (8 * dj->vy);
	dj->ri = coef == NULL ? (long) c->restart_interval : 0;
	for (b = 0; b < dj->nb && b < 10; b++)
		dj->bci[b] = coef != NULL ? (b < dj->hy * dj->vy ? 0 : b - dj->hy * dj->vy + 1) :
			     c->cur_comp_info[c->MCU_membership[b]]->component_index;
	dj->cr_own = !dj->grey && c->comp_info[2].ac_tbl_no != c->comp_info[1].ac_tbl_no;
	for (ci = 0; ci < (dj->grey ? 1 : 3); ci++) {
		jpeg_component_info *cp = &c->comp_info[ci];
		if (coef == NULL) {
			dj->dcb[ci] = c->dc_huff_tbl_ptrs[cp->dc_tbl_no]->bits;
			dj->dcv[ci] = c->dc_huff_tbl_ptrs[cp->dc_tbl_no]->huffval;
			dj->acb[ci] = c->ac_huff_tbl_ptrs[cp->ac_tbl_no]->bits;
			dj->acv[ci] = c->ac_huff_tbl_ptrs[cp->ac_tbl_no]->huffval;
		}
		dj->q[ci] = cp->quant_table->quantval;
	}
	dj->p = j->src.next_input_byte;
	dj->end = dj->p + j->src.bytes_in_buffer;
	dj->on = &j->dsp_on;
	dj->c = c;
	dj->coef = coef;
}

#ifdef PIC_CHECK_HEADERS
/* the tests' check (make testdsp): each JPEG's headers read both ways,
   libjpeg's and jh_read's, for the DSP; the same verdict and the same
   tables, or counted (pic.h) */
long pic_hdr_same, pic_hdr_lj_only, pic_hdr_differ;

static int tbl_same(const unsigned char *a, const unsigned char *av, const unsigned char *b, const unsigned char *bv)
{
	int l, n = 0;
	for (l = 1; l <= 16; l++) {
		if (a[l] != b[l])
			return 0;
		n += a[l];
	}
	return memcmp(av, bv, (size_t) n) == 0;
}

static void check_headers(LJ *j, const unsigned char *d, long n, PIC *p, int k)
{
	JH *h = calloc(1, sizeof *h);
	MEMF m;
	DSPJ a, b;
	int lj, mine, i, same = 1;
	if (h == NULL)
		return;
	m.d = d;
	m.left = n;
	h->fill = mem_fill;
	h->fu = &m;
	lj = dsp_takes(&j->ci, k);
	mine = jh_read(h) && jh_dsp(h, p->w, p->h, &b);
	if (lj && !mine && getenv("PIC_CHECK_VERBOSE"))
		fprintf(stderr, "verdict differs: libjpeg 1, ours 0: sof %x prec %d nc %d ns %d samp %d%d %d%d %d%d ids %d %d %d jfif %d "
			"adobe %d transform %d\n", h->sof, h->prec, h->nc, h->ns, h->hs[0], h->vs[0], h->hs[1], h->vs[1], h->hs[2],
			h->vs[2], h->id[0], h->id[1], h->id[2], h->jfif, h->adobe, h->transform);
	if (lj && !mine) {
		/* libjpeg's dsp_takes has the extended sequential ones (SOF1)
		   too; jh_read leaves them to the 68000 */
		if (!j->ci.progressive_mode && !j->ci.arith_code && h->sof != 0xC0)
			pic_hdr_lj_only++;
		else
			pic_hdr_differ++;
		free(h);
		return;
	}
	if (!lj || !mine) {
		if (lj != mine && getenv("PIC_CHECK_VERBOSE"))
			fprintf(stderr, "verdict differs: libjpeg %d, ours %d: sof %x prec %d nc %d ns %d samp %d%d %d%d %d%d ids %d %d %d "
				"jfif %d adobe %d transform %d cs %d\n", lj, mine, h->sof, h->prec, h->nc, h->ns, h->hs[0], h->vs[0],
				h->hs[1], h->vs[1], h->hs[2], h->vs[2], h->id[0], h->id[1], h->id[2], h->jfif, h->adobe, h->transform,
				(int) j->ci.jpeg_color_space);
		if (lj != mine)
			pic_hdr_differ++;
		else
			pic_hdr_same++;
		free(h);
		return;
	}
	dsp_from_lj(j, k, NULL, &a);
	same = a.grey == b.grey && a.k == b.k && a.hy == b.hy && a.vy == b.vy && a.nb == b.nb && a.ow == b.ow &&
	       a.oh == b.oh && a.mcols == b.mcols && a.mrows == b.mrows && a.ri == b.ri && a.cr_own == b.cr_own &&
	       a.direct == b.direct && memcmp(a.bci, b.bci, sizeof a.bci) == 0;
	for (i = 0; same && i < (a.grey ? 1 : 3); i++)
		same = tbl_same(a.dcb[i], a.dcv[i], b.dcb[i], b.dcv[i]) && tbl_same(a.acb[i], a.acv[i], b.acb[i], b.acv[i]) &&
		       memcmp(a.q[i], b.q[i], 64 * sizeof *a.q[i]) == 0;
	/* the scan starts at the same byte */
	same = same && (long) (a.p - d) == n - m.left - (long) (b.end - b.p);
	if (same)
		pic_hdr_same++;
	else {
		pic_hdr_differ++;
		if (getenv("PIC_CHECK_VERBOSE"))
			fprintf(stderr, "headers differ %dx%d: grey %d/%d k %d/%d hv %d%d/%d%d nb %d/%d o %ldx%ld/%ldx%ld m %ldx%ld/%ldx%ld "
				"ri %ld/%ld cr %d/%d direct %d/%d scan at %ld/%ld\n", p->w, p->h, a.grey, b.grey, a.k, b.k, a.hy,
				a.vy, b.hy, b.vy, a.nb, b.nb, a.ow, a.oh, b.ow, b.oh, a.mcols, a.mrows, b.mcols, b.mrows, a.ri, b.ri,
				a.cr_own, b.cr_own, a.direct, b.direct, (long) (a.p - d), n - m.left - (long) (b.end - b.p));
	}
	free(h);
}
#endif

static int decode_lj(const unsigned char *d, long n, PIC *p, SCALER *sc, int *why, int may)
{
	LJ *j;
	long y, x;
	int k, ok = 0, stopped = 0, dsp = may && dsp_usable(&stopped);
	if (stopped) {
		*why = PIC_STOPPED;
		return 0;
	}
	j = calloc(1, sizeof *j);
	if (j == NULL) {
		*why = PIC_MEMORY;
		return 0;
	}
	j->ci.err = lj_errors(&j->err.pub);
	if (__builtin_setjmp(j->err.jmp)) {
		/* libjpeg gave up: damaged, or out of memory */
		if (j->dsp_on)
			pic_dsp->end(0);
		*why = j->stopped ? PIC_STOPPED : j->err.pub.msg_code == JERR_OUT_OF_MEMORY ? PIC_MEMORY :
		       (j->err.pub.msg_code == JERR_BAD_PRECISION || j->err.pub.msg_code == JERR_NOT_COMPILED) ?
		       PIC_UNSUPPORTED : PIC_DAMAGED;
		goto done;
	}
	jpeg_create_decompress(&j->ci);
	j->prog.progress_monitor = lj_progress;
	j->ci.progress = &j->prog;
	j->src.init_source = src_init;
	j->src.fill_input_buffer = src_fill;
	j->src.skip_input_data = src_skip;
	j->src.resync_to_restart = jpeg_resync_to_restart;
	j->src.term_source = src_term;
	j->src.next_input_byte = d;
	j->src.bytes_in_buffer = (size_t) n;
	j->ci.src = &j->src;
	jpeg_read_header(&j->ci, TRUE);
	lj_progress((j_common_ptr) &j->ci);	/* (the headers read, before the decoder's setup: a turn, 55 ms of a stock Falcon in one piece to the DSP's first) */
	/* CMYK (Adobe's, inverted) is made RGB below; the rest by libjpeg */
	j->ci.out_color_space = j->ci.jpeg_color_space == JCS_CMYK || j->ci.jpeg_color_space == JCS_YCCK ?
				JCS_CMYK : JCS_RGB;
	/* n/8 of the size: the least n still as big as shown */
	for (k = 1; k < 8; k++)
		if (((long) j->ci.image_width * k + 7) / 8 >= p->w && ((long) j->ci.image_height * k + 7) / 8 >= p->h)
			break;
	j->ci.scale_num = (unsigned) k;
	j->ci.scale_denom = 8;
	/* the integer transform made of fewer multiplies (13% fewer
	   instructions for the whole picture on the 68030, a quality step
	   no one sees: 38.2 dB against the exact one's 39.2, both against a
	   decode in floating point, the 5-6-5 pixels' own loss included) */
	j->ci.dct_method = JDCT_IFAST;
	jpeg_calc_output_dimensions(&j->ci);
	if (j->ci.out_color_space == JCS_RGB && (long) j->ci.output_width == p->w &&
	    (long) j->ci.output_height == p->h) {
		/* at the size shown: libjpeg writes the 5-6-5 pixels into the
		   picture, as put() makes them (cut, not dithered) */
		j->ci.out_color_space = JCS_RGB565;
		j->ci.dither_mode = JDITHER_NONE;
	}
	p->how = PIC_JPEG;
	p->scale = k;
	if (dsp && dsp_takes_coef(&j->ci, k)) {
		/* progressive: libjpeg reads every scan into coefficients, the
		   DSP does the rest from them; if it can't be had, the whole
		   picture again on the 68030 (decode_jpeg) */
		jvirt_barray_ptr *coef = jpeg_read_coefficients(&j->ci);
		DSPJ dj;
		dsp_from_lj(j, k, coef, &dj);
		ok = decode_dsp(&dj, p, sc, why);
		if (ok < 0 && ok != -2 && dsp_testing == 0)
			dsp_state = -1;
		jpeg_abort_decompress(&j->ci);
		if (ok == -2)
			ok = -1;
		goto done;
	}
	jpeg_start_decompress(&j->ci);
#ifdef PIC_CHECK_HEADERS
	check_headers(j, d, n, p, k);
#endif
	if (dsp && dsp_takes(&j->ci, k)) {
		DSPJ dj;
		dsp_from_lj(j, k, NULL, &dj);
		ok = decode_dsp(&dj, p, sc, why);
		if (ok != -2) {
			/* -1: the DSP stopped answering; from now on the 68030
			   does them, this one again (decode_jpeg) */
			if (ok < 0 && dsp_testing == 0)
				dsp_state = -1;
			jpeg_abort_decompress(&j->ci);
			goto done;
		}
		ok = 0;			/* the DSP couldn't be had: the 68030 this time */
	}
	if (j->ci.out_color_space == JCS_RGB565) {
		for (y = 0; y < (long) j->ci.output_height; y++) {
			JSAMPROW r = (JSAMPROW) (p->px + y * p->w);
			if (pic_poll != NULL && (y & 15) == 15 && !pic_poll()) {
				*why = PIC_STOPPED;
				jpeg_abort_decompress(&j->ci);
				goto done;
			}
			jpeg_read_scanlines(&j->ci, &r, 1);
		}
		jpeg_finish_decompress(&j->ci);
		ok = 1;
		goto done;
	}
	j->row = malloc((size_t) j->ci.output_width * (size_t) j->ci.output_components);
	if (j->row == NULL || !sc_init(sc, p, j->ci.output_width, j->ci.output_height)) {
		*why = PIC_MEMORY;
		jpeg_abort_decompress(&j->ci);
		goto done;
	}
	for (y = 0; y < (long) j->ci.output_height; y++) {
		JSAMPROW r = j->row;
		jpeg_read_scanlines(&j->ci, &r, 1);
		if (j->ci.out_color_space == JCS_CMYK) {
			/* Adobe writes CMYK inverted: each component times K,
			   made R G B in place */
			const unsigned char *s = j->row;
			unsigned char *o = j->row;
			for (x = 0; x < (long) j->ci.output_width; x++, s += 4, o += 3) {
				unsigned k4 = s[3];
				o[0] = (unsigned char) (s[0] * k4 / 255);
				o[1] = (unsigned char) (s[1] * k4 / 255);
				o[2] = (unsigned char) (s[2] * k4 / 255);
			}
		}
		if (!sc_row_rgb(sc, j->row)) {
			*why = PIC_STOPPED;
			jpeg_abort_decompress(&j->ci);
			goto done;
		}
	}
	jpeg_finish_decompress(&j->ci);
	ok = 1;
done:
	jpeg_destroy_decompress(&j->ci);
	free(j->row);
	free(j);
	return ok;
}

static int decode_jpeg(const unsigned char *d, long n, PIC *p, SCALER *sc, int *why)
{
	int ok = decode_lj(d, n, p, sc, why, 1);
	if (ok < 0) {
		/* the DSP stopped answering, or couldn't be had for a
		   progressive one: again on the 68030 */
		sc_free(sc);
		memset(sc, 0, sizeof *sc);
		*why = PIC_OK;
		ok = decode_lj(d, n, p, sc, why, 0);
	}
	return ok;
}

/* libjpeg's builds take a JPEG whole (pic_decode) */
int pic_jpeg_rows(long (*fill)(void *u, unsigned char *buf, long n), void *fu, int w, int h,
		  void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha), void *ru, int *why)
{
	(void) fill; (void) fu; (void) w; (void) h; (void) row; (void) ru; (void) why;
	return -1;
}

#else

#ifndef PIC_TJPGD_DSP
const PIC_DSP *pic_dsp;			/* (no DSP for TJpgDec's builds without PIC_TJPGD_DSP) */
int pic_dsp_failed;
int pic_dsp_shrink = 1;
int pic_dsp_dither = 1;

const char *pic_dsp_state(void)
{
	return "68000";
}
#endif

#ifndef PIC_OVL_BUILD		/* (PIC.OVL's says DSP or 68030: below) */
const char *pic_dither_state(void)
{
	return "68000";
}
#endif

/* TJpgDec (third_party/tjpgd), for the family's programs on a 68000:
   small, and quick at 1/8 (no IDCT); the kinds it won't take from their
   blocks' averages (jpegdc.c) */

typedef struct {
	const unsigned char *p;
	long left;
	/* pic_jpeg_rows: the file from fill a piece at a time (p, left unused) */
	long (*fill)(void *u, unsigned char *buf, long n);
	void *fu;
	SCALER *sc;
	unsigned char *strip;		/* an MCU row of the unpacked picture, R G B */
	long sw;
	int rows;			/* in the strip */
	int stopped;
} JPG;

static size_t jin(JDEC *jd, uint8_t *buf, size_t n)
{
	JPG *j = jd->device;
	if (j->fill != NULL) {
		/* TJpgDec asks for 512 bytes at most; NULL: skip them */
		unsigned char skip[512];
		size_t got = 0;
		while (got < n) {
			long want = (long) (n - got), k;
			if (buf == NULL && want > (long) sizeof skip)
				want = (long) sizeof skip;
			k = j->fill(j->fu, buf != NULL ? buf + got : skip, want);
			if (k <= 0)
				break;
			got += (size_t) k;
		}
		return got;
	}
	if ((long) n > j->left)
		n = (size_t) j->left;
	if (buf != NULL)
		memcpy(buf, j->p, n);
	j->p += n;
	j->left -= (long) n;
	return n;
}

static int jout(JDEC *jd, void *bitmap, JRECT *r)
{
	JPG *j = jd->device;
	const unsigned char *px = bitmap;
	long y, w = r->right - r->left + 1;
	for (y = 0; y <= r->bottom - r->top; y++, px += w * 3)
		memcpy(j->strip + (mul16((unsigned short) y, (unsigned short) j->sw) + r->left) * 3, px, (size_t) w * 3);
	j->rows = r->bottom - r->top + 1;
	if (r->right + 1 < j->sw) {
		/* a turn after each block inside a row too: a 560-wide row of
		   16 x 16 blocks took 945 ms on a stock Falcon's 68030 (the DSP
		   held by another program) */
		if (pic_poll != NULL && !pic_poll()) {
			j->stopped = 1;
			return 0;
		}
	} else {
		/* the row of blocks is whole */
		for (y = 0; y < j->rows; y++)
			if (!sc_row_rgb(j->sc, j->strip + mul16((unsigned short) y, (unsigned short) j->sw) * 3)) {
				j->stopped = 1;
				return 0;
			}
	}
	return 1;
}

/* the unpacked size at a scale, as TJpgDec makes it (each block row and
   column rounded down) */
static long scaled(long size, int mcu, int scale)
{
	long whole = size / mcu;
	return whole * (mcu >> scale) + ((size - whole * mcu) >> scale);
}

/* jpegdc's polls, through pic_poll: whether it stopped */
static int jdc_stopped;
static int jdc_pic_poll(void)
{
	if (pic_poll != NULL && !pic_poll()) {
		jdc_stopped = 1;
		return 0;
	}
	return 1;
}

#define POOL 11512L			/* TJpgDec's workspace with its Huffman tables, and the
					   folding multipliers of 1/2 and 1/4 (4 x 128 bytes at most) */

static int decode_jpeg(const unsigned char *d, long n, PIC *p, SCALER *sc, int *why)
{
	JDEC jd;
	JPG j;
	void *pool;
	int scale = 0, rc;
	long sw, sh;
#ifdef PIC_TJPGD_DSP
	if (pic_dsp != NULL && dsp_testing != 2) {
		/* on the DSP when it takes the picture (the file is in memory:
		   anything else from its start, by TJpgDec) */
		JH *h = calloc(1, sizeof *h);
		MEMF m;
		int ok;
		if (h == NULL) {
			*why = PIC_MEMORY;
			return 0;
		}
		m.d = d;
		m.left = n;
		h->fill = mem_fill;
		h->fu = &m;
		ok = jpeg_on_dsp(h, p, sc, p->w, p->h, NULL, NULL, why);
		free(h);
		if (ok >= 0)
			return ok;
		sc_free(sc);
		memset(sc, 0, sizeof *sc);
		*why = PIC_OK;
	}
#endif
	pool = malloc(POOL);
	memset(&j, 0, sizeof j);
	j.p = d;
	j.left = n;
	if (pool == NULL) {
		*why = PIC_MEMORY;
		return 0;
	}
	rc = jd_prepare(&jd, jin, pool, (size_t) POOL, &j);
	if (rc == JDR_OK) {
		/* as small as it can be unpacked and still be as big as shown */
		while (scale < 3 && (jd.width >> (scale + 1)) >= p->w && (jd.height >> (scale + 1)) >= p->h)
			scale++;
		sw = scaled(jd.width, jd.msx * 8, scale);
		sh = scaled(jd.height, jd.msy * 8, scale);
		j.sw = sw;
		j.strip = malloc((size_t) sw * 16 * 3);
		if (j.strip == NULL || !sc_init(sc, p, sw, sh)) {
			free(j.strip);
			free(pool);
			*why = PIC_MEMORY;
			return 0;
		}
		j.sc = sc;
		p->how = PIC_JPEG;
		p->scale = scale;
		rc = jd_decomp(&jd, jout, (uint8_t) scale);
		free(j.strip);
		free(pool);
		if (rc == JDR_OK || (rc == JDR_INP && sc->y > 0)) {
			/* a picture cut short: the rest stays clear */
			unsigned char *row = sc->y < sh ? calloc((size_t) sw, 4) : NULL;
			if (row != NULL) {
				while (sc->y < sh)
					if (!sc_row(sc, row))
						break;
				free(row);
			}
			return 1;
		}
		if (j.stopped) {
			*why = PIC_STOPPED;
			return 0;
		}
		sc_free(sc);
		memset(sc, 0, sizeof *sc);
		/* damaged as TJpgDec sees it: the averages may still be read */
	} else {
		free(pool);
	}
	{
		/* progressive, SOF1, other samplings, CMYK: each 8x8 block's
		   average, an eighth of the size */
		int jw, jh, jwhy;
		int (*was)(void) = jdc_poll;
		long bw, bh, bx, by;
		unsigned char *row;
		JDC *c = jdc_open(d, n, &jw, &jh, &jwhy);
		if (c == NULL) {
			*why = jwhy == JW_MEMORY ? PIC_MEMORY : jwhy == JW_UNSUPPORTED ? PIC_UNSUPPORTED : PIC_DAMAGED;
			return 0;
		}
		jdc_stopped = 0;
		jdc_poll = jdc_pic_poll;
		if (!jdc_read(c)) {
			jdc_poll = was;
			jwhy = jdc_why(c);
			jdc_free(c);
			*why = jdc_stopped ? PIC_STOPPED : jwhy == JW_MEMORY ? PIC_MEMORY :
			       jwhy == JW_UNSUPPORTED ? PIC_UNSUPPORTED : PIC_DAMAGED;
			return 0;
		}
		jdc_poll = was;
		bw = (jw + 7) / 8;
		bh = (jh + 7) / 8;
		row = malloc((size_t) bw * 3);
		if (row == NULL || !sc_init(sc, p, bw, bh)) {
			free(row);
			jdc_free(c);
			*why = PIC_MEMORY;
			return 0;
		}
		p->how = PIC_JPEG_AVG;
		p->scale = 3;
		for (by = 0; by < bh; by++) {
			for (bx = 0; bx < bw; bx++) {
				int r, g, b;
				jdc_rgb(c, (int) bx, (int) by, &r, &g, &b);
				row[bx * 3] = (unsigned char) r;
				row[bx * 3 + 1] = (unsigned char) g;
				row[bx * 3 + 2] = (unsigned char) b;
			}
			if (!sc_row_rgb(sc, row)) {
				free(row);
				jdc_free(c);
				*why = PIC_STOPPED;
				return 0;
			}
		}
		free(row);
		jdc_free(c);
		return 1;
	}
}

int pic_jpeg_rows(long (*fill)(void *u, unsigned char *buf, long n), void *fu, int w, int h,
		  void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha), void *ru, int *why)
{
	JDEC jd;
	JPG j;
	SCALER sc;
	PIC p;
	void *pool;
	int scale = 0, rc, ok = 0;
	long sw, sh;
#ifdef PIC_TJPGD_DSP
	JH *jh = NULL;
	REPLAY rp;
#endif
	if (w <= 0 || h <= 0 || w > 0x7fff || h > 0x7fff) {
		*why = PIC_TOO_BIG;
		return 0;
	}
	memset(&j, 0, sizeof j);
	memset(&sc, 0, sizeof sc);
	memset(&p, 0, sizeof p);
	j.fill = fill;
	j.fu = fu;
#ifdef PIC_TJPGD_DSP
	if (pic_dsp != NULL && dsp_testing != 2 && (jh = calloc(1, sizeof *jh)) != NULL) {
		/* on the DSP when it takes the picture; else TJpgDec, the headers
		   read given again */
		jh->fill = fill;
		jh->fu = fu;
		p.w = w;
		p.h = h;
		p.px = malloc((size_t) w * 2);
		p.alpha = malloc((size_t) w);
		rc = p.px != NULL && p.alpha != NULL ? jpeg_on_dsp(jh, &p, &sc, w, h, row, ru, why) : -3;
		sc_free(&sc);
		memset(&sc, 0, sizeof sc);
		free(p.px);
		free(p.alpha);
		memset(&p, 0, sizeof p);
		if (rc >= 0 || rc == -2) {
			free(jh);
			return rc >= 0 ? rc : -1;	/* -2: the stream read, pic_decode whole */
		}
		if (rc == -3) {
			free(jh);
			*why = PIC_MEMORY;
			return 0;
		}
		*why = PIC_OK;
		if (jh->nrep > 0 || jh->n > 0) {
			memset(&rp, 0, sizeof rp);
			rp.j = jh;
			j.fill = replay_fill;
			j.fu = &rp;
		}
	}
#endif
	pool = malloc(POOL);
	if (pool == NULL) {
		*why = PIC_MEMORY;
		goto done;
	}
	rc = jd_prepare(&jd, jin, pool, (size_t) POOL, &j);
	if (rc != JDR_OK) {
		if (rc == JDR_FMT3)
			ok = -1;		/* progressive, CMYK...: pic_decode, from the averages */
		else
			*why = rc == JDR_MEM1 ? PIC_MEMORY : PIC_DAMAGED;
		goto done;
	}
	/* as small as it can be unpacked and still be as big as shown */
	while (scale < 3 && (jd.width >> (scale + 1)) >= w && (jd.height >> (scale + 1)) >= h)
		scale++;
	sw = scaled(jd.width, jd.msx * 8, scale);
	sh = scaled(jd.height, jd.msy * 8, scale);
	p.w = w;
	p.h = h;
	p.px = malloc((size_t) w * 2);
	p.alpha = malloc((size_t) w);
	j.sw = sw;
	j.strip = malloc((size_t) sw * 16 * 3);
	if (p.px == NULL || p.alpha == NULL || j.strip == NULL || !sc_init(&sc, &p, sw, sh)) {
		*why = PIC_MEMORY;
		goto done;
	}
	sc.row = row;
	sc.ru = ru;
	j.sc = &sc;
	rc = jd_decomp(&jd, jout, (uint8_t) scale);
	if (rc == JDR_OK || (rc == JDR_INP && sc.y > 0)) {
		/* a picture cut short: the last row made stands, the rest clear */
		if (sc.down_y && sc.y < sc.sh && sc.dy >= 0)
			flush(&sc, sc.dy);
		memset(p.px, 0, (size_t) w * 2);
		memset(p.alpha, 0, (size_t) w);
		while (sc.next < h) {
			row(ru, sc.next, p.px, p.alpha);
			sc.next++;
		}
		ok = 1;
	} else
		*why = j.stopped ? PIC_STOPPED : PIC_DAMAGED;
done:
	sc_free(&sc);
	free(j.strip);
	free(p.px);
	free(p.alpha);
	free(pool);
#ifdef PIC_TJPGD_DSP
	free(jh);
#endif
	return ok;
}

#endif

/* ---------------------------------------------------------------- PNG */
#ifndef PIC_NO_PNG

static int png_row(void *ud, long y, const unsigned char *rgba)
{
	(void) y;
	return sc_row(ud, rgba);
}

static int png_row_rgb(void *ud, long y, const unsigned char *rgb)
{
	(void) y;
	return sc_row_rgb(ud, rgb);
}

#if defined(PIC_LIBJPEG) || defined(PIC_OVL_BUILD) || defined(PIC_TJPGD_DSP)
#define DPNG_ON
/* dsp/png.a56: an 8-bit R G B PNG's rows unfiltered and scaled on the
   DSP, the 68030 only inflating them (on a stock Falcon a 1200 x 900
   drawing shown at 582 x 437 took 7.9 s to unfilter, 4.1 to sum and 2.0
   to make the rows shown: 14 s of its 34). The same pixels to the bit:
   the scaler's 16-bit sums (sc_16) and flush_in's rounding; the first
   PNG checks it on a known picture against the 68030 (dp_check) */
#define DP_LOADX   1
#define DP_LOADY   4
#define DP_ROWS    10
#define DP_KR      0x0b10		/* X: 258 divisors */
#define DP_T       0x1a00		/* Y: the columns' map */
#define DP_CW      0x2200		/* Y: each column shown's divisor's place */
#define DP_TR      0x2600		/* Y: the 5-6-5 tables, 3 x 256 */
#define DP_KT2     0x0a00
#define DP_S       0x3000
#define DP_SWMAX   2047
#define DP_DWMAX   1024
typedef struct {
	SCALER *s;
	long dy0, dy1;			/* the last row's reply: rows shown dy0 to before dy1 (none: dy1 <= dy0) */
	int on;
	int failed;			/* the DSP stopped answering */
} DPNG;

/* (at the file's end: a new function goes last in common, 17 Nov 2026) */
static int png_row_d(void *ud, long y, const unsigned char *rgba);
static int png_row_rgb_d(void *ud, long y, const unsigned char *rgb);
static int png_raw(void *ud, long y, const unsigned char *fr);
static int dp_end(DPNG *dp, int r);
#endif

static int decode_png(const unsigned char *d, long n, PIC *p, SCALER *sc, long max_px, int *why)
{
	long w, h;
	int r;
	if (!png_size(d, n, &w, &h) || w <= 0 || h <= 0) {
		*why = PIC_DAMAGED;
		return 0;
	}
	if (!sc_init(sc, p, w, h)) {
		*why = PIC_MEMORY;
		return 0;
	}
	p->how = PIC_PNG;
#ifdef DPNG_ON
	{
		DPNG dp;
		memset(&dp, 0, sizeof dp);
		dp.s = sc;
		r = png_decode_raw(d, n, max_px, png_row_d, png_row_rgb_d, png_raw, &dp);
		if (dp.on && !dp_end(&dp, r) && (r == PNG_OK || dp.failed))
			r = PNG_MORE;
		if (r == PNG_MORE) {
			/* cut short, or the DSP stopped answering: again, the
			   68030's way */
			sc_free(sc);
			memset(p->px, 0, (size_t) p->w * p->h * 2);
			memset(p->alpha, 0, (size_t) p->w * p->h);
			if (!sc_init(sc, p, w, h)) {
				*why = PIC_MEMORY;
				return 0;
			}
			r = png_decode_rgb(d, n, max_px, png_row, png_row_rgb, sc);
		}
	}
#else
	r = png_decode_rgb(d, n, max_px, png_row, png_row_rgb, sc);
#endif
	switch (r) {
	case PNG_OK: return 1;
	case PNG_MEMORY: *why = PIC_MEMORY; break;
	case PNG_TOO_BIG: *why = PIC_TOO_BIG; break;
	case PNG_STOPPED: *why = PIC_STOPPED; break;
	case PNG_UNSUPPORTED: *why = PIC_UNSUPPORTED; break;
	default: *why = PIC_DAMAGED;
	}
	return 0;
}

#endif /* PIC_NO_PNG */

/* ---------------------------------------------------------------- GIF */
#ifndef PIC_NO_GIF

typedef struct {
	long w, h;
	unsigned char px[1];		/* w * h * 4 */
} GBMP;

/* the most pixels a GIF's canvas may have (pic_decode's max_px): libnsgif
   makes it as big as its frames say, which a damaged file can make far
   bigger than its header (and w * h * 4 would wrap a 32-bit size_t: a
   small block, overrun; found by tests/pic's fuzzing) */
static long gb_max;
static int gb_big;		/* a canvas was refused for it */

static nsgif_bitmap_t *gb_create(int w, int h)
{
	GBMP *b;
	if (w <= 0 || h <= 0 || w > gb_max / h) {
		gb_big = 1;
		return NULL;
	}
	b = calloc(1, sizeof *b + (size_t) w * (size_t) h * 4);
	if (b != NULL) {
		b->w = w;
		b->h = h;
	}
	return b;
}

static void gb_destroy(nsgif_bitmap_t *b)
{
	free(b);
}

static uint8_t *gb_buffer(nsgif_bitmap_t *b)
{
	/* nsgif wants it on a 4-byte boundary: px follows two longs */
	return ((GBMP *) b)->px;
}

static int gif_own(const unsigned char *d, long n, PIC *p, SCALER *sc, long max_px, int *why);

static int decode_gif(const unsigned char *d, long n, PIC *p, SCALER *sc, long max_px, int *why)
{
	static const nsgif_bitmap_cb_vt vt = { gb_create, gb_destroy, gb_buffer, NULL, NULL, NULL, NULL };
	nsgif_t *g;
	nsgif_bitmap_t *bmp;
	const nsgif_info_t *info;
	nsgif_error e;
	long y;
	int r = gif_own(d, n, p, sc, max_px, why);
	if (r != 0)
		return r > 0;
	gb_max = max_px;
	gb_big = 0;
	if (nsgif_create(&vt, NSGIF_BITMAP_FMT_R8G8B8A8, &g) != NSGIF_OK) {
		*why = PIC_MEMORY;
		return 0;
	}
	e = nsgif_data_scan(g, (size_t) n, d);
	nsgif_data_complete(g);
	info = nsgif_get_info(g);
	if (info == NULL || info->frame_count == 0) {
		nsgif_destroy(g);
		*why = gb_big ? PIC_TOO_BIG : e == NSGIF_ERR_OOM ? PIC_MEMORY : PIC_DAMAGED;
		return 0;
	}
	e = nsgif_frame_decode(g, 0, &bmp);
	if (e != NSGIF_OK || bmp == NULL) {
		nsgif_destroy(g);
		*why = gb_big ? PIC_TOO_BIG : e == NSGIF_ERR_OOM ? PIC_MEMORY : PIC_DAMAGED;
		return 0;
	}
	if (!sc_init(sc, p, ((GBMP *) bmp)->w, ((GBMP *) bmp)->h)) {
		nsgif_destroy(g);
		*why = PIC_MEMORY;
		return 0;
	}
	p->how = PIC_GIF;
	for (y = 0; y < ((GBMP *) bmp)->h; y++)
		if (!sc_row(sc, ((GBMP *) bmp)->px + y * ((GBMP *) bmp)->w * 4)) {
			nsgif_destroy(g);
			*why = PIC_STOPPED;
			return 0;
		}
	nsgif_destroy(g);
	return 1;
}
#endif /* PIC_NO_GIF */

/* ---------------------------------------------------------------- WebP */

#ifdef PIC_LIBWEBP

/* a lossy picture's rows, as libwebp makes them (its VP8Io: a band at a
   time, each row its Y and the U and V of its pair of rows, and its
   alpha), each to the scaler as it comes: nothing of the picture is kept
   but the bands libwebp keeps for its filters, and its alpha */
typedef struct {
	SCALER *sc;
	unsigned char *row;		/* a row's R G B, or R G B A */
	int stopped;
} WPIO;

static int wp_put(const VP8Io *io)
{
	WPIO *c = (WPIO *) io->opaque;
	const uint8_t *y = io->y, *u = io->u, *v = io->v, *a = io->a;
	unsigned char *r = c->row;
	int j, x, w = io->mb_w, ok;
	for (j = 0; j < io->mb_h; j++) {
		/* (its chroma at half size, each value for two pixels across:
		   libwebp's simple sampler, as libjpeg's for a JPEG) */
		WebPSamplers[MODE_RGB](y, u, v, r, w);
		if (a != NULL) {
			/* R G B made R G B A where it is, from the end */
			for (x = w - 1; x >= 0; x--) {
				r[4 * x + 3] = a[x];
				r[4 * x + 2] = r[3 * x + 2];
				r[4 * x + 1] = r[3 * x + 1];
				r[4 * x] = r[3 * x];
			}
			ok = sc_row(c->sc, r);
			a += io->width;
		} else {
			ok = sc_row_rgb(c->sc, r);
		}
		if (!ok) {
			c->stopped = 1;
			return 0;
		}
		y += io->y_stride;
		if (j & 1) {
			u += io->uv_stride;
			v += io->uv_stride;
		}
	}
	return 1;
}

static int webp_why(VP8StatusCode s)
{
	return s == VP8_STATUS_OUT_OF_MEMORY ? PIC_MEMORY :
	       s == VP8_STATUS_UNSUPPORTED_FEATURE ? PIC_UNSUPPORTED : PIC_DAMAGED;
}

/* a lossless picture: libwebp's decoder keeps it whole as it goes (a
   pixel can repeat any before it), 4 bytes a pixel, and gives it whole,
   R G B A, 4 more; then its rows to the scaler */
static int webp_whole(const unsigned char *d, long n, SCALER *sc, int *why)
{
	WebPDecoderConfig cf;
	VP8StatusCode st;
	long y;
	if (!WebPInitDecoderConfig(&cf)) {
		*why = PIC_DAMAGED;
		return 0;
	}
	cf.output.colorspace = MODE_RGBA;
	st = WebPDecode(d, (size_t) n, &cf);
	if (st != VP8_STATUS_OK) {
		*why = webp_why(st);
		return 0;
	}
	for (y = 0; y < cf.output.height; y++)
		if (!sc_row(sc, cf.output.u.RGBA.rgba + y * cf.output.u.RGBA.stride)) {
			WebPFreeDecBuffer(&cf.output);
			*why = PIC_STOPPED;
			return 0;
		}
	WebPFreeDecBuffer(&cf.output);
	return 1;
}

static int decode_webp(const unsigned char *d, long n, PIC *p, SCALER *sc, int *why)
{
	WebPBitstreamFeatures f;
	WebPHeaderStructure hd;
	VP8StatusCode st;
	VP8Decoder *dec;
	VP8Io io;
	WPIO c;
	int ok;
	st = WebPGetFeatures(d, (size_t) n, &f);
	if (st != VP8_STATUS_OK || f.width <= 0 || f.height <= 0) {
		*why = st == VP8_STATUS_OK ? PIC_DAMAGED : webp_why(st);
		return 0;
	}
	if (f.has_animation) {
		*why = PIC_UNSUPPORTED;	/* (its first frame: not yet) */
		return 0;
	}
	if (!sc_init(sc, p, f.width, f.height)) {
		*why = PIC_MEMORY;
		return 0;
	}
	p->how = PIC_WEBP;
	memset(&hd, 0, sizeof hd);
	hd.data = d;
	hd.data_size = (size_t) n;
	hd.have_all_data = 1;
	st = WebPParseHeaders(&hd);
	if (st != VP8_STATUS_OK) {
		*why = webp_why(st);
		return 0;
	}
	if (hd.is_lossless)
		return webp_whole(d, n, sc, why);
	memset(&c, 0, sizeof c);
	c.sc = sc;
	c.row = malloc((size_t) f.width * 4);
	dec = VP8New();
	if (c.row == NULL || dec == NULL || !VP8InitIo(&io)) {
		free(c.row);
		VP8Delete(dec);
		*why = PIC_MEMORY;
		return 0;
	}
	io.data = hd.data + hd.offset;
	io.data_size = hd.data_size - hd.offset;
	io.opaque = &c;
	io.put = wp_put;
	dec->alpha_data = hd.alpha_data;
	dec->alpha_data_size = hd.alpha_data_size;
	WebPInitSamplers();
	ok = VP8GetHeaders(dec, &io) && VP8Decode(dec, &io);
	if (!ok)
		*why = c.stopped ? PIC_STOPPED : webp_why(dec->status);
	VP8Delete(dec);
	free(c.row);
	return ok;
}

#endif

/* ---------------------------------------------------------------- decoding */

void pic_free(PIC *p)
{
	if (p == NULL)
		return;
	free(p->px);
	free(p->alpha);
	free(p);
}

PIC *pic_decode(const unsigned char *d, long n, int w, int h, long max_px, int *why)
{
	PIC *p;
	SCALER sc;
	long sw, sh;
	int kind = pic_kind(d, n), ok = 0, dummy;
	if (why == NULL)
		why = &dummy;
	*why = PIC_OK;
	if (kind != PIC_JPEG
#ifndef PIC_NO_PNG
	    && kind != PIC_PNG
#endif
#ifndef PIC_NO_GIF
	    && kind != PIC_GIF
#endif
#ifdef PIC_LIBWEBP
	    && kind != PIC_WEBP
#endif
	    ) {
		*why = PIC_UNSUPPORTED;
		return NULL;
	}
	if (!pic_size(d, n, &sw, &sh)) {
		*why = PIC_DAMAGED;
		return NULL;
	}
	if (sw > max_px / sh) {
		*why = PIC_TOO_BIG;
		return NULL;
	}
	if (w <= 0 || h <= 0) {
		w = (int) sw;
		h = (int) sh;
	}
	if (w > 0x7fff || h > 0x7fff || (long) w * h > max_px) {
		*why = PIC_TOO_BIG;
		return NULL;
	}
	p = calloc(1, sizeof *p);
	if (p == NULL) {
		*why = PIC_MEMORY;
		return NULL;
	}
	p->w = w;
	p->h = h;
	p->px = malloc((size_t) w * h * 2);
	/* a JPEG is solid: no alpha (its rows' writes skip a NULL one), w * h
	   bytes less while it is made (a 560 x 420 photo's 235 KB) */
	p->alpha = kind == PIC_JPEG ? NULL : malloc((size_t) w * h);
	memset(&sc, 0, sizeof sc);
	if (p->px == NULL || (p->alpha == NULL && kind != PIC_JPEG)) {
		*why = PIC_MEMORY;
	} else {
		/* a JPEG's decode writes every row (libjpeg's grey past the
		   end of one cut short, TJpgDec's clear rows; the DSP's), its
		   pixels solid: nothing to clear first (a 480 x 320 photo's 460
		   KB were 4% of its time on a Falcon with libjpeg; with TJpgDec
		   and the DSP, a 572 x 429 one's first turn 105 ms of Hatari's
		   Falcon, 10 without it: tests/pic/hatari --tjdsp). What one
		   stopped part way didn't reach is cleared after it */
		if (kind != PIC_JPEG) {
			memset(p->alpha, 0, (size_t) w * h);
			memset(p->px, 0, (size_t) w * h * 2);
		}
		switch (kind) {
		case PIC_JPEG: ok = decode_jpeg(d, n, p, &sc, why); break;
#ifndef PIC_NO_PNG
		case PIC_PNG: ok = decode_png(d, n, p, &sc, max_px, why); break;
#endif
#ifdef PIC_LIBWEBP
		case PIC_WEBP: ok = decode_webp(d, n, p, &sc, why); break;
#endif
#ifndef PIC_NO_GIF
		default: ok = decode_gif(d, n, p, &sc, max_px, why); break;
#else
		default: *why = PIC_UNSUPPORTED; break;
#endif
		}
	}
	if (ok && sc.down_y && sc.y < sc.sh && sc.dy >= 0) {
		/* fewer rows came than the header said: the last one made */
		flush(&sc, sc.dy);
	}
#ifndef PIC_LIBJPEG
	if (ok && kind == PIC_JPEG && sc.made < h) {
		/* the rows a JPEG's decode didn't reach (TJpgDec's clear rows
		   after one cut short, stopped by a turn), clear as they were
		   before it skipped the memset (libjpeg's builds give every
		   row: its own writes aren't counted in sc.made) */
		memset(p->px + sc.made * w, 0, (size_t) (h - sc.made) * w * 2);
		if (p->alpha != NULL)
			memset(p->alpha + sc.made * w, 0, (size_t) (h - sc.made) * w);
	}
#endif
	if (ok && !sc.any_alpha) {
		free(p->alpha);
		p->alpha = NULL;
	}
	sc_free(&sc);
	if (!ok) {
		pic_free(p);
		return NULL;
	}
	return p;
}

/* ---------------------------------------------------------------- the screen's colours */

void pic_pal_init(PIC_PAL *pal, int n, const unsigned char rgb[][3])
{
	int i, j;
	pal->n = n < 2 ? 2 : n > 256 ? 256 : n;
	memcpy(pal->rgb, rgb, (size_t) pal->n * 3);
	if (pal->n <= 4)
		pic_pal_free(pal);
	else if (pal->near == NULL)
		pal->near = calloc(32 * 32 * 32, 1);
	else
		memset(pal->near, 0, 32 * 32 * 32);
	/* the pens by their red, for nearest_far */
	for (i = 0; i < pal->n; i++) {
		for (j = i; j > 0 && pal->rgb[pal->order[j - 1]][0] > pal->rgb[i][0]; j--)
			pal->order[j] = pal->order[j - 1];
		pal->order[j] = (unsigned char) i;
	}
}


void pic_pal_soft(PIC_PAL *pal, int sixteenths)
{
	pal->soft = (unsigned char) (sixteenths <= 0 || sixteenths >= 16 ? 0 : sixteenths);
}

void pic_pal_free(PIC_PAL *pal)
{
	free(pal->near);
	pal->near = NULL;
}

/* a colour (each component -128..383) to its index in near[] */
#define NEAR_AT(r, g, b) ((((r) + 128) >> 4) * 1024 + (((g) + 128) >> 4) * 32 + (((b) + 128) >> 4))

/* a square: each side at most 640 apart, so a 16 x 16 multiply (a
   68000's muls.w; a long one was a call to GCC's 32-bit routine) */
#define SQ(v) ((long) (short) (v) * (short) (v))

static int nearest_far(PIC_PAL *pal, int r, int g, int b)
{
	int k = NEAR_AT(r, g, b), lo, hi, best = 0;
	long bd = 0x7fffffffL;
	if (pal->near != NULL && pal->near[k])
		return pal->near[k] - 1;
	/* the step's middle */
	r = (r & ~15) + 8;
	g = (g & ~15) + 8;
	b = (b & ~15) + 8;
	/* outwards from the pens of about this red (they are sorted by it),
	   until red alone puts a pen farther than the best: a few pens of
	   256 instead of all (the 256-colour modes spent most of a picture's
	   time here) */
	lo = 0;
	hi = pal->n;
	while (lo < hi) {
		int mid = (lo + hi) >> 1;
		if (pal->rgb[pal->order[mid]][0] < r)
			lo = mid + 1;
		else
			hi = mid;
	}
	hi = lo;
	lo = lo - 1;
	while (lo >= 0 || hi < pal->n) {
		int i, side, dr;
		long dd;
		if (hi < pal->n && (lo < 0 || pal->rgb[pal->order[hi]][0] - r <= r - pal->rgb[pal->order[lo]][0]))
			i = pal->order[hi++], side = 1;
		else
			i = pal->order[lo--], side = 0;
		dr = r - pal->rgb[i][0];
		if (3 * SQ(dr) >= bd) {
			/* every pen past this one on its side is farther still */
			if (side)
				hi = pal->n;
			else
				lo = -1;
			continue;
		}
		dd = 3 * SQ(dr) + 4 * SQ(g - pal->rgb[i][1]) + 2 * SQ(b - pal->rgb[i][2]);
		if (dd < bd) {
			bd = dd;
			best = i;
		}
	}
	if (pal->near != NULL)
		pal->near[k] = (unsigned char) (best + 1);
	return best;
}

int pic_pal_nearest(PIC_PAL *pal, int r, int g, int b)
{
	return nearest_far(pal, r, g, b);
}

/* ---------------------------------------------------------------- the dither, a row at a time */

/* Floyd-Steinberg needs only this row's errors and the next's: the dither
   goes a row at a time (pic_dither_row), so a picture needn't be whole
   in memory to be dithered (EPDF's scans on a 1 MB ST, 31 Oct 2026);
   pic_dither is the same done over a whole picture, the same pens */
#define FEW_KNOWN (32768 / 8)			/* a bit a cell: its pen is known */
#define FEW_BYTES (FEW_KNOWN + 32768 / 4)	/* then 2 bits a cell, its pen */
/* the share of a pixel's error passed on, in sixteenths (16: all). PIC.OVL
   reads its own (pic_ovl_soft, set through its table): a program's older
   PIC_PAL hasn't the field */
#ifdef PIC_OVL_BUILD
int pic_ovl_soft = 16;
#define SOFT_OF(pal) pic_ovl_soft
#else
#define SOFT_OF(pal) ((pal)->soft ? (pal)->soft : 16)
#endif

struct pic_dither_rows {
	PIC_PAL *pal;
	short soft;			/* SOFT_OF(pal) when opened; below 16, the soft rows'
					   errors are longs, in 256ths (rows as long *) */
	long w, y;			/* the row's width; rows done (serpentine: odd ones run back) */
	short *rows, *cur, *nxt;	/* this row's errors and the next's; NULL: each pixel's nearest pen */
	unsigned char *few;		/* 3 or 4 pens (no near[]): nearest_far's answers, 2 bits a
					   cell, after a bit a cell saying it's known (12 KB, after the rows) */
	int two;			/* two pens: on the brightness alone */
	short lr[32], lg[64], lb[32], y0, y1, mid;
	int light;
};

/* two pens (a monochrome screen): Floyd-Steinberg on the brightness alone,
   from tables, in 16-bit arithmetic. The three colours' dither took 250 us
   a pixel on an 8 MHz ST (5.7 s for a 192 x 128 photo); brightness is all
   two pens can show */
static void dither_init(PIC_DITHER *dt, long w, PIC_PAL *pal)
{
	size_t el;			/* an error's bytes: a short, or a soft dither's long */
	memset(dt, 0, sizeof(*dt));
	dt->pal = pal;
	dt->w = w;
	dt->two = pal->n == 2;
	dt->soft = (short) SOFT_OF(pal);
	el = dt->soft < 16 ? sizeof(long) : sizeof(short);
	if (dt->two) {
		short i;
		/* each pen's brightness (0.299, 0.587, 0.114 in 256ths), and each
		   5-6-5 component's share of a pixel's */
		dt->y0 = (short) ((77 * pal->rgb[0][0] + 150 * pal->rgb[0][1] + 29 * pal->rgb[0][2]) >> 8);
		dt->y1 = (short) ((77 * pal->rgb[1][0] + 150 * pal->rgb[1][1] + 29 * pal->rgb[1][2]) >> 8);
		dt->light = dt->y0 >= dt->y1 ? 0 : 1;
		if (dt->light) {
			short t = dt->y0;
			dt->y0 = dt->y1;
			dt->y1 = t;
		}
		dt->mid = (short) ((dt->y0 + dt->y1) >> 1);	/* y0 the light pen's, y1 the dark one's */
		for (i = 0; i < 32; i++) {
			int c = (i << 3) | (i >> 2);
			dt->lr[i] = (short) ((77 * c) >> 8);
			dt->lb[i] = (short) ((29 * c) >> 8);
		}
		for (i = 0; i < 64; i++)
			dt->lg[i] = (short) ((150 * ((i << 2) | (i >> 4))) >> 8);
		dt->rows = calloc((size_t) (w + 2) * 2, el);
		if (dt->rows != NULL) {
			dt->cur = dt->rows + 1;
			dt->nxt = dt->rows + w + 3;
			if (dt->soft < 16) {
				dt->cur = (short *) ((long *) dt->rows + 1);
				dt->nxt = (short *) ((long *) dt->rows + w + 3);
			}
		}
	} else {
		/* (3 or 4 pens have no near[]: a table of their own, 12 KB, in
		   the rows' block; ST medium's 4 pens searched every pixel, a
		   grey page 56 s on a stock Falcon. More pens without near[], its
		   32 KB refused: each searched, as before) */
		size_t few = pal->near == NULL && pal->n <= 4 ? FEW_BYTES : 0;
		dt->rows = calloc((size_t) (w + 2) * 6 * el + few, 1);
		if (dt->rows != NULL) {
			dt->cur = dt->rows;
			dt->nxt = (short *) ((char *) dt->rows + (w + 2) * 3 * el);
			if (few)
				dt->few = (unsigned char *) dt->rows + (w + 2) * 6 * el;
		}
	}
}

static void row_two(PIC_DITHER *dt, const unsigned short *px, const unsigned char *al, unsigned char *out)
{
	long w = dt->w, n;
	const short *lr = dt->lr, *lg = dt->lg, *lb = dt->lb;
	short y0 = dt->y0, y1 = dt->y1, mid = dt->mid;
	int light = dt->light;
	unsigned char *o = out;
	short e = 0, *c, *d;	/* e: 7/16 of the last pixel's error, in 16ths */
	if (dt->rows == NULL) {
		for (n = 0; n < w; n++) {
			unsigned v = px[n];
			out[n] = (unsigned char) (lr[v >> 11] + lg[(v >> 5) & 63] + lb[v & 31] >= mid ? light : !light);
		}
		return;
	}
	/* a pixel at s (its alpha a, or none), its pen to o; c its row's
	   errors, d the next row's, STEP the way along (serpentine): a
	   loop each way, so that the pointers step by addressing (a
	   68000's (a0)+ and -(a0)); GCC makes the weights shifts and adds */
#define TWO(STEP) do { \
		unsigned v = *s; \
		short want, q; \
		if (a != NULL && *a < 128) { \
			*o = 0; \
			e = 0; \
			break; \
		} \
		want = (short) (lr[v >> 11] + lg[(v >> 5) & 63] + lb[v & 31] + ((e + *c) >> 4)); \
		if (want >= mid) { \
			*o = (unsigned char) light; \
			q = want - y0; \
		} else { \
			*o = (unsigned char) !light; \
			q = want - y1; \
		} \
		e = (short) (q * 7); \
		d[-(STEP)] += (short) (q * 3); \
		d[0] += (short) (q * 5); \
		d[STEP] = q; \
	} while (0)
	if (!(dt->y & 1)) {
		const unsigned short *s = px;
		const unsigned char *a = al;
		c = dt->cur;
		d = dt->nxt;
		for (n = w; n > 0; n--, s++, o++, c++, d++, a = a != NULL ? a + 1 : NULL)
			TWO(1);
	} else {
		const unsigned short *s = px + w - 1;
		const unsigned char *a = al != NULL ? al + w - 1 : NULL;
		o += w - 1;
		c = dt->cur + w - 1;
		d = dt->nxt + w - 1;
		for (n = w; n > 0; n--, s--, o--, c--, d--, a = a != NULL ? a - 1 : NULL)
			TWO(-1);
	}
#undef TWO
	{
		short *t = dt->cur;
		dt->cur = dt->nxt;
		dt->nxt = t;
		memset(dt->nxt - 1, 0, (size_t) (w + 2) * sizeof *dt->nxt);
	}
}

/* A 5-6-5 pixel's components as 8 bits, the top bits repeated: white is
   255 (a bare shift gave 248/252/248, and the error diffusion carried -7
   on every white pixel until a grey pen won: white dotted over near-white
   fills; EPDF and a photo of the screen, 7 Nov 2026). The DSP's tables below are
   the same numbers (dither.a56 keeps bit parity with dither_many) */
#define C5(x) ((((x) & 31) << 3) | (((x) & 31) >> 2))
#define C6(x) ((((x) & 63) << 2) | (((x) & 63) >> 4))

/* each pen's index in near[] for a component of -128..383: its step of
   16, by a mask and a shift (the 68000's shifts of 6, 1 and 4 were the
   NEAR_AT's three adds of 128, three shifts of 4 and two of 5) */
#define NEAR_R(r) ((unsigned short) (((r) + 128) & 0x1f0) << 6)
#define NEAR_G(g) ((unsigned short) (((g) + 128) & 0x1f0) << 1)
#define NEAR_B(b) ((unsigned short) ((b) + 128) >> 4)

static const short c5_of[32] = {
#define C5_(i) ((((i) & 31) << 3) | (((i) & 31) >> 2))
	C5_(0), C5_(1), C5_(2), C5_(3), C5_(4), C5_(5), C5_(6), C5_(7), C5_(8), C5_(9), C5_(10), C5_(11),
	C5_(12), C5_(13), C5_(14), C5_(15), C5_(16), C5_(17), C5_(18), C5_(19), C5_(20), C5_(21), C5_(22),
	C5_(23), C5_(24), C5_(25), C5_(26), C5_(27), C5_(28), C5_(29), C5_(30), C5_(31)
#undef C5_
};

#ifndef PIC_NO_FAST_ROWS
/* a pen not in near[] yet: found, kept (out of the loop below: the loop
   small enough for the 68030's cache) */
static __attribute__((noinline)) int near_miss(PIC_PAL *pal, int r, int g, int b)
{
	return nearest_far(pal, r, g, b);
}

static const short c6_of[64] = {
#define C6_(i) ((((i) & 63) << 2) | (((i) & 63) >> 4))
	C6_(0), C6_(1), C6_(2), C6_(3), C6_(4), C6_(5), C6_(6), C6_(7), C6_(8), C6_(9), C6_(10), C6_(11),
	C6_(12), C6_(13), C6_(14), C6_(15), C6_(16), C6_(17), C6_(18), C6_(19), C6_(20), C6_(21), C6_(22),
	C6_(23), C6_(24), C6_(25), C6_(26), C6_(27), C6_(28), C6_(29), C6_(30), C6_(31), C6_(32), C6_(33),
	C6_(34), C6_(35), C6_(36), C6_(37), C6_(38), C6_(39), C6_(40), C6_(41), C6_(42), C6_(43), C6_(44),
	C6_(45), C6_(46), C6_(47), C6_(48), C6_(49), C6_(50), C6_(51), C6_(52), C6_(53), C6_(54), C6_(55),
	C6_(56), C6_(57), C6_(58), C6_(59), C6_(60), C6_(61), C6_(62), C6_(63)
#undef C6_
};

/* 3 or 4 pens' answers kept in the dither's own table (dt->few): known
   bit, then 2 bits for the pen */
static __attribute__((noinline)) int few_miss(PIC_DITHER *dt, unsigned short cell, int r, int g, int b)
{
	int k = nearest_far(dt->pal, r, g, b);
	dt->few[cell >> 3] |= (unsigned char) (1 << (cell & 7));
	dt->few[FEW_KNOWN + (cell >> 2)] |= (unsigned char) (k << ((cell & 3) << 1));
	return k;
}

/* row_many's common cases, a picture with no alpha: the same pens, in a
   loop the 68030's 256-byte cache holds most of (the 32-bit loop it was:
   a grey page's dither on a stock Falcon 21.6 s in 16 colours, 14.1 s so;
   ST medium's 4 pens 56.1 s, 16.9 s). ROW_PENS(name, PEN) makes one,
   PEN(cell, r, g, b) its pen: near[] (more than 4 pens) or the dither's
   own table (3 or 4) */
#define ROW_PENS(NAME, PEN) \
static __attribute__((noinline)) void NAME(PIC_DITHER *dt, const unsigned short *s, unsigned char *op) \
{ \
	PIC_PAL *pal = dt->pal; \
	const unsigned char *near = pal->near, *few = dt->few; \
	const unsigned char (*rgb)[3] = (const unsigned char (*)[3]) pal->rgb; \
	long n; \
	int dir = (dt->y & 1) ? -1 : 1; \
	short step = (short) (3 * dir); \
	short *c, *d; \
	short er = 0, eg = 0, eb = 0; \
	long x = dir > 0 ? 0 : dt->w - 1; \
	(void) near; \
	(void) few; \
	s += x; \
	op += x; \
	c = dt->cur + (x + 1) * 3; \
	d = dt->nxt + (x + 1) * 3; \
	for (n = dt->w; n > 0; n--) { \
		unsigned short v = *s, cell; \
		short r, g, b; \
		int k; \
		const unsigned char *pen; \
		s += dir; \
		r = (short) (c5_of[v >> 11] + ((short) (er + c[0]) >> 4)); \
		g = (short) (c6_of[(v >> 5) & 63] + ((short) (eg + c[1]) >> 4)); \
		b = (short) (c5_of[v & 31] + ((short) (eb + c[2]) >> 4)); \
		if ((unsigned short) (r + 128) > 511) \
			r = r < -128 ? -128 : 383; \
		if ((unsigned short) (g + 128) > 511) \
			g = g < -128 ? -128 : 383; \
		if ((unsigned short) (b + 128) > 511) \
			b = b < -128 ? -128 : 383; \
		cell = (unsigned short) (NEAR_R(r) | NEAR_G(g) | NEAR_B(b)); \
		k = PEN(cell, r, g, b); \
		*op = (unsigned char) k; \
		op += dir; \
		pen = rgb[k]; \
		r = (short) (r - pen[0]); \
		g = (short) (g - pen[1]); \
		b = (short) (b - pen[2]); \
		er = (short) (r * 7); \
		eg = (short) (g * 7); \
		eb = (short) (b * 7); \
		d[-step] += (short) (r * 3); \
		d[-step + 1] += (short) (g * 3); \
		d[-step + 2] += (short) (b * 3); \
		d[0] += (short) (r * 5); \
		d[1] += (short) (g * 5); \
		d[2] += (short) (b * 5); \
		d[step] = r; \
		d[step + 1] = g; \
		d[step + 2] = b; \
		c += step; \
		d += step; \
	} \
	{ \
		short *t = dt->cur; \
		dt->cur = dt->nxt; \
		dt->nxt = t; \
		memset(dt->nxt, 0, (size_t) (dt->w + 2) * 6); \
	} \
}
#define PEN_NEAR(cell, r, g, b) (near[cell] ? near[cell] - 1 : near_miss(pal, r, g, b))
#define PEN_FEW(cell, r, g, b) (few[(cell) >> 3] & (1 << ((cell) & 7)) \
	? (few[FEW_KNOWN + ((cell) >> 2)] >> (((cell) & 3) << 1)) & 3 : few_miss(dt, cell, r, g, b))
ROW_PENS(row_near, PEN_NEAR)
ROW_PENS(row_few, PEN_FEW)
#endif /* PIC_NO_FAST_ROWS */

static void row_many(PIC_DITHER *dt, const unsigned short *px, const unsigned char *al, unsigned char *o)
{
	/* Floyd-Steinberg: each pixel's error (what it wanted less its pen)
	   carried 7/16 on, and 3/16, 5/16 and 1/16 to the row below,
	   serpentine. The colour wanted may lie past the cube's edge (light
	   blue on 16 colours wants more blue than there is): its pen is the
	   nearest to that, so the error is paid back by pens that lie that
	   way instead of being lost to a clamp (the colour came out grey).
	   In 16 bits, as the errors fit (each at most 9 x 383 with its 7/16):
	   the same pens as the 32-bit loop it was, byte for byte. A picture
	   with no alpha goes through row_near or row_few, smaller */
	PIC_PAL *pal = dt->pal;
	const unsigned char *near = pal->near, *few = dt->few;
	long w = dt->w, n;
	int dir = (dt->y & 1) ? -1 : 1, step = 3 * dir;
	long x = dir > 0 ? 0 : w - 1;
	const unsigned short *s = px + x;
	unsigned char *op = o + x;
	const unsigned char *a = al != NULL ? al + x : NULL;
	short *c, *d;
	short er = 0, eg = 0, eb = 0;	/* 7/16 of the last pixel's, in 16ths */
	if (dt->rows == NULL) {
		for (n = 0; n < w; n++) {
			unsigned v = px[n];
			o[n] = (unsigned char) nearest_far(pal, C5(v >> 11), C6((v >> 5) & 63), C5(v & 31));
		}
		return;
	}
#ifndef PIC_NO_FAST_ROWS
	if (al == NULL && near != NULL) {
		row_near(dt, px, o);
		return;
	}
	if (al == NULL && few != NULL) {
		row_few(dt, px, o);
		return;
	}
#endif
	c = dt->cur + (x + 1) * 3;
	d = dt->nxt + (x + 1) * 3;
	for (n = w; n > 0; n--, s += dir, op += dir, c += step, d += step) {
		unsigned short v = *s, cell;
		short r, g, b, qr, qg, qb;
		int k;
		const unsigned char *pen;
		if (a != NULL) {
			unsigned char al_ = *a;
			a += dir;
			if (al_ < 128) {
				*op = 0;
				er = eg = eb = 0;
				continue;
			}
		}
		r = (short) (c5_of[v >> 11] + ((short) (er + c[0]) >> 4));
		g = (short) (C6((v >> 5) & 63) + ((short) (eg + c[1]) >> 4));
		b = (short) (c5_of[v & 31] + ((short) (eb + c[2]) >> 4));
		r = r < -128 ? -128 : r > 383 ? 383 : r;
		g = g < -128 ? -128 : g > 383 ? 383 : g;
		b = b < -128 ? -128 : b > 383 ? 383 : b;
		cell = (unsigned short) (NEAR_R(r) | NEAR_G(g) | NEAR_B(b));
		if (near != NULL) {
			k = near[cell];
			k = k ? k - 1 : nearest_far(pal, r, g, b);
		} else if (few == NULL)
			k = nearest_far(pal, r, g, b);
		else if (few[cell >> 3] & (1 << (cell & 7)))
			k = (few[FEW_KNOWN + (cell >> 2)] >> ((cell & 3) << 1)) & 3;
		else {
			k = nearest_far(pal, r, g, b);
			((unsigned char *) few)[cell >> 3] |= (unsigned char) (1 << (cell & 7));
			((unsigned char *) few)[FEW_KNOWN + (cell >> 2)] |= (unsigned char) (k << ((cell & 3) << 1));
		}
		*op = (unsigned char) k;
		pen = pal->rgb[k];
		qr = (short) (r - pen[0]);
		qg = (short) (g - pen[1]);
		qb = (short) (b - pen[2]);
		er = (short) (qr * 7);
		eg = (short) (qg * 7);
		eb = (short) (qb * 7);
		d[-step] += (short) (qr * 3);
		d[-step + 1] += (short) (qg * 3);
		d[-step + 2] += (short) (qb * 3);
		d[0] += (short) (qr * 5);
		d[1] += (short) (qg * 5);
		d[2] += (short) (qb * 5);
		d[step] = qr;
		d[step + 1] = qg;
		d[step + 2] = qb;
	}
	{
		short *t = dt->cur;
		dt->cur = dt->nxt;
		dt->nxt = t;
		memset(dt->nxt, 0, (size_t) (w + 2) * 6);
	}
}

/* The soft dithers (pic_pal_soft below 16): row_two's and row_many's,
   each pixel's error q passed on as q x soft (in 256ths, longs), the
   weights as ever: 7/16 on, 3/16, 5/16 and 1/16 to the row below. The
   DSP's dither.a56 does the same with its four weights scaled by soft
   (dd_palette), to the bit: a colour wanted is its base plus the 256ths
   carried, floored once. Apart from the 16-bit rows, so that all of it
   costs nothing */
static void row_two_soft(PIC_DITHER *dt, const unsigned short *px, const unsigned char *al, unsigned char *out)
{
	long w = dt->w, n, e = 0, *c, *d;
	const short *lr = dt->lr, *lg = dt->lg, *lb = dt->lb;
	short y0 = dt->y0, y1 = dt->y1, mid = dt->mid, soft = dt->soft;
	int light = dt->light, dir = (dt->y & 1) ? -1 : 1;
	long x = dir > 0 ? 0 : w - 1;
	for (c = (long *) dt->cur + x, d = (long *) dt->nxt + x, n = w; n > 0; n--, x += dir, c += dir, d += dir) {
		unsigned v = px[x];
		short want, q;
		long qs;
		if (al != NULL && al[x] < 128) {
			out[x] = 0;
			e = 0;
			continue;
		}
		want = (short) (lr[v >> 11] + lg[(v >> 5) & 63] + lb[v & 31] + ((e + *c) >> 8));
		if (want >= mid) {
			out[x] = (unsigned char) light;
			q = want - y0;
		} else {
			out[x] = (unsigned char) !light;
			q = want - y1;
		}
		qs = (long) q * soft;
		e = qs * 7;
		d[-dir] += qs * 3;
		d[0] += qs * 5;
		d[dir] = qs;
	}
	{
		short *t = dt->cur;
		dt->cur = dt->nxt;
		dt->nxt = t;
		memset((long *) dt->nxt - 1, 0, (size_t) (w + 2) * sizeof(long));
	}
}

static void row_many_soft(PIC_DITHER *dt, const unsigned short *px, const unsigned char *al, unsigned char *o)
{
	PIC_PAL *pal = dt->pal;
	const unsigned char *near = pal->near, *few = dt->few;
	long w = dt->w, n;
	int dir = (dt->y & 1) ? -1 : 1, step = 3 * dir;
	long x = dir > 0 ? 0 : w - 1;
	const unsigned short *s = px + x;
	unsigned char *op = o + x;
	const unsigned char *a = al != NULL ? al + x : NULL;
	long *c = (long *) dt->cur + (x + 1) * 3, *d = (long *) dt->nxt + (x + 1) * 3;
	long er = 0, eg = 0, eb = 0;	/* 7/16 of the last pixel's, in 256ths */
	short soft = dt->soft;
	for (n = w; n > 0; n--, s += dir, op += dir, c += step, d += step) {
		unsigned short v = *s, cell;
		short r, g, b;
		long qr, qg, qb;
		int k;
		const unsigned char *pen;
		if (a != NULL) {
			unsigned char al_ = *a;
			a += dir;
			if (al_ < 128) {
				*op = 0;
				er = eg = eb = 0;
				continue;
			}
		}
		r = (short) (c5_of[v >> 11] + ((er + c[0]) >> 8));
		g = (short) (C6((v >> 5) & 63) + ((eg + c[1]) >> 8));
		b = (short) (c5_of[v & 31] + ((eb + c[2]) >> 8));
		r = r < -128 ? -128 : r > 383 ? 383 : r;
		g = g < -128 ? -128 : g > 383 ? 383 : g;
		b = b < -128 ? -128 : b > 383 ? 383 : b;
		cell = (unsigned short) (NEAR_R(r) | NEAR_G(g) | NEAR_B(b));
		if (near != NULL) {
			k = near[cell];
			k = k ? k - 1 : nearest_far(pal, r, g, b);
		} else if (few == NULL)
			k = nearest_far(pal, r, g, b);
		else if (few[cell >> 3] & (1 << (cell & 7)))
			k = (few[FEW_KNOWN + (cell >> 2)] >> ((cell & 3) << 1)) & 3;
		else {
			k = nearest_far(pal, r, g, b);
			((unsigned char *) few)[cell >> 3] |= (unsigned char) (1 << (cell & 7));
			((unsigned char *) few)[FEW_KNOWN + (cell >> 2)] |= (unsigned char) (k << ((cell & 3) << 1));
		}
		*op = (unsigned char) k;
		pen = pal->rgb[k];
		qr = (long) (r - pen[0]) * soft;
		qg = (long) (g - pen[1]) * soft;
		qb = (long) (b - pen[2]) * soft;
		er = qr * 7;
		eg = qg * 7;
		eb = qb * 7;
		d[-step] += qr * 3;
		d[-step + 1] += qg * 3;
		d[-step + 2] += qb * 3;
		d[0] += qr * 5;
		d[1] += qg * 5;
		d[2] += qb * 5;
		d[step] = qr;
		d[step + 1] = qg;
		d[step + 2] = qb;
	}
	{
		short *t = dt->cur;
		dt->cur = dt->nxt;
		dt->nxt = t;
		memset(dt->nxt, 0, (size_t) (w + 2) * 3 * sizeof(long));
	}
}

PIC_DITHER *pic_dither_open(long w, PIC_PAL *pal)
{
	PIC_DITHER *dt = malloc(sizeof(*dt));
	if (dt != NULL)
		dither_init(dt, w, pal);
	return dt;
}

void pic_dither_row(PIC_DITHER *dt, const unsigned short *px, const unsigned char *alpha, unsigned char *out)
{
	if (dt->soft < 16 && dt->rows != NULL)
		(dt->two ? row_two_soft : row_many_soft)(dt, px, alpha, out);
	else if (dt->two)
		row_two(dt, px, alpha, out);
	else
		row_many(dt, px, alpha, out);
	dt->y++;
}

void pic_dither_sharp(PIC_DITHER *dt)
{
	if (dt != NULL) {
		free(dt->rows);
		dt->rows = dt->cur = dt->nxt = NULL;	/* (row_two and row_many's nearest pens) */
	}
}

void pic_dither_close(PIC_DITHER *dt)
{
	if (dt != NULL) {
		free(dt->rows);
		free(dt);
	}
}

/* a whole picture, a row at a time (the 68000's and the 68030's: the DSP's
   is checked against it); pic_poll every 4 rows (the DSP's check's 12
   rows of 40, each pen looked for the first time, were a stock Falcon's
   95 ms: EWeb's speed rig, 31 Oct 2026) */
static int dither_whole(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
	PIC_DITHER dt;
	long y;
	dither_init(&dt, p->w, pal);
	for (y = 0; y < p->h; y++) {
		if (pic_poll != NULL && y > 0 && (y & 3) == 0 && !pic_poll()) {
			free(dt.rows);
			return 0;
		}
		pic_dither_row(&dt, p->px + y * p->w, p->alpha != NULL ? p->alpha + y * p->w : NULL, out + y * p->w);
	}
	free(dt.rows);
	return 1;
}
#define dither_many dither_whole

#if defined(PIC_LIBJPEG) || defined(PIC_OVL_BUILD)
/* ---------------------------------------------------------------- the dither on the DSP */

/* dsp/dither.a56 does dither_many's work to the bit: the 68030 sends the
   palette's tables once (while the program stays on the DSP and the
   palette is the same, its near table is kept), then each row's pixels,
   and reads the row before's pens while the DSP dithers this one */

#define DD_PAL    8
#define DD_DITHER 9
#define DD_WMAX   1280			/* the widest row it takes */
#define DD_S1     0x800			/* x, y: the pens by red (red, green; blue, pen + 1) */
#define DD_S2     0xa00
#define DD_PR     0xc00			/* x, y, x: pen k - 1's red, green, blue */
#define DD_PB     0xe00
#define DD_NT     0x1000		/* y: the near table */
#define DD_MASK   0xFFFFFFUL
#define DD_FAR    1900L			/* past the pens at either end, by red */

static int dd_state;			/* 0: not checked yet, 1: checked, -1: the 68030 does it */
static int dd_n;			/* the palette the DSP has (0: none) */
static int dd_soft;			/* and its share (dd_palette) */
static unsigned char dd_rgb[256][3];

/* the tables: the program's constants and the palette's */
static void dd_palette(const PIC_PAL *pal)
{
	unsigned long consts[20] = {
		0x001000, 0x000020, 0x000010, 0x40, 0x70, 0x700000, 0x300000, 0x500000, 0x100000,
		0x50, 0x70, 0xb0, DD_PR, 0x010000, 0x000100, 1, 0x90, 0x400000, 0xff, 0xff8000
	};
	unsigned long w[3 * 258], shi;
	int i5, soft = SOFT_OF(pal);
	/* the error's four weights, 7/8, 3/8, 5/8 and 1/8 (of q 2^14), times
	   the share: exact for every one (pic_pal_soft), the 68030's soft
	   rows to the bit. At 16 as they always were */
	for (i5 = 5; i5 <= 8; i5++)
		consts[i5] = consts[i5] / 16 * (unsigned long) soft;
	long n = pal->n, i;
	/* internal X $40..$E0: WR, WG, LO, WB, WI, and the pack's constant */
	for (i = 0; i < 32; i++) {
		long m = i - 16, mid = 16 * m + 136, lo = 0, hi = n;
		while (lo < hi) {		/* nearest_far's first pen at or above the middle */
			long k = (lo + hi) >> 1;
			if (pal->rgb[pal->order[k]][0] < mid)
				lo = k + 1;
			else
				hi = k;
		}
		w[i] = (unsigned long) (DD_NT + i * 352);
		w[32 + i] = (unsigned long) (i * 11);
		w[64 + i] = (unsigned long) (DD_S1 + 1 + lo);
		w[96 + i] = (unsigned long) (i / 3);
		w[128 + i] = 1UL << (8 * (i % 3));
	}
	w[160] = DD_MASK;
	dsp_load(D_LOADX, 0x40, w, 161);
	/* internal Y $00..$E0: TBR, TBG (signed), TBB (signed), MID, WS */
	memset(w, 0, 0xe1 * sizeof *w);
	for (i = 0; i < 64; i++) {
		if (i < 32) {
			w[i] = ((unsigned long) (C5(i) - 128) << 15) & DD_MASK;
			w[0x70 + (i < 16 ? i : i - 32)] = ((unsigned long) (C5(i) - 128) << 15) & DD_MASK;
			w[0x80 + i] = ((unsigned long) (16 * (i - 16) + 136) << 12) & DD_MASK;
			w[0xa0 + i] = (0UL - (1UL << (23 - 8 * (i % 3)))) & DD_MASK;
		}
		w[0x40 + (i < 32 ? i : i - 64)] = ((unsigned long) (C6(i) - 128) << 15) & DD_MASK;
	}
	w[0xe0] = 0xFDFDFEUL;			/* -$020202's low word */
	dsp_load(D_LOADY, 0, w, 0xe1);
	shi = (unsigned long) (DD_S1 + 1 + n);
	dsp_load(D_LOADX, 0x19, &shi, 1);
	dsp_load(D_LOADX, 0x20, consts, 20);
	/* the pens by red, at the ends far below and above every one */
	w[0] = (0UL - ((unsigned long) DD_FAR << 12)) & DD_MASK;
	for (i = 0; i < n; i++)
		w[1 + i] = (unsigned long) pal->rgb[pal->order[i]][0] << 12;
	w[1 + n] = (unsigned long) (DD_FAR << 12);
	dsp_load(D_LOADX, DD_S1, w, n + 2);
	for (i = 0; i < n; i++) {
		w[i] = (unsigned long) pal->rgb[pal->order[i]][1] << 12;
		w[n + i] = (unsigned long) pal->rgb[pal->order[i]][2] << 12;
		w[2 * n + i] = (unsigned long) pal->order[i] + 1;
	}
	dsp_load(D_LOADY, DD_S1 + 1, w, n);
	dsp_load(D_LOADX, DD_S2 + 1, w + n, n);
	dsp_load(D_LOADY, DD_S2 + 1, w + 2 * n, n);
	/* each pen's colour by its pen + 1 */
	for (i = 0; i < n; i++) {
		w[i] = ((unsigned long) (pal->rgb[i][0] - 128) << 15) & DD_MASK;
		w[n + i] = ((unsigned long) (pal->rgb[i][1] - 128) << 15) & DD_MASK;
		w[2 * n + i] = ((unsigned long) (pal->rgb[i][2] - 128) << 15) & DD_MASK;
	}
	dsp_load(D_LOADX, DD_PR + 1, w, n);
	dsp_load(D_LOADY, DD_PR + 1, w + n, n);
	dsp_load(D_LOADX, DD_PB + 1, w + 2 * n, n);
	w[0] = DD_PAL;
	pic_dsp->put(w, 1);
	dd_soft = soft;
	dd_n = pal->n;
	memcpy(dd_rgb, pal->rgb, (size_t) pal->n * 3);
}

/* 1: dithered on the DSP; 0: it couldn't be had; -1: it stopped
   answering */
static int dither_dsp(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
	static unsigned char last[DD_WMAX + 2];
	long w = p->w, wo = (w + 2) / 3, y;
	unsigned long h[4];
	int got = pic_dsp->begin(PIC_DSP_DITHER);
	if (got && pic_poll != NULL)
		pic_poll();	/* (its program loaded: 30 to 45 ms of a stock Falcon) */
	if (!got)
		return 0;
	pic_dsp_failed = 0;
	if (got == 1 || dd_n != pal->n || dd_soft != SOFT_OF(pal) || memcmp(dd_rgb, pal->rgb, (size_t) pal->n * 3) != 0)
		dd_palette(pal);
	h[0] = DD_DITHER;
	h[1] = (unsigned long) w;
	h[2] = (unsigned long) p->h;
	h[3] = (unsigned long) wo;
	pic_dsp->put(h, 4);
	/* a row in, then the row before's pens out (three to a word: the
	   last word's spare bytes go to the next row's start, written over
	   when it comes; the last row's through last) */
	for (y = 0; y <= p->h && !pic_dsp_failed; y++) {
		/* pic_poll's turn every 4 rows (a 192 by 128 photo's dither was
		   a stock Falcon's 0.2 s in one go, and 16 of the home page's
		   77-wide globe's rows 50 ms: EWeb's speed rig, 31 Oct 2026); a
		   stop isn't taken here: the DSP's job ends cleanly and the
		   caller sees the stop after */
		if (pic_poll != NULL && y > 0 && (y & 3) == 0)
			pic_poll();
		if (y < p->h) {
			static const unsigned long pad[2] = { 1, 1 };
			pic_dsp->putpx(p->px + y * w, p->alpha != NULL ? p->alpha + y * w : NULL, w);
			pic_dsp->put(pad, 2);	/* (the last word of pens' spare bytes) */
		}
		if (y > 0) {
			unsigned char *d = y < p->h ? out + (y - 1) * w : last;
			if (pic_dsp->get24(d, (int) wo, 1, 0) != 0)
				pic_dsp_failed = 1;
			else if (y == p->h)
				memcpy(out + (y - 1) * w, last, (size_t) w);
		}
	}
	pic_dsp->end(!pic_dsp_failed);
	if (pic_dsp_failed) {
		dd_n = 0;
		return -1;
	}
	return 1;
}

static int (*dd_poll)(void);

static int dd_turn(void)
{
	dd_poll();
	return 1;
}

/* the check, the first time: a known picture (colours across the cube
   and past its edges' reach, some of it clear) dithered on both, the same
   pens to the bit: 1; 0 not; -1 the DSP couldn't be had */
static int dd_check(PIC_PAL *pal)
{
	PIC t;
	unsigned short px[40 * 12];
	unsigned char al[40 * 12], a[40 * 12], b[40 * 12];
	int i, r;
	memset(&t, 0, sizeof t);
	t.w = 40;
	t.h = 12;
	t.px = px;
	t.alpha = al;
	for (i = 0; i < 40 * 12; i++) {
		int x = i % 40, y = i / 40;
		px[i] = (unsigned short) ((((x * 31) / 39) << 11) | (((y * 63) / 11) << 5) | ((x + y * 7) & 31));
		al[i] = (unsigned char) (x == 7 || (x + y) % 13 == 0 ? 0 : 255);
	}
	r = dither_dsp(&t, pal, a);
	if (r == 0)
		return -1;
	{
		/* turns, but not stopped (the check's answer is kept) */
		dd_poll = pic_poll;
		if (pic_poll != NULL)
			pic_poll = dd_turn;
		dither_many(&t, pal, b);
		pic_poll = dd_poll;
	}
	return r > 0 && memcmp(a, b, sizeof a) == 0;
}

const char *pic_dither_state(void)
{
	return pic_dsp == NULL || dd_state < 0 ? "68030" : dd_state > 0 ? "DSP" : "-";
}

/* the DSP's, when it may: 1 done */
static int dither_on_dsp(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
	int r;
	if (pic_dsp == NULL || !pic_dsp_dither || dd_state < 0 || p->w > DD_WMAX || p->w < 1 ||
	    (long) p->w * p->h < 1024)
		return 0;
	if (dd_state == 0) {
		r = dd_check(pal);
		if (r <= 0) {
			dd_state = r < 0 ? 0 : -1;
			return 0;
		}
		dd_state = 1;
	}
	r = dither_dsp(p, pal, out);
	if (r < 0)
		dd_state = -1;		/* it stopped answering: the 68030 from now on */
	return r > 0;
}

#ifdef PIC_OVL_BUILD
/* PIC.OVL's (common/picovl): the DSP's dither alone, 1 done; 0: the
   caller does it on the 68030 (no DSP, busy, a palette of 2, the check
   failed, or it stopped answering) */
int pic_dither_dsp(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
	return pal->n != 2 && dither_on_dsp(p, pal, out);
}

/* the check made now (dither_on_dsp's first time), in a turn of its own:
   1 the DSP will dither, 0 not */
int pic_dither_dsp_prepare(PIC_PAL *pal)
{
	int r;
	if (pic_dsp == NULL || !pic_dsp_dither || pal->n == 2 || dd_state < 0)
		return 0;
	if (dd_state == 0) {
		r = dd_check(pal);
		if (r <= 0) {
			dd_state = r < 0 ? 0 : -1;
			return 0;
		}
		dd_state = 1;
	}
	return 1;
}
#endif
#endif

int pic_dither(const PIC *p, PIC_PAL *pal, unsigned char *out)
{
#if defined(PIC_LIBJPEG) || defined(PIC_OVL_BUILD)
	if (pal->n != 2 && dither_on_dsp(p, pal, out))
		return 1;
#endif
	return dither_whole(p, pal, out);
}

#ifdef PIC_OVL_BUILD
/* pic_dither_dsp_prepare a piece a call (PIC.OVL's prepare_step): the
   check's work in steps a GEM turn holds (on a stock Falcon the whole was
   140 ms in 16 colours, 410 ms in 256: EContact, 19 Nov 2026). A step is
   the DSP's program loaded with the palette's tables, then the picture
   dithered there (it stays loaded between: dither_dsp finds it so, or
   loads it again, the same either way; the lock is taken and given back
   within each), then a row of the 68030's dither of the same picture; the
   last compares them. The same picture
   as dd_check's, the same pens and the same answer. -1: call again; 1
   the DSP will dither, 0 not. pal NULL: stop, what is held given back */
static struct {
	PIC t;
	PIC_DITHER dt;
	PIC_PAL *pal;
	short y;			/* -2 the DSP's program next, -1 its dither, else the 68030's row */
	short on;			/* a check under way */
	unsigned short px[40 * 12];
	unsigned char al[40 * 12], a[40 * 12], b[40 * 12];
} ds;

int pic_dither_dsp_prepare_step(PIC_PAL *pal)
{
	int i, r;
	if (pal == NULL || (ds.on && ds.pal != pal)) {
		if (ds.on && ds.y >= 0)
			free(ds.dt.rows);
		ds.on = 0;
		if (pal == NULL)
			return 0;
	}
	if (pic_dsp == NULL || !pic_dsp_dither || pal->n == 2 || dd_state < 0)
		return 0;
	if (dd_state > 0)
		return 1;
	if (!ds.on) {
		/* the known picture (dd_check's) */
		memset(&ds.t, 0, sizeof ds.t);
		ds.t.w = 40;
		ds.t.h = 12;
		ds.t.px = ds.px;
		ds.t.alpha = ds.al;
		for (i = 0; i < 40 * 12; i++) {
			int x = i % 40, y = i / 40;
			ds.px[i] = (unsigned short) ((((x * 31) / 39) << 11) | (((y * 63) / 11) << 5) | ((x + y * 7) & 31));
			ds.al[i] = (unsigned char) (x == 7 || (x + y) % 13 == 0 ? 0 : 255);
		}
		ds.pal = pal;
		ds.y = -2;
		ds.on = 1;
		return -1;
	}
	if (ds.y == -2) {
		int got = pic_dsp->begin(PIC_DSP_DITHER);
		if (!got) {
			ds.on = 0;		/* (dd_check's -1: tried again later) */
			return 0;
		}
		pic_dsp_failed = 0;
		if (got == 1 || dd_n != pal->n || dd_soft != SOFT_OF(pal) || memcmp(dd_rgb, pal->rgb, (size_t) pal->n * 3) != 0)
			dd_palette(pal);
		pic_dsp->end(1);
		ds.y = -1;
		return -1;
	}
	if (ds.y < 0) {
		r = dither_dsp(&ds.t, pal, ds.a);
		if (r <= 0) {
			/* (dd_check's -1, couldn't be had: tried again later; it
			   stopped answering: the 68030's) */
			dd_state = r < 0 ? -1 : 0;
			ds.on = 0;
			return 0;
		}
		dither_init(&ds.dt, ds.t.w, pal);
		ds.y = 0;
		return -1;
	}
	pic_dither_row(&ds.dt, ds.px + ds.y * 40, ds.al + ds.y * 40, ds.b + ds.y * 40);
	if (++ds.y < ds.t.h)
		return -1;
	free(ds.dt.rows);
	ds.on = 0;
	dd_state = memcmp(ds.a, ds.b, sizeof ds.a) == 0 ? 1 : -1;
	return dd_state > 0;
}

/* for the tests: as if no check had been made (the palette sent again) */
void pic_dither_dsp_forget(void)
{
	pic_dither_dsp_prepare_step(NULL);
	dd_state = 0;
	dd_n = 0;
}
#endif

#ifndef PIC_NO_GIF
/* ---------------------------------------------------------------- GIF, its first frame

   libnsgif keeps the whole canvas, 4 bytes a pixel: an 800 x 600 GIF wants
   1.9 MB, more than a 4 MB Falcon has beside the program. The usual GIF, a
   first frame that covers the whole picture, decoded here at a byte a
   pixel; anything else (a frame smaller or elsewhere, data cut short or
   damaged, a colour past its table) left to libnsgif, which decides it as
   it always did */
int pic_gif_own = 1;

static long gif_u16(const unsigned char *b)
{
	return b[0] | (long) b[1] << 8;
}

/* the dictionary, and where the rows go, for both passes */
typedef struct {
	unsigned short pre[4096];
	unsigned char suf[4096], stk[4097];
	SCALER *sc;
	unsigned char *row, *to;	/* a row's RGBA; the rows held */
	const unsigned char *pal;
	int trans, lace, bad;		/* bad: a colour past the table */
	long w, npal;
	/* interlaced: the even rows (passes 1-3) held, ev of them, the first
	   c1 and c2 from passes 1 and 2; ny the next row out, r the rows made */
	long ev, c1, c2, ny, r;
} GIF_LZW;

/* the next code into c from the frame's sub-blocks (the bits in locals,
   for the 68000's registers); a block cut short: libnsgif's (return 0) */
#define GIF_CODE(c, size) do { \
	while (bits < (size)) { \
		if (blk == 0) { \
			if (pos >= n || d[pos] == 0 || pos + 1 + d[pos] > n) \
				return 0; \
			blk = d[pos++]; \
		} \
		acc |= (unsigned long) d[pos++] << bits; \
		bits += 8; \
		blk--; \
	} \
	(c) = (int) (acc & ((1UL << (size)) - 1)); \
	acc >>= (size); \
	bits -= (size); \
} while (0)

/* a row of colour indexes out as RGBA to the scaler: 0 stopped, or a
   colour past the table (z->bad) */
static int gif_out(GIF_LZW *z, const unsigned char *s)
{
	const unsigned char *pal = z->pal;
	unsigned char *o = z->row;
	int trans = z->trans;
	long x, npal = z->npal;
	for (x = 0; x < z->w; x++, o += 4) {
		int v = s[x];
		if (v >= npal) {
			z->bad = 1;
			return 0;
		}
		if (v == trans) {
			o[0] = o[1] = o[2] = o[3] = 0;
		} else {
			o[0] = pal[3 * v];
			o[1] = pal[3 * v + 1];
			o[2] = pal[3 * v + 2];
			o[3] = 255;
		}
	}
	return sc_row(z->sc, z->row);
}

/* an interlaced frame's held even rows out, up to before row y: 0 stopped */
static int gif_held(GIF_LZW *z, long y)
{
	for (; z->ny < y; z->ny++) {
		long e = z->ny % 8 == 0 ? z->ny / 8 : z->ny % 8 == 4 ? z->c1 + z->ny / 8 :
		         z->c1 + z->c2 + z->ny / 4;
		if (!gif_out(z, z->to + e * z->w))
			return 0;
	}
	return 1;
}

/* a row made at cur: out through the scaler, or an interlaced frame's
   even row held (its odd rows, pass 4's, out as they come after the even
   row above each); the next row's place, or NULL stopped. Once a row, out
   of the decoder's loop (the 68030's 256 bytes of instruction cache) */
static unsigned char *__attribute__((noinline)) gif_row(GIF_LZW *z, unsigned char *cur)
{
	if (!z->lace)
		return gif_out(z, cur) ? cur : NULL;
	if (z->r >= z->ev) {
		long y = 2 * (z->r - z->ev) + 1;
		if (!gif_held(z, y) || !gif_out(z, cur))
			return NULL;
		z->ny = y + 1;
	}
	z->r++;
	return z->to + (z->r < z->ev ? z->r : z->ev) * z->w;
}

/* the frame's pixels from pos a row at a time to gif_row: 1; 0 libnsgif's
   (a code past the dictionary, the end too soon, a block cut short or a
   colour past the table); -1 stopped */
static int __attribute__((noinline)) gif_decode(GIF_LZW *z, const unsigned char *d, long n, long pos, int m, long total)
{
	int clear = 1 << m, next = clear + 2, size = m + 1, prev = -1, first = 0, bits = 0, blk = 0, k;
	unsigned long acc = 0;
	long out = 0, x = 0, w = z->w;
	unsigned short *pre = z->pre;
	unsigned char *suf = z->suf, *stk = z->stk, *cur = z->to;
	for (k = 0; k < clear; k++)
		suf[k] = (unsigned char) k;
	while (out < total) {
		int c, code, sp = 0;
		GIF_CODE(c, size);
		if (c == clear) {
			next = clear + 2;
			size = m + 1;
			prev = -1;
			continue;
		}
		if (c == clear + 1 || c > next || (prev < 0 && c > clear))
			return 0;
		if (prev < 0) {
			stk[sp++] = (unsigned char) (first = c);
		} else {
			if (c == next && next >= 4096)
				return 0;
			code = c;
			if (c == next) {
				stk[sp++] = (unsigned char) first;
				code = prev;
			}
			while (code >= clear) {
				stk[sp++] = suf[code];
				code = pre[code];
			}
			stk[sp++] = (unsigned char) (first = code);
			if (next < 4096) {
				pre[next] = (unsigned short) prev;
				suf[next] = (unsigned char) first;
				if (++next == 1 << size && size < 12)
					size++;
			}
		}
		prev = c;
		while (sp > 0 && out < total) {
			cur[x++] = stk[--sp];
			out++;
			if (x == w) {
				x = 0;
				if ((cur = gif_row(z, cur)) == NULL)
					return z->bad ? 0 : -1;
			}
		}
	}
	return 1;
}

/* 1 shown, -1 failed (*why), 0 libnsgif's */
static int gif_own(const unsigned char *d, long n, PIC *p, SCALER *sc, long max_px, int *why)
{
	long pos = 13, w, h, k;
	const unsigned char *pal = NULL;
	long npal = 0;
	int trans = -1, lace, m, r;
	GIF_LZW *z;
	unsigned char *to, *row;
	if (!pic_gif_own || n < 13 || memcmp(d, "GIF8", 4) != 0)
		return 0;
	w = gif_u16(d + 6);
	h = gif_u16(d + 8);
	if (w <= 0 || h <= 0 || w > max_px / h)
		return 0;
	if (d[10] & 0x80) {
		npal = 2L << (d[10] & 7);
		pal = d + 13;
		pos += 3 * npal;
	}
	/* to the first image, the transparent colour from its control */
	for (;;) {
		if (pos >= n)
			return 0;
		if (d[pos] == 0x2C)
			break;
		if (d[pos] != 0x21 || pos + 2 >= n)
			return 0;
		if (d[pos + 1] == 0xF9) {
			if (d[pos + 2] < 4 || pos + 6 >= n)
				return 0;
			trans = d[pos + 3] & 1 ? d[pos + 6] : -1;
		}
		pos += 2;
		do {
			if (pos >= n)
				return 0;
			k = d[pos];
			pos += 1 + k;
		} while (k != 0);
	}
	if (pos + 10 > n || gif_u16(d + pos + 1) != 0 || gif_u16(d + pos + 3) != 0 ||
	    gif_u16(d + pos + 5) != w || gif_u16(d + pos + 7) != h)
		return 0;
	lace = d[pos + 9] & 0x40;
	if (d[pos + 9] & 0x80) {
		npal = 2L << (d[pos + 9] & 7);
		pal = d + pos + 10;
		pos += 3 * npal;
	}
	pos += 10;
	if (pal == NULL || pos >= n)
		return 0;
	m = d[pos++];
	if (m < 2 || m > 8)
		return 0;
	if ((z = malloc(sizeof *z)) == NULL)
		return 0;
	/* only a row held (an 800 x 600 frame's 469 KB not), or an interlaced
	   frame's even rows; a frame libnsgif must decide found on the way,
	   the scaler and the picture then as they were */
	z->w = w;
	z->npal = npal;
	z->bad = 0;
	z->pal = pal;
	z->trans = trans;
	z->lace = lace;
	z->c1 = (h + 7) / 8;
	z->c2 = (h + 3) / 8;
	z->ev = (h + 1) / 2;
	z->ny = z->r = 0;
	if (trans < 0) {
		/* solid: no alpha to keep (the scaler writes none, NULL) */
		free(p->alpha);
		p->alpha = NULL;
	}
	to = malloc((size_t) (lace ? (z->ev + 1) * w : w));
	row = malloc((size_t) w * 4);
	if (to == NULL || row == NULL || !sc_init(sc, p, w, h)) {
		free(z);
		free(to);
		free(row);
		*why = PIC_MEMORY;
		return -1;
	}
	z->sc = sc;
	z->to = to;
	z->row = row;
	p->how = PIC_GIF;
	r = gif_decode(z, d, n, pos, m, w * h);
	/* an interlaced frame's even rows after its last odd one */
	if (r == 1 && lace && !gif_held(z, h))
		r = z->bad ? 0 : -1;
	free(z);
	free(to);
	free(row);
	if (r < 0) {
		*why = PIC_STOPPED;
		return -1;
	}
	if (r == 0) {
		/* libnsgif's after all: the scaler and the picture as pic_decode
		   left them (its alpha again, if a solid frame's was let go) */
		sc_free(sc);
		memset(sc, 0, sizeof *sc);
		if (p->alpha == NULL && (p->alpha = malloc((size_t) p->w * p->h)) == NULL) {
			*why = PIC_MEMORY;
			return -1;
		}
		memset(p->alpha, 0, (size_t) p->w * p->h);
		memset(p->px, 0, (size_t) p->w * p->h * 2);
		p->how = 0;
		return 0;
	}
	return 1;
}
#endif

#ifndef PIC_NO_PNG
/* ---------------------------------------------------------------- PNG on the DSP */
int pic_dsp_png = 1;
long pic_dsp_png_min = 65536L;

#ifdef DPNG_ON
static int dp_state;			/* 0: not checked yet, 1: checked, -1: the 68030 does it */
static int dp_off;			/* the check's 68030 decode */
static int dp_in_check;			/* dp_check's small pictures: the DSP all the same */


static int dp_check(void);


/* the 68030's rows where the DSP isn't taking them */
static int png_row_d(void *ud, long y, const unsigned char *rgba)
{
	(void) y;
	return sc_row(((DPNG *) ud)->s, rgba);
}

static int png_row_rgb_d(void *ud, long y, const unsigned char *rgb)
{
	(void) y;
	return sc_row_rgb(((DPNG *) ud)->s, rgb);
}

const char *pic_png_state(void)
{
	return pic_dsp == NULL || pic_dsp->put24 == NULL || dp_state < 0 ? "68030" : dp_state > 0 ? "DSP" : "-";
}

/* the last row's reply: its rows shown (as many as it made), or none */
static int dp_reply(DPNG *dp)
{
	SCALER *s = dp->s;
	long w = s->pic->w, dy;
	unsigned long hd;
	if (dp->dy1 > dp->dy0) {
		hd = pic_dsp->get16(s->pic->px + dp->dy0 * w, (int) w, 1, w);
		if (hd != 0 || pic_dsp_failed)
			return 0;
		memset(s->pic->alpha + dp->dy0 * w, 255, (size_t) w);
		for (dy = dp->dy0 + 1; dy < dp->dy1; dy++) {
			memcpy(s->pic->px + dy * w, s->pic->px + dp->dy0 * w, (size_t) w * 2);
			memset(s->pic->alpha + dy * w, 255, (size_t) w);
		}
	} else {
		unsigned short none;
		if (pic_dsp->get16(&none, 0, 0, 0) != 1 || pic_dsp_failed)
			return 0;
	}
	dp->dy0 = dp->dy1 = 0;
	return 1;
}

/* the DSP's start: its tables, the picture's maps, ROWS; 0 the 68030's
   way (the DSP couldn't be had, or the picture isn't one for it) */
static int dp_begin(DPNG *dp)
{
	SCALER *s = dp->s;
	long w = s->pic->w, h = s->pic->h, sw = s->sw, x, nt;
	unsigned long *t;
	int got;
	/* a picture under pic_dsp_png_min pixels the 68030's: the DSP's start and the
	   check cost more than it saves there (EMail's viewer on a stock
	   Falcon, 13 Dec 2026: 64 x 48 +31 %, 160 x 120 +13 %, 320 x 240 -11 %) */
	if ((long) s->sw * s->sh < pic_dsp_png_min && !dp_in_check)
		return 0;
	if (dp_state == 0 && !dp_off && pic_dsp != NULL && pic_dsp->put24 != NULL && pic_dsp_png)
		dp_state = dp_check();
	if (pic_dsp == NULL || pic_dsp->put24 == NULL || !pic_dsp_png || dp_off || dp_state < 0 || s->row != NULL ||
	    sw > DP_SWMAX || w > DP_DWMAX || sw < 1)
		return 0;
	/* the scaler's start (sc_row_rgb's first row): solid; scaled, its
	   16-bit sums or not at all here */
	s->solid = 1;
	if (sw != w || s->sh != h) {
		s->s16 = sc_16(s);
		if (!s->s16)
			return 0;
	} else {
		/* the same size: each pixel its own sum of one */
		s->down_x = 0;
		s->maxcw = 1;
		if (s->cw == NULL && (s->cw = calloc((size_t) w + 1, sizeof *s->cw)) == NULL)
			return 0;
		for (x = 0; x < w; x++) {
			s->cw[x] = 1;
			s->xmap[x] = (short) x;
		}
	}
	nt = s->down_x ? sw : w;
	t = malloc((size_t) (nt > 258 ? nt : 258) * sizeof *t + 8 * sizeof *t);
	if (t == NULL)
		return 0;
	got = pic_dsp->begin(PIC_DSP_PNG);
	if (!got) {
		free(t);
		return 0;
	}
	pic_dsp_failed = 0;
	if (got == 1) {
		/* the program's tables: the divisors, the 5-6-5 bits */
		long n;
		t[0] = DP_LOADX;
		t[1] = DP_KR;
		t[2] = 258;
		for (n = 0; n < 258; n++)
			t[3 + n] = n < 2 ? 0x7fffffUL : (unsigned long) ((65536L + n / 2) / n) << 7;
		pic_dsp->put(t, 3 + 258);
		t[0] = DP_LOADY;
		t[1] = DP_TR;
		t[2] = 768;
		pic_dsp->put(t, 3);
		for (n = 0; n < 256; n++)
			t[n] = (unsigned long) (n & 0xF8) << 8;
		pic_dsp->put(t, 256);
		for (n = 0; n < 256; n++)
			t[n] = (unsigned long) (n & 0xFC) << 3;
		pic_dsp->put(t, 256);
		for (n = 0; n < 256; n++)
			t[n] = (unsigned long) n >> 3;
		pic_dsp->put(t, 256);
	}
	/* the columns: shrinking, each source column's sums (their place);
	   else each column shown's source */
	t[0] = DP_LOADY;
	t[1] = DP_T;
	t[2] = (unsigned long) nt;
	pic_dsp->put(t, 3);
	for (x = 0; x < nt; x++)
		t[x] = s->down_x ? DP_S + 3UL * (unsigned long) s->xmap[x] : (unsigned long) s->xmap[x];
	pic_dsp->put(t, nt);
	t[0] = DP_LOADY;
	t[1] = DP_CW;
	t[2] = (unsigned long) w;
	pic_dsp->put(t, 3);
	for (x = 0; x < w; x++)
		t[x] = DP_KT2 + (unsigned long) s->cw[x];
	pic_dsp->put(t, w);
	t[0] = DP_ROWS;
	t[1] = (unsigned long) sw;
	t[2] = (unsigned long) w;
	t[3] = (unsigned long) s->sh;
	t[4] = (unsigned long) s->down_x;
	t[5] = (unsigned long) s->maxcw;
	pic_dsp->put(t, 6);
	free(t);
	if (pic_dsp_failed) {
		pic_dsp->end(0);
		return 0;
	}
	dp->on = 1;
	dp->dy0 = dp->dy1 = 0;
	return 1;
}

/* png.c's raw rows: -1 the start, else the row before's reply, then row
   y (its filter, its bytes) to the DSP with what is done after it
   (sc_rows' way) */
static int png_raw(void *ud, long y, const unsigned char *fr)
{
	DPNG *dp = ud;
	SCALER *s = dp->s;
	unsigned long hd;
	long dy0 = 0, dy1 = 0;
	if (y < 0)
		return dp_begin(dp);
	if (pic_poll != NULL && ++s->polls >= pic_scale_poll_rows) {
		s->polls = 0;
		if (!pic_poll())
			return 0;
	}
	/* what this row makes (sc_rows) */
	hd = fr[0];
	if (s->down_y) {
		long dy = s->y + 1 < s->sh ? centre(s->y + 1, s->sh, s->pic->h) : -1;
		if (dy != s->dy) {
			hd |= 0x100;
			dy0 = s->dy;
			dy1 = s->dy + 1;
			s->dy = dy;
		}
	} else {
		dy0 = first_shown(s->y, s->sh, s->pic->h);
		dy1 = first_shown(s->y + 1, s->sh, s->pic->h);
		hd |= dy1 > dy0 ? 0x100 : 0x200;
	}
	s->y++;
	/* the row before's reply first: the DSP has done it while this row
	   was inflated, and the ring then holds one row at most (two would
	   be ambiguous: a narrow picture's next row could come in whole
	   before the DSP looked) */
	if (y > 0 && !dp_reply(dp)) {
		dp->failed = 1;
		return 0;
	}
	pic_dsp->put(&hd, 1);
	pic_dsp->put24(fr + 1, s->sw);
	if (pic_dsp_failed) {
		dp->failed = 1;
		return 0;
	}
	dp->dy0 = dy0;
	dp->dy1 = dy1;
	return 1;
}

/* the job's end: the last row's reply, the DSP let go; 1 all made */
static int dp_end(DPNG *dp, int r)
{
	int ok = 0;
	if (!dp->on)
		return 0;
	dp->on = 0;
	if (r == PNG_OK && !pic_dsp_failed)
		ok = dp_reply(dp);
	pic_dsp->end(ok);
	if (pic_dsp_failed || dp->failed)
		dp_state = -1;
	return ok;
}

/* the check, the first time: a known picture (every filter, colours
   across the cube) as a PNG of stored blocks, decoded on both at its size,
   shrunk and enlarged: the same pixels to the bit: 1; 0 not (-1 for the
   state) */
static void dp_be32(unsigned char *o, unsigned long v)
{
	o[0] = (unsigned char) (v >> 24);
	o[1] = (unsigned char) (v >> 16);
	o[2] = (unsigned char) (v >> 8);
	o[3] = (unsigned char) v;
}

static int dp_check(void)
{
	enum { CW_ = 29, CH_ = 11, RB_ = 1 + CW_ * 3, RAW_ = CH_ * RB_ };
	static const int sizes[3][2] = { { CW_, CH_ }, { 9, 4 }, { 41, 17 } };
	unsigned char *f = malloc(8 + 25 + 12 + 2 + 5 + RAW_ + 4 + 12);
	unsigned char *o, *z;
	unsigned long a1 = 1, a2 = 0;
	long len, i;
	int x, y, k, same = 1;
	if (f == NULL)
		return 0;
	memcpy(f, "\x89PNG\r\n\x1a\n", 8);
	o = f + 8;
	dp_be32(o, 13);
	memcpy(o + 4, "IHDR", 4);
	dp_be32(o + 8, CW_);
	dp_be32(o + 12, CH_);
	o[16] = 8;		/* 8 bits, R G B, not interlaced */
	o[17] = 2;
	o[18] = o[19] = o[20] = 0;
	dp_be32(o + 21, 0);
	o += 25;
	len = 2 + 5 + RAW_ + 4;
	dp_be32(o, (unsigned long) len);
	memcpy(o + 4, "IDAT", 4);
	z = o + 8;
	z[0] = 0x78;
	z[1] = 0x01;
	z[2] = 1;		/* one stored block, the last */
	z[3] = (unsigned char) RAW_;
	z[4] = (unsigned char) (RAW_ >> 8);
	z[5] = (unsigned char) ~z[3];
	z[6] = (unsigned char) ~z[4];
	o = z + 7;
	for (y = 0; y < CH_; y++) {
		*o++ = (unsigned char) (y % 5);
		for (x = 0; x < CW_ * 3; x++)
			*o++ = (unsigned char) ((x * 37 + y * 91 + (x * y) % 7 * 50) & 255);
	}
	for (i = 0; i < RAW_; i++) {
		a1 = (a1 + z[7 + i]) % 65521;
		a2 = (a2 + a1) % 65521;
	}
	dp_be32(o, a2 << 16 | a1);
	o += 4;
	dp_be32(o, 0);		/* (the CRC, not read) */
	o += 4;
	dp_be32(o, 0);
	memcpy(o + 4, "IEND", 4);
	dp_be32(o + 8, 0);
	o += 12;
	len = o - f;
	dp_state = 1;		/* (for the DSP's decode) */
	dp_in_check = 1;
	for (k = 0; k < 3 && same; k++) {
		int why;
		PIC *a, *b;
		a = pic_decode(f, len, sizes[k][0], sizes[k][1], 1L << 20, &why);
		same = a != NULL && dp_state > 0;
		dp_off = 1;
		b = pic_decode(f, len, sizes[k][0], sizes[k][1], 1L << 20, &why);
		dp_off = 0;
		if (same)
			same = b != NULL && a->alpha == NULL && b->alpha == NULL &&
			       memcmp(a->px, b->px, (size_t) a->w * a->h * 2) == 0;
		pic_free(a);
		pic_free(b);
	}
	dp_in_check = 0;
	free(f);
	return same ? 1 : -1;
}
#else
const char *pic_png_state(void)
{
	return "68030";
}
#endif
#endif /* PIC_NO_PNG */

#if defined(PIC_LIBJPEG) || defined(PIC_TJPGD_DSP)
/* (last in the file: the apps link with --gc-sections) the DSP's check's
   turn: the program's poll, its stop held for after the check */
static int dsp_check_poll(void)
{
	if (dsp_check_was != NULL && !dsp_check_was())
		dsp_check_stop = 1;
	return 1;
}
#endif
