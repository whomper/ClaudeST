/* SPDX-License-Identifier: GPL-2.0-or-later AND MIT
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * qr.c - QR codes (qr.h): byte mode, error correction level M, versions 1
 * to 10. Ported from Project Nayuki's QR Code generator library, its C
 * version (github.com/nayuki/QR-Code-generator, c/qrcodegen.c at 9a217d4),
 * cut to what a short sign-in token needs and made for the 68000:
 * - no multiply or divide in a loop (no __mulsi3 or *di3 is called at all:
 *   tests/qr checks): the field's products from log and antilog tables, the
 *   versions' block lengths from tables, a module's place by shifts (a row
 *   is QR_ROW bytes, not size bits), each mask a pattern of 12 rows of 24
 *   modules worked out once with counters and laid over the code a byte at
 *   a time;
 * - no float, no long long, no malloc, no static data but the constant
 *   tables: everything in the caller's QR_BUF bytes and a few on the stack.
 * The codes are Nayuki's own, module for module, the mask chosen by the same
 * penalty (tests/qr checks against python's qrcode and qrcodegen, and reads
 * them back with zbarimg).
 *
 * Nayuki's notice, which covers the parts ported from it:
 *
 * QR Code generator library (C)
 *
 * Copyright (c) Project Nayuki. (MIT License)
 * https://www.nayuki.io/page/qr-code-generator-library
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 * - The above copyright notice and this permission notice shall be included in
 *   all copies or substantial portions of the Software.
 * - The Software is provided "as is", without warranty of any kind, express or
 *   implied, including but not limited to the warranties of merchantability,
 *   fitness for a particular purpose and noninfringement. In no event shall the
 *   authors or copyright holders be liable for any claim, damages or other
 *   liability, whether in an action of contract, tort or otherwise, arising from,
 *   out of or in connection with the Software or the use or other dealings in the
 *   Software.
 */
#include "qr.h"

#define MAP	(QR_MAX_SIZE * QR_ROW)	/* one bitmap of modules: 456 bytes */

/* level M, versions 1 to 10 (index version - 1): the most bytes it takes, its
   data codewords, all its codewords, the ECC codewords of a block, the
   blocks, how many of them are short and a short block's data codewords
   (Nayuki's tables and getNumRawDataModules, worked out) */
static const unsigned char v_cap[10]    = { 14, 26, 42, 62, 84, 106, 122, 152, 180, 213 };
static const unsigned char v_data[10]   = { 16, 28, 44, 64, 86, 108, 124, 154, 182, 216 };
static const unsigned short v_raw[10]   = { 26, 44, 70, 100, 134, 172, 196, 242, 292, 346 };
static const unsigned char v_ecc[10]    = { 10, 16, 26, 18, 24, 16, 18, 22, 22, 26 };
static const unsigned char v_blocks[10] = { 1, 1, 1, 2, 2, 4, 4, 4, 5, 5 };
static const unsigned char v_short[10]  = { 1, 1, 1, 2, 2, 4, 4, 2, 3, 4 };
static const unsigned char v_slen[10]   = { 16, 28, 44, 32, 43, 27, 31, 38, 36, 43 };
/* its modules, size x size (a sum in a loop is made a multiply by GCC) */
static const unsigned short v_area[10]  = { 441, 625, 841, 1089, 1369, 1681, 2025, 2401, 2809, 3249 };

#define ECC_MAX 26

/* GF(2^8) modulo 0x11D: gf_exp[i] is 2^i, gf_log its inverse (gf_log[0] unused) */
static const unsigned char gf_exp[256] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1d, 0x3a, 0x74, 0xe8,
	0xcd, 0x87, 0x13, 0x26, 0x4c, 0x98, 0x2d, 0x5a, 0xb4, 0x75, 0xea, 0xc9,
	0x8f, 0x03, 0x06, 0x0c, 0x18, 0x30, 0x60, 0xc0, 0x9d, 0x27, 0x4e, 0x9c,
	0x25, 0x4a, 0x94, 0x35, 0x6a, 0xd4, 0xb5, 0x77, 0xee, 0xc1, 0x9f, 0x23,
	0x46, 0x8c, 0x05, 0x0a, 0x14, 0x28, 0x50, 0xa0, 0x5d, 0xba, 0x69, 0xd2,
	0xb9, 0x6f, 0xde, 0xa1, 0x5f, 0xbe, 0x61, 0xc2, 0x99, 0x2f, 0x5e, 0xbc,
	0x65, 0xca, 0x89, 0x0f, 0x1e, 0x3c, 0x78, 0xf0, 0xfd, 0xe7, 0xd3, 0xbb,
	0x6b, 0xd6, 0xb1, 0x7f, 0xfe, 0xe1, 0xdf, 0xa3, 0x5b, 0xb6, 0x71, 0xe2,
	0xd9, 0xaf, 0x43, 0x86, 0x11, 0x22, 0x44, 0x88, 0x0d, 0x1a, 0x34, 0x68,
	0xd0, 0xbd, 0x67, 0xce, 0x81, 0x1f, 0x3e, 0x7c, 0xf8, 0xed, 0xc7, 0x93,
	0x3b, 0x76, 0xec, 0xc5, 0x97, 0x33, 0x66, 0xcc, 0x85, 0x17, 0x2e, 0x5c,
	0xb8, 0x6d, 0xda, 0xa9, 0x4f, 0x9e, 0x21, 0x42, 0x84, 0x15, 0x2a, 0x54,
	0xa8, 0x4d, 0x9a, 0x29, 0x52, 0xa4, 0x55, 0xaa, 0x49, 0x92, 0x39, 0x72,
	0xe4, 0xd5, 0xb7, 0x73, 0xe6, 0xd1, 0xbf, 0x63, 0xc6, 0x91, 0x3f, 0x7e,
	0xfc, 0xe5, 0xd7, 0xb3, 0x7b, 0xf6, 0xf1, 0xff, 0xe3, 0xdb, 0xab, 0x4b,
	0x96, 0x31, 0x62, 0xc4, 0x95, 0x37, 0x6e, 0xdc, 0xa5, 0x57, 0xae, 0x41,
	0x82, 0x19, 0x32, 0x64, 0xc8, 0x8d, 0x07, 0x0e, 0x1c, 0x38, 0x70, 0xe0,
	0xdd, 0xa7, 0x53, 0xa6, 0x51, 0xa2, 0x59, 0xb2, 0x79, 0xf2, 0xf9, 0xef,
	0xc3, 0x9b, 0x2b, 0x56, 0xac, 0x45, 0x8a, 0x09, 0x12, 0x24, 0x48, 0x90,
	0x3d, 0x7a, 0xf4, 0xf5, 0xf7, 0xf3, 0xfb, 0xeb, 0xcb, 0x8b, 0x0b, 0x16,
	0x2c, 0x58, 0xb0, 0x7d, 0xfa, 0xe9, 0xcf, 0x83, 0x1b, 0x36, 0x6c, 0xd8,
	0xad, 0x47, 0x8e, 0x01,
};

static const unsigned char gf_log[256] = {
	0x00, 0x00, 0x01, 0x19, 0x02, 0x32, 0x1a, 0xc6, 0x03, 0xdf, 0x33, 0xee,
	0x1b, 0x68, 0xc7, 0x4b, 0x04, 0x64, 0xe0, 0x0e, 0x34, 0x8d, 0xef, 0x81,
	0x1c, 0xc1, 0x69, 0xf8, 0xc8, 0x08, 0x4c, 0x71, 0x05, 0x8a, 0x65, 0x2f,
	0xe1, 0x24, 0x0f, 0x21, 0x35, 0x93, 0x8e, 0xda, 0xf0, 0x12, 0x82, 0x45,
	0x1d, 0xb5, 0xc2, 0x7d, 0x6a, 0x27, 0xf9, 0xb9, 0xc9, 0x9a, 0x09, 0x78,
	0x4d, 0xe4, 0x72, 0xa6, 0x06, 0xbf, 0x8b, 0x62, 0x66, 0xdd, 0x30, 0xfd,
	0xe2, 0x98, 0x25, 0xb3, 0x10, 0x91, 0x22, 0x88, 0x36, 0xd0, 0x94, 0xce,
	0x8f, 0x96, 0xdb, 0xbd, 0xf1, 0xd2, 0x13, 0x5c, 0x83, 0x38, 0x46, 0x40,
	0x1e, 0x42, 0xb6, 0xa3, 0xc3, 0x48, 0x7e, 0x6e, 0x6b, 0x3a, 0x28, 0x54,
	0xfa, 0x85, 0xba, 0x3d, 0xca, 0x5e, 0x9b, 0x9f, 0x0a, 0x15, 0x79, 0x2b,
	0x4e, 0xd4, 0xe5, 0xac, 0x73, 0xf3, 0xa7, 0x57, 0x07, 0x70, 0xc0, 0xf7,
	0x8c, 0x80, 0x63, 0x0d, 0x67, 0x4a, 0xde, 0xed, 0x31, 0xc5, 0xfe, 0x18,
	0xe3, 0xa5, 0x99, 0x77, 0x26, 0xb8, 0xb4, 0x7c, 0x11, 0x44, 0x92, 0xd9,
	0x23, 0x20, 0x89, 0x2e, 0x37, 0x3f, 0xd1, 0x5b, 0x95, 0xbc, 0xcf, 0xcd,
	0x90, 0x87, 0x97, 0xb2, 0xdc, 0xfc, 0xbe, 0x61, 0xf2, 0x56, 0xd3, 0xab,
	0x14, 0x2a, 0x5d, 0x9e, 0x84, 0x3c, 0x39, 0x53, 0x47, 0x6d, 0x41, 0xa2,
	0x1f, 0x2d, 0x43, 0xd8, 0xb7, 0x7b, 0xa4, 0x76, 0xc4, 0x17, 0x49, 0xec,
	0x7f, 0x0c, 0x6f, 0xf6, 0x6c, 0xa1, 0x3b, 0x52, 0x29, 0x9d, 0x55, 0xaa,
	0xfb, 0x60, 0x86, 0xb1, 0xbb, 0xcc, 0x3e, 0x5a, 0xcb, 0x59, 0x5f, 0xb0,
	0x9c, 0xa9, 0xa0, 0x51, 0x0b, 0xf5, 0x16, 0xeb, 0x7a, 0x75, 0x2c, 0xd7,
	0x4f, 0xae, 0xd5, 0xe9, 0xe6, 0xe7, 0xad, 0xe8, 0x74, 0xd6, 0xf4, 0xea,
	0xa8, 0x50, 0x58, 0xaf,
};
/* x * y mod 3 for x and y in 0..2, at [y * 4 + x] */
static const unsigned char mul3[12] = { 0, 0, 0, 0,  0, 1, 2, 0,  0, 2, 1, 0 };

static unsigned char gf_mul(unsigned char x, unsigned char y)
{
	unsigned short s;
	if (!x || !y)
		return 0;
	s = (unsigned short)(gf_log[x] + gf_log[y]);
	if (s >= 255)
		s -= 255;
	return gf_exp[s];
}

static int get(const unsigned char *m, int x, int y)
{
	return (m[(y << 3) + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static void set(unsigned char *m, int x, int y, int dark)
{
	unsigned char *p = m + (y << 3) + (x >> 3), b = (unsigned char)(0x80 >> (x & 7));
	if (dark)
		*p |= b;
	else
		*p &= (unsigned char)~b;
}

static void set_in(unsigned char *m, int size, int x, int y, int dark)
{
	if (x >= 0 && x < size && y >= 0 && y < size)
		set(m, x, y, dark);
}

static void fill_rect(unsigned char *m, int left, int top, int w, int h)
{
	int dx, dy;
	for (dy = 0; dy < h; dy++)
		for (dx = 0; dx < w; dx++)
			set(m, left + dx, top + dy, 1);
}

/* the alignment patterns' centres on each axis; how many (0, 2 or 3) */
static int align_pos(int ver, int size, unsigned char pos[3])
{
	if (ver == 1)
		return 0;
	pos[0] = 6;
	if (ver < 7) {
		pos[1] = (unsigned char)(size - 7);
		return 2;
	}
	pos[2] = (unsigned char)(size - 7);
	pos[1] = (unsigned char)((6 + size - 7) >> 1);
	return 3;
}

/* Nayuki's initializeFunctionModules: all light, every function module dark */
static void init_function(unsigned char *m, int ver, int size)
{
	unsigned char pos[3];
	int i, j, n;
	for (i = 0; i < MAP; i++)
		m[i] = 0;
	fill_rect(m, 6, 0, 1, size);
	fill_rect(m, 0, 6, size, 1);
	fill_rect(m, 0, 0, 9, 9);
	fill_rect(m, size - 8, 0, 8, 9);
	fill_rect(m, 0, size - 8, 9, 8);
	n = align_pos(ver, size, pos);
	for (i = 0; i < n; i++)
		for (j = 0; j < n; j++)
			if (!((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)))
				fill_rect(m, pos[i] - 2, pos[j] - 2, 5, 5);
	if (ver >= 7) {
		fill_rect(m, size - 11, 0, 3, 6);
		fill_rect(m, 0, size - 11, 6, 3);
	}
}

/* Nayuki's drawLightFunctionModules: the light function modules, the version blocks */
static void draw_light(unsigned char *m, int ver, int size)
{
	unsigned char pos[3];
	int i, j, n, dx, dy;
	for (i = 7; i < size - 7; i += 2) {
		set(m, 6, i, 0);
		set(m, i, 6, 0);
	}
	for (dy = -4; dy <= 4; dy++)
		for (dx = -4; dx <= 4; dx++) {
			int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, dist = ax > ay ? ax : ay;
			if (dist == 2 || dist == 4) {
				set_in(m, size, 3 + dx, 3 + dy, 0);
				set_in(m, size, size - 4 + dx, 3 + dy, 0);
				set_in(m, size, 3 + dx, size - 4 + dy, 0);
			}
		}
	n = align_pos(ver, size, pos);
	for (i = 0; i < n; i++)
		for (j = 0; j < n; j++) {
			if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))
				continue;
			for (dy = -1; dy <= 1; dy++)
				for (dx = -1; dx <= 1; dx++)
					set(m, pos[i] + dx, pos[j] + dy, dx == 0 && dy == 0);
		}
	if (ver >= 7) {
		long bits;
		int rem = ver;
		for (i = 0; i < 12; i++)
			rem = (rem << 1) ^ ((rem >> 11) & 1 ? 0x1F25 : 0);
		bits = (long)ver << 12 | rem;
		for (i = 0; i < 6; i++)
			for (j = 0; j < 3; j++) {
				int k = size - 11 + j;
				set(m, k, i, (int)(bits & 1));
				set(m, i, k, (int)(bits & 1));
				bits >>= 1;
			}
	}
}

/* Nayuki's drawFormatBits, for level M */
static void draw_format(unsigned char *m, int size, int mask)
{
	int i, rem = mask, bits;
	for (i = 0; i < 10; i++)
		rem = (rem << 1) ^ ((rem >> 9) & 1 ? 0x537 : 0);
	bits = (mask << 10 | rem) ^ 0x5412;
	for (i = 0; i <= 5; i++)
		set(m, 8, i, (bits >> i) & 1);
	set(m, 8, 7, (bits >> 6) & 1);
	set(m, 8, 8, (bits >> 7) & 1);
	set(m, 7, 8, (bits >> 8) & 1);
	for (i = 9; i < 15; i++)
		set(m, 14 - i, 8, (bits >> i) & 1);
	for (i = 0; i < 8; i++)
		set(m, size - 1 - i, 8, (bits >> i) & 1);
	for (i = 8; i < 15; i++)
		set(m, 8, size - 15 + i, (bits >> i) & 1);
	set(m, 8, size - 8, 1);
}

/* Nayuki's drawCodewords: the zigzag from the bottom right */
static void draw_codewords(unsigned char *m, int size, const unsigned char *cw, int nbits)
{
	int right, vert, j, i = 0;
	for (right = size - 1; right >= 1; right -= 2) {
		int upward;
		if (right == 6)
			right = 5;
		upward = ((right + 1) & 2) == 0;
		for (vert = 0; vert < size; vert++)
			for (j = 0; j < 2; j++) {
				int x = right - j, y = upward ? size - 1 - vert : vert;
				if (!get(m, x, y) && i < nbits) {
					set(m, x, y, (cw[i >> 3] >> (7 - (i & 7))) & 1);
					i++;
				}
			}
	}
}

/* Nayuki's addEccAndInterleave: data[0 .. v_data) in, data past it as
   scratch; the codewords into out */
static void ecc_interleave(unsigned char *data, int v, unsigned char *out)
{
	unsigned char gen[ECC_MAX], glog[ECC_MAX];
	int nblocks = v_blocks[v], elen = v_ecc[v], dlen = v_data[v];
	int nshort = v_short[v], slen = v_slen[v];
	int i, j, k;
	unsigned char root = 1, *ecc = data + dlen;
	const unsigned char *dat = data;

	/* the divisor: (x - r^0)(x - r^1)...(x - r^(elen-1)), r = 2, its top term dropped */
	for (j = 0; j < elen; j++)
		gen[j] = 0;
	gen[elen - 1] = 1;
	for (i = 0; i < elen; i++) {
		for (j = 0; j < elen; j++) {
			gen[j] = gf_mul(gen[j], root);
			if (j + 1 < elen)
				gen[j] ^= gen[j + 1];
		}
		root = gf_mul(root, 2);
	}
	for (j = 0; j < elen; j++)
		glog[j] = gf_log[gen[j]];

	for (i = 0; i < nblocks; i++) {
		int dl = slen + (i < nshort ? 0 : 1);
		/* the remainder of the block divided by the divisor */
		for (j = 0; j < elen; j++)
			ecc[j] = 0;
		for (j = 0; j < dl; j++) {
			unsigned char f = (unsigned char)(dat[j] ^ ecc[0]);
			for (k = 0; k < elen - 1; k++)
				ecc[k] = ecc[k + 1];
			ecc[elen - 1] = 0;
			if (f) {
				unsigned short lf = gf_log[f];
				for (k = 0; k < elen; k++)
					if (gen[k]) {
						unsigned short s = (unsigned short)(glog[k] + lf);
						if (s >= 255)
							s -= 255;
						ecc[k] ^= gf_exp[s];
					}
			}
		}
		for (j = 0, k = i; j < dl; j++, k += nblocks) {
			if (j == slen)
				k -= nshort;
			out[k] = dat[j];
		}
		for (j = 0, k = dlen + i; j < elen; j++, k += nblocks)
			out[k] = ecc[j];
		dat += dl;
	}
}

/* mask's pattern: 12 rows of 24 modules, 3 bytes a row (each mask repeats
   every 6 modules across and every 12 down) */
static void mask_pattern(int mask, unsigned char pat[36])
{
	int x, y, xm3, xd3, ym3 = 0;
	unsigned char *row = pat;
	for (x = 0; x < 36; x++)
		pat[x] = 0;
	for (y = 0; y < 12; y++, row += 3) {
		for (x = 0, xm3 = 0, xd3 = 0; x < 24; x++) {
			int s2 = (x + y) & 1, p2 = x & y & 1, p3 = mul3[(ym3 << 2) + xm3], inv;
			switch (mask) {
			case 0: inv = s2 == 0; break;
			case 1: inv = (y & 1) == 0; break;
			case 2: inv = xm3 == 0; break;
			case 3: inv = xm3 + ym3 == 0 || xm3 + ym3 == 3; break;
			case 4: inv = ((xd3 + (y >> 1)) & 1) == 0; break;
			case 5: inv = p2 + p3 == 0; break;
			case 6: inv = ((p2 + p3) & 1) == 0; break;
			default: inv = ((s2 + p3) & 1) == 0; break;
			}
			if (inv)
				row[x >> 3] |= (unsigned char)(0x80 >> (x & 7));
			if (++xm3 == 3) {
				xm3 = 0;
				xd3 ^= 1;
			}
		}
		if (++ym3 == 3)
			ym3 = 0;
	}
}

/* Nayuki's applyMask: the pattern over every module that isn't a function
   module (fm) and is inside the code (valid, a row's bytes); twice undoes it */
static void apply_mask(unsigned char *m, const unsigned char *fm, int size,
	const unsigned char pat[36], const unsigned char valid[QR_ROW])
{
	int y, i, py = 0, pi;
	for (y = 0; y < size; y++) {
		const unsigned char *row = pat + py;
		for (i = 0, pi = 0; i < QR_ROW; i++) {
			*m++ ^= (unsigned char)(row[pi] & valid[i] & ~*fm++);
			if (++pi == 3)
				pi = 0;
		}
		py += 3;
		if (py == 36)
			py = 0;
	}
}

/* a line's run history, empty (a loop: an initialiser is a memset call) */
static void hist_clear(int h[7])
{
	int i;
	for (i = 0; i < 7; i++)
		h[i] = 0;
}

/* Nayuki's finderPenaltyAddHistory */
static void hist_add(int run, int h[7], int size)
{
	int i;
	if (h[0] == 0)
		run += size;
	for (i = 6; i > 0; i--)
		h[i] = h[i - 1];
	h[0] = run;
}

/* Nayuki's finderPenaltyCountPatterns: 0, 1 or 2, times 40 */
static int hist_count(const int h[7])
{
	int n = h[1], n4 = n << 2, r = 0;
	if (n > 0 && h[2] == n && h[3] == n + n + n && h[4] == n && h[5] == n) {
		if (h[0] >= n4 && h[6] >= n)
			r += 40;
		if (h[6] >= n4 && h[0] >= n)
			r += 40;
	}
	return r;
}

/* Nayuki's finderPenaltyTerminateAndCount */
static int hist_end(int color, int run, int h[7], int size)
{
	if (color) {
		hist_add(run, h, size);
		run = 0;
	}
	hist_add(run + size, h, size);
	return hist_count(h);
}

/* Nayuki's getPenaltyScore; total is size x size */
static long penalty(const unsigned char *m, int size, long total)
{
	long r = 0, diff, acc;
	int x, y, dark = 0;
	for (y = 0; y < size; y++) {
		const unsigned char *p = m + (y << 3), *q = p + QR_ROW;
		int color = 0, run = 0, h[7];
		unsigned char b = 0x80;
		hist_clear(h);
		for (x = 0; x < size; x++) {
			int c = (*p & b) != 0;
			dark += c;
			if (c == color) {
				if (++run == 5)
					r += 3;
				else if (run > 5)
					r++;
			} else {
				hist_add(run, h, size);
				if (!color)
					r += hist_count(h);
				color = c;
				run = 1;
			}
			/* the 2 x 2 block with this module at its top left */
			if (y < size - 1 && x < size - 1) {
				unsigned char b1 = (unsigned char)(b >> 1);
				const unsigned char *p1 = p, *q1 = q;
				if (!b1) {
					b1 = 0x80;
					p1++;
					q1++;
				}
				if (c == ((*p1 & b1) != 0) && c == ((*q & b) != 0) && c == ((*q1 & b1) != 0))
					r += 3;
			}
			b >>= 1;
			if (!b) {
				b = 0x80;
				p++;
				q++;
			}
		}
		r += hist_end(color, run, h, size);
	}
	for (x = 0; x < size; x++) {
		const unsigned char *p = m + (x >> 3);
		unsigned char b = (unsigned char)(0x80 >> (x & 7));
		int color = 0, run = 0, h[7];
		hist_clear(h);
		for (y = 0; y < size; y++, p += QR_ROW) {
			int c = (*p & b) != 0;
			if (c == color) {
				if (++run == 5)
					r += 3;
				else if (run > 5)
					r++;
			} else {
				hist_add(run, h, size);
				if (!color)
					r += hist_count(h);
				color = c;
				run = 1;
			}
		}
		r += hist_end(color, run, h, size);
	}
	/* the balance: 10 for each whole 5% (or part) past 50% +- 5%: the
	   smallest k with |20 dark - 10 total| <= (k + 1) total, by adding */
	diff = ((long)dark << 4) + ((long)dark << 2) - (total << 3) - (total << 1);
	if (diff < 0)
		diff = -diff;
	for (acc = total; acc < diff; acc += total)
		r += 10;
	return r;
}

int qr_encode(const unsigned char *data, int len, unsigned char *modules, int *size)
{
	unsigned char *fm = modules + MAP, *cw = fm + MAP, *d = fm;
	unsigned char pat[36], valid[QR_ROW];
	int v, n, i, sz, best = 0;
	long low = 0;

	if (len < 0 || len > QR_MAX_LEN)
		return -1;
	for (v = 0; len > v_cap[v]; v++)
		;
	sz = 21 + (v << 2);

	/* the data codewords: mode 0100, the count (8 bits, 16 from version 10),
	   the bytes, the terminator: a nibble at a time, a whole number of bytes
	   then; padded with 0xEC and 0x11 */
	d[0] = (unsigned char)(0x40 | (v >= 9 ? len >> 12 : len >> 4));
	n = 1;
	if (v >= 9)
		d[n++] = (unsigned char)(len >> 4);
	d[n] = (unsigned char)(len << 4);
	for (i = 0; i < len; i++) {
		d[n++] |= (unsigned char)(data[i] >> 4);
		d[n] = (unsigned char)(data[i] << 4);
	}
	n++;
	for (i = 0; n < v_data[v]; i ^= 1)
		d[n++] = i ? 0x11 : 0xEC;

	ecc_interleave(d, v, cw);
	init_function(modules, v + 1, sz);
	draw_codewords(modules, sz, cw, v_raw[v] << 3);
	draw_light(modules, v + 1, sz);
	init_function(fm, v + 1, sz);

	for (i = 0, n = sz; i < QR_ROW; i++, n -= 8)
		valid[i] = (unsigned char)(n >= 8 ? 0xFF : n <= 0 ? 0 : 0xFF00 >> n);
	for (i = 0; i < 8; i++) {
		long p;
		mask_pattern(i, pat);
		apply_mask(modules, fm, sz, pat, valid);
		draw_format(modules, sz, i);
		p = penalty(modules, sz, v_area[v]);
		if (i == 0 || p < low) {
			best = i;
			low = p;
		}
		apply_mask(modules, fm, sz, pat, valid);
	}
	mask_pattern(best, pat);
	apply_mask(modules, fm, sz, pat, valid);
	draw_format(modules, sz, best);
	*size = sz;
	return 0;
}

int qr_module(const unsigned char *modules, int size, int x, int y)
{
	if (x < 0 || y < 0 || x >= size || y >= size)
		return 0;
	return get(modules, x, y);
}
