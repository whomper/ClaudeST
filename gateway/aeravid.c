/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * aeravid: EVideo's picture encoder on the Gateway (docs/DESIGN.md 3.5).
 * videogate.py feeds it the frames it has chosen to send, decoded and
 * scaled by ffmpeg; it reduces each to the Atari screen's own format with
 * an ordered dither and sends only the 16-pixel groups that changed by
 * more than the threshold, against what it has sent before (so a frame
 * videogate leaves out costs nothing: the next one carries the change).
 * The reduction and the runs are AERA-Atari's common/tests/vidbench
 * videnc.py's, computed the same way, so the same frames and palette give
 * the same bytes (video/test_aeravid.py checks it).
 *
 *   aeravid FORMAT W H [--pal FILE] [--merge B]
 *
 * FORMAT mono, st2, st4, f6, f8, tc16, c8. W a multiple of 16.
 * --pal FILE: the palette, N x (R, G, B) bytes; without it the palette is
 * chosen (a median cut) from the first frame and sent with it.
 *
 * In, on stdin, for each frame: an 8-byte head ("F", 0, u16 threshold x
 * 16, u32 time in ms, big-endian), then W x H x 3 bytes of RGB.
 * "Q" as a head's first byte ends it.
 * Out, on stdout: the stream's packets (DESIGN.md 3.2): a "P" packet
 * before the first frame where there is a palette, then a "V" packet for
 * every frame, written whole and flushed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

enum { F_MONO, F_ST2, F_ST4, F_F6, F_F8, F_TC16, F_C8 };
static const struct { const char *name; int planes, gbytes, pal, bits; } FMT[] = {
	{ "mono", 1, 2, 0, 0 },
	{ "st2", 2, 4, 4, 4 },
	{ "st4", 4, 8, 16, 4 },
	{ "f6", 6, 12, 64, 6 },
	{ "f8", 8, 16, 256, 6 },
	{ "tc16", 0, 32, 0, 0 },
	{ "c8", 0, 16, 64, 6 },
};

static int fmt, W, H, upr, gb, npal, merge = 4;
static uint8_t pal[256][3];
static uint8_t lut[32][32][32];
static float bayer[4][4];

static void die(const char *s)
{
	fprintf(stderr, "aeravid: %s\n", s);
	exit(2);
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v & 0xffff); }

/* videnc.py's nearest_lut: each cell of a 5-bit cube to its nearest pen
   (the first of equals) */
static void make_lut(void)
{
	int r, g, b, i;
	for (r = 0; r < 32; r++)
		for (g = 0; g < 32; g++)
			for (b = 0; b < 32; b++) {
				int cr = r * 255 / 31, cg = g * 255 / 31, cb = b * 255 / 31, best = 0;
				long bd = -1;
				for (i = 0; i < npal; i++) {
					long dr = cr - pal[i][0], dg = cg - pal[i][1], db = cb - pal[i][2];
					long d = dr * dr + dg * dg + db * db;
					if (bd < 0 || d < bd)
						bd = d, best = i;
				}
				lut[r][g][b] = (uint8_t)best;
			}
}

/* ---- the palette when none is given: a median cut of the first frame,
   then each colour at the hardware's bits a gun (videnc.py's rounding) ---- */
typedef struct { int lo, hi; } BOX;
static uint8_t *cut_px;
static int cut_ch;

static int by_ch(const void *a, const void *b)
{
	return ((const uint8_t *)a)[cut_ch] - ((const uint8_t *)b)[cut_ch];
}

static void median_cut(const uint8_t *rgb, long n)
{
	BOX box[256];
	int nb = 1, i, k;
	long step = n > 40000 ? n / 40000 : 1, m = 0;
	cut_px = malloc((size_t)(n / step + 1) * 3);
	if (!cut_px)
		die("no memory");
	for (i = 0; (long)i * step < n; i++, m++)
		memcpy(cut_px + m * 3, rgb + (long)i * step * 3, 3);
	box[0].lo = 0, box[0].hi = (int)m;
	while (nb < npal) {
		int best = -1, bch = 0, brange = 0;
		for (i = 0; i < nb; i++) {
			int c;
			if (box[i].hi - box[i].lo < 2)
				continue;
			for (c = 0; c < 3; c++) {
				int lo = 255, hi = 0, j;
				for (j = box[i].lo; j < box[i].hi; j++) {
					int v = cut_px[j * 3 + c];
					lo = v < lo ? v : lo;
					hi = v > hi ? v : hi;
				}
				if (hi - lo > brange)
					brange = hi - lo, best = i, bch = c;
			}
		}
		if (best < 0)
			break;
		cut_ch = bch;
		qsort(cut_px + box[best].lo * 3, (size_t)(box[best].hi - box[best].lo), 3, by_ch);
		box[nb].hi = box[best].hi;
		box[best].hi = box[nb].lo = (box[best].lo + box[best].hi) / 2;
		nb++;
	}
	for (i = 0; i < npal; i++) {
		long s[3] = { 0, 0, 0 }, c = 0;
		int j;
		if (i < nb)
			for (j = box[i].lo; j < box[i].hi; j++, c++)
				for (k = 0; k < 3; k++)
					s[k] += cut_px[j * 3 + k];
		for (k = 0; k < 3; k++) {
			int lv = (1 << FMT[fmt].bits) - 1;
			long v = c ? (s[k] + c / 2) / c : 0;
			/* np.round(v * lv / 255) * 255 // lv */
			double q = (double)v * lv / 255;
			long r = (long)q;
			if (q - r > 0.5 || (q - r == 0.5 && (r & 1)))
				r++;
			pal[i][k] = (uint8_t)(r * 255 / lv);
		}
	}
	free(cut_px);
}

/* ---- one frame reduced: palette indices, or RGB565 (videnc.py's reduce) ---- */
static uint16_t *px;		/* W x H */
static int16_t *rgb, *shown_rgb;	/* the frame's colours as the Atari shows them, and what it shows */
static uint8_t *gr, *shown;	/* the groups: this frame's, and the screen's */
static uint8_t *chg;

static void reduce(const uint8_t *in)
{
	int x, y;
	float spread = npal <= 16 ? 48.0f : 20.0f;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			const uint8_t *p = in + ((long)y * W + x) * 3;
			float b = bayer[y & 3][x & 3];
			long o = (long)y * W + x;
			if (fmt == F_MONO) {
				float g = (float)p[0] * 0.299f + (float)p[1] * 0.587f + (float)p[2] * 0.114f;
				px[o] = g + b * 255.0f < 128.0f;	/* 1 black */
			} else if (fmt == F_TC16) {
				int c[3], k;
				static const float m[3] = { 8.0f, 4.0f, 8.0f };
				for (k = 0; k < 3; k++) {
					float f = (float)p[k] + b * m[k];
					f = f < 0 ? 0 : f > 255 ? 255 : f;
					c[k] = (int)f;
				}
				px[o] = (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3));
			} else {
				int c[3], k;
				for (k = 0; k < 3; k++) {
					float f = (float)p[k] + b * spread;
					f = f < 0 ? 0 : f > 255 ? 255 : f;
					c[k] = (int)f >> 3;
				}
				px[o] = lut[c[0]][c[1]][c[2]];
			}
		}
}

static void colours(void)
{
	long i, n = (long)W * H;
	for (i = 0; i < n; i++) {
		int16_t *c = rgb + i * 3;
		unsigned v = px[i];
		if (fmt == F_MONO)
			c[0] = c[1] = c[2] = (int16_t)((1 - (int)v) * 255);
		else if (fmt == F_TC16) {
			c[0] = (int16_t)((v >> 11) * 255 / 31);
			c[1] = (int16_t)((v >> 5 & 63) * 255 / 63);
			c[2] = (int16_t)((v & 31) * 255 / 31);
		} else
			c[0] = pal[v][0], c[1] = pal[v][1], c[2] = pal[v][2];
	}
}

/* the screen's bytes, group by group: planes interleaved a word each
   (planar), 16 big-endian RGB565 words (tc16), or 16 pen bytes from 192 (c8) */
static void groups(void)
{
	int y, gx, i, p;
	for (y = 0; y < H; y++)
		for (gx = 0; gx < upr; gx++) {
			const uint16_t *s = px + (long)y * W + gx * 16;
			uint8_t *d = gr + ((long)y * upr + gx) * gb;
			if (fmt == F_TC16) {
				for (i = 0; i < 16; i++)
					put16(d + i * 2, s[i]);
			} else if (fmt == F_C8) {
				for (i = 0; i < 16; i++)
					d[i] = (uint8_t)(192 + s[i]);
			} else
				for (p = 0; p < FMT[fmt].planes; p++) {
					unsigned w = 0;
					for (i = 0; i < 16; i++)
						w |= (unsigned)(s[i] >> p & 1) << (15 - i);
					put16(d + p * 2, w);
				}
		}
}

static uint8_t *out;
static long outcap;

static void need(long n)
{
	if (n > outcap) {
		outcap = n * 2;
		out = realloc(out, (size_t)outcap);
		if (!out)
			die("no memory");
	}
}

static void packet(int type, int flags, const uint8_t *body, long n)
{
	uint8_t h[8];
	h[0] = (uint8_t)type, h[1] = (uint8_t)flags, h[2] = h[3] = 0;
	put32(h + 4, (uint32_t)n);
	if (fwrite(h, 1, 8, stdout) != 8 || fwrite(body, 1, (size_t)n, stdout) != (size_t)n)
		exit(1);
}

/* the runs of groups that changed (videnc.py's encode), as a "V" body:
   u32 time, u16 runs, then u16 skip, u16 count and the groups for each */
static long encode(uint32_t ms, double thresh, int first)
{
	long n = 6, pos = 0, nruns = 0;
	int y, x, k;
	need(6 + (long)H * upr * (gb + 4));
	for (y = 0; y < H; y++)
		for (x = 0; x < upr; x++) {
			long g = (long)y * upr + x;
			int c = 0;
			if (first || thresh <= 0)
				c = memcmp(gr + g * gb, shown + g * gb, (size_t)gb) != 0;
			else {
				long s = 0;
				for (k = 0; k < 48; k++) {
					long d = rgb[((long)y * W + x * 16) * 3 + k] - shown_rgb[((long)y * W + x * 16) * 3 + k];
					s += d < 0 ? -d : d;
				}
				c = (double)s / 48.0 > thresh;
			}
			chg[g] = (uint8_t)c;
		}
	for (y = 0; y < H; y++) {
		int x0 = -1, x1 = 0;
		for (x = 0; x <= upr; x++) {
			int c = x < upr && chg[(long)y * upr + x];
			if (c && x0 >= 0 && (x - x1) * gb <= merge) {
				x1 = x + 1;
				continue;
			}
			if ((c || x == upr) && x0 >= 0) {
				long lin = (long)y * upr + x0, cnt = x1 - x0;
				put16(out + n, (unsigned)(lin - pos));
				put16(out + n + 2, (unsigned)cnt);
				memcpy(out + n + 4, gr + lin * gb, (size_t)(cnt * gb));
				memcpy(shown + lin * gb, gr + lin * gb, (size_t)(cnt * gb));
				if (!first)
					for (k = x0 * 16; k < x1 * 16; k++)
						memcpy(shown_rgb + ((long)y * W + k) * 3, rgb + ((long)y * W + k) * 3, 6);
				n += 4 + cnt * gb;
				pos = (long)y * upr + x1;
				nruns++;
				x0 = -1;
			}
			if (c && x0 < 0)
				x0 = x, x1 = x + 1;
		}
	}
	if (first)
		memcpy(shown_rgb, rgb, (size_t)W * H * 3 * sizeof(int16_t));
	put32(out, ms);
	put16(out + 4, (unsigned)nruns);
	return n;
}

/* the lighter first (the sum of the guns; equal: the bytes, so the order is fixed) */
static int lighter_first(const void *a, const void *b)
{
	const uint8_t *p = a, *q = b;
	int d = (q[0] + q[1] + q[2]) - (p[0] + p[1] + p[2]);
	return d ? d : memcmp(p, q, 3);
}

int main(int argc, char **argv)
{
	int i, x, y, first = 1;
	const char *palf = 0;
	uint8_t *in;
	long fbytes;
	static const int B4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
	if (argc < 4)
		die("usage: aeravid FORMAT W H [--pal FILE] [--merge B]");
	for (fmt = 0; fmt < (int)(sizeof(FMT) / sizeof(FMT[0])); fmt++)
		if (!strcmp(argv[1], FMT[fmt].name))
			break;
	if (fmt == (int)(sizeof(FMT) / sizeof(FMT[0])))
		die("no such format");
	W = atoi(argv[2]);
	H = atoi(argv[3]);
	if (W < 16 || W > 1024 || W % 16 || H < 1 || H > 768)
		die("the size: W a multiple of 16 up to 1024, H up to 768");
	for (i = 4; i < argc; i++)
		if (!strcmp(argv[i], "--pal") && i + 1 < argc)
			palf = argv[++i];
		else if (!strcmp(argv[i], "--merge") && i + 1 < argc)
			merge = atoi(argv[++i]);
		else
			die("an argument it doesn't know");
	for (y = 0; y < 4; y++)
		for (x = 0; x < 4; x++)
			bayer[y][x] = ((float)B4[y][x] + 0.5f) / 16.0f - 0.5f;
	upr = W / 16;
	gb = FMT[fmt].gbytes;
	npal = FMT[fmt].pal;
	fbytes = (long)W * H * 3;
	in = malloc((size_t)fbytes);
	px = malloc((size_t)W * H * sizeof(uint16_t));
	rgb = malloc((size_t)W * H * 3 * sizeof(int16_t));
	shown_rgb = malloc((size_t)W * H * 3 * sizeof(int16_t));
	gr = malloc((size_t)H * upr * gb);
	shown = calloc((size_t)H * upr, (size_t)gb);
	chg = malloc((size_t)H * upr);
	if (!in || !px || !rgb || !shown_rgb || !gr || !shown || !chg)
		die("no memory");
	if (palf) {
		FILE *f = fopen(palf, "rb");
		if (!f || fread(pal, 3, (size_t)npal, f) != (size_t)npal)
			die("the palette file: N x 3 bytes");
		fclose(f);
	}
	for (;;) {
		uint8_t h[8];
		long n;
		if (fread(h, 1, 1, stdin) != 1 || h[0] == 'Q')
			break;
		if (h[0] != 'F' || fread(h + 1, 1, 7, stdin) != 7)
			die("a frame's head");
		if (fread(in, 1, (size_t)fbytes, stdin) != (size_t)fbytes)
			die("a frame cut short");
		if (first && npal) {
			uint8_t b[4 + 256 * 3];
			if (!palf) {
				/* (f6, c8: the last pen, 255, is black whatever is
				   set: TOS's VDI shows hardware register 255 as its
				   pen 1. The median cut has the other 63) */
				int last = fmt == F_F6 || fmt == F_C8;
				/* (st4: the first pen white and the last black,
				   the screen's pens 0 and 1, which the strip under
				   the picture is drawn in, black and white (decided
				   6 Dec 2026); the median cut has the other 14. st2
				   can't spare two of its 4: the lightest first and
				   the darkest last) */
				int bw = fmt == F_ST4;
				npal -= last + 2 * bw;
				median_cut(in, (long)W * H);
				npal += last + 2 * bw;
				if (bw) {
					memmove(pal[1], pal[0], (size_t)(npal - 2) * 3);
					pal[0][0] = pal[0][1] = pal[0][2] = 255;
				}
				if (last || bw)
					pal[npal - 1][0] = pal[npal - 1][1] = pal[npal - 1][2] = 0;
				if (fmt == F_ST2)
					qsort(pal, (size_t)npal, 3, lighter_first);
			}
			make_lut();
			put16(b, fmt == F_F6 || fmt == F_C8 ? 192 : 0);
			put16(b + 2, (unsigned)npal);
			memcpy(b + 4, pal, (size_t)npal * 3);
			packet('P', 0, b, 4 + npal * 3);
		}
		reduce(in);
		colours();
		groups();
		n = encode((uint32_t)h[4] << 24 | (uint32_t)h[5] << 16 | (uint32_t)h[6] << 8 | h[7],
			   (double)((unsigned)h[2] << 8 | h[3]) / 16.0, first);
		packet('V', first, out, n);
		fflush(stdout);
		first = 0;
	}
	free(in), free(px), free(rgb), free(shown_rgb), free(gr), free(shown), free(chg), free(out);
	return 0;
}
