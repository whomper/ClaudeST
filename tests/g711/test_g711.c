/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_g711.c - src/g711.c's tables: each of the 256 codes against G.711's
 * formula (as FFmpeg's pcm_mulaw and pcm_alaw decode), then a tone FFmpeg
 * encoded (-f mulaw, -f alaw) decoded by the tables, byte for byte as
 * FFmpeg decodes the same codes (its s16le). test_g711 [UCODES USAMPLES ACODES ASAMPLES]
 */
#include <stdio.h>
#include <stdlib.h>

#include "g711.h"

static int fails, checks;

static int ulaw(int c)
{
	int u = ~c & 0xff, t = ((u & 0x0f) << 3) + 0x84;
	t <<= (u & 0x70) >> 4;
	return u & 0x80 ? 0x84 - t : t - 0x84;
}

static int alaw(int c)
{
	int a = c ^ 0x55, t = a & 0x0f, seg = (a & 0x70) >> 4;
	t = seg ? (t + t + 1 + 32) << (seg + 2) : (t + t + 1) << 3;
	return a & 0x80 ? t : -t;
}

static unsigned char *load(const char *p, long *n)
{
	FILE *f = fopen(p, "rb");
	unsigned char *b;
	if (!f) {
		printf("FAIL %s: not there\n", p);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	*n = ftell(f);
	rewind(f);
	b = malloc((size_t)*n + 1);
	if (!b || fread(b, 1, (size_t)*n, f) != (size_t)*n)
		exit(1);
	fclose(f);
	return b;
}

/* codes decoded by tab against FFmpeg's own decode of them (s16le) */
static void tone(const char *what, const short *tab, const char *codes, const char *pcm)
{
	long nc, np, i, bad = 0;
	unsigned char *c = load(codes, &nc), *s = load(pcm, &np);
	checks++;
	if (np != nc * 2) {
		printf("FAIL %s: %ld codes, %ld bytes of samples\n", what, nc, np);
		fails++;
		return;
	}
	for (i = 0; i < nc; i++)
		if (tab[c[i]] != (short)(s[2 * i] | s[2 * i + 1] << 8))
			bad++;
	if (bad || nc < 1000) {
		printf("FAIL %s: %ld of %ld samples otherwise than FFmpeg's\n", what, bad, nc);
		fails++;
	}
	free(c);
	free(s);
}

int main(int argc, char **argv)
{
	int c;
	for (c = 0; c < 256; c++) {
		checks += 2;
		if (g711_ulaw[c] != ulaw(c))
			printf("FAIL u-law %d: %d, want %d\n", c, g711_ulaw[c], ulaw(c)), fails++;
		if (g711_alaw[c] != alaw(c))
			printf("FAIL A-law %d: %d, want %d\n", c, g711_alaw[c], alaw(c)), fails++;
	}
	if (argc == 5) {
		tone("u-law tone", g711_ulaw, argv[1], argv[2]);
		tone("A-law tone", g711_alaw, argv[3], argv[4]);
	} else
		printf("(no FFmpeg tone: the formula alone)\n");
	printf("g711: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
