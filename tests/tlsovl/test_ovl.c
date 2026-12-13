/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_ovl.c - src/ovl.c on the build machine. With TLS.OVL: loaded at
 * wherever malloc put it, every long its fixups name moved by that much
 * and nothing else changed, the BSS zeroed, TLS_OVL's table at the start.
 * Then fixup tables made by hand: the first offset split across pieces,
 * the 254-byte steps, and damaged ones refused (an odd step, a fixup past
 * the data, a file cut short). Then ovl_load_tail on files made here:
 * the bytes after the fixups (EWEBJS.OVL's imports) handed out whole and
 * in order, wherever the table ends in the pieces read, a tail refused
 * making the file damaged, and why a load failed (for good or for now).
 *
 *     test_ovl TLS.OVL
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plat.h"
#include "ovl.h"
#include "tlsovl.h"

void (*pf_idle)(void);
static int idles, fails;
static void idle(void) { idles++; }

static FILE *fh[4];

int pf_open(const char *path, int mode)
{
	int i;
	(void)mode;
	for (i = 0; i < 4; i++)
		if (!fh[i])
			return (fh[i] = fopen(path, "rb")) ? i : -1;
	return -1;
}
long pf_read(int h, void *buf, long n) { return (long)fread(buf, 1, (size_t)n, fh[h]); }
long pf_seek(int h, long off) { return fseek(fh[h], off, SEEK_SET) ? -1 : off; }
void pf_close(int h)
{
	if (h >= 0 && fh[h]) {
		fclose(fh[h]);
		fh[h] = 0;
	}
}

static void check(int ok, const char *what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static unsigned char *slurp(const char *path, long *n)
{
	FILE *f = fopen(path, "rb");
	unsigned char *d;
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	*n = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc((size_t)*n);
	if (fread(d, 1, (size_t)*n, f) != (size_t)*n) {
		free(d);
		d = 0;
	}
	fclose(f);
	return d;
}

static void real(const char *path)
{
	long n, taken, t, d, b, s, i, at, nfix = 0;
	unsigned char *file = slurp(path, &n), *img, *fixed, *fx;
	char err[120];
	if (!file) {
		check(0, "TLS.OVL read");
		return;
	}
	t = be32(file + 2), d = be32(file + 6), b = be32(file + 10), s = be32(file + 14);
	pf_idle = idle;
	img = ovl_load(path, &taken, err, sizeof(err));
	check(img != 0, img ? "TLS.OVL loaded" : err);
	if (!img)
		return;
	check(taken == t + d + b, "it holds text, data and BSS");
	check(idles == 1 && !fh[0], "pf_idle once, after the file was closed");
	/* the fixups again, here, to see that they and only they changed */
	fixed = calloc((size_t)(t + d), 1);
	fx = file + 28 + t + d + s;
	at = (long)be32(fx);
	if (at) {
		fixed[at] = 1;
		nfix++;
		for (fx += 4; *fx; fx++) {
			at += *fx == 1 ? 254 : *fx;
			if (*fx != 1) {
				fixed[at] = 1;
				nfix++;
			}
		}
	}
	for (i = 0; i < t + d; i++) {
		if (fixed[i]) {
			uint32_t want = be32(file + 28 + i) + (uint32_t)(uintptr_t)img;
			if (be32(img + i) != want)
				break;
			i += 3;
		} else if (img[i] != file[28 + i])
			break;
	}
	check(i >= t + d, "each fixup moved by where it landed, nothing else changed");
	for (i = 0; i < b && !img[t + d + i]; i++)
		;
	check(i == b, "the BSS zeroed");
	check(be32(img) == 0x544C534F && img[4] == 0 && img[5] == 1, "TLS_OVL's magic and major 1 at the start");
	check(nfix > 100, "it has fixups (the table's pointers)");
	printf("      text %ld, data %ld, bss %ld, %ld fixups, version %.7s\n", t, d, b, nfix, (char *)img + 8);
	free(fixed);
	free(img);
	free(file);
}

/* a fixup table fed in pieces of k bytes */
static int feed(unsigned char *img, long size, const unsigned char *tab, long n, long k)
{
	OVL_FIX f;
	long i;
	int r = 1;
	ovl_fix_start(&f, img, size);
	for (i = 0; i < n && r == 1; i += k)
		r = ovl_fix_feed(&f, tab + i, n - i < k ? n - i : k);
	return r;
}

static void made(void)
{
	unsigned char img[1024], tab[16];
	uint32_t base;
	int k, ok = 1;
	/* fixups at 2, 2 + 254 + 10 = 266 and 1000 (266 + 734: 2 x 254 + 226) */
	static const unsigned char good[] = { 0, 0, 0, 2, 1, 10, 1, 1, 226, 0 };
	for (k = 1; k <= 10; k++) {
		memset(img, 0, sizeof(img));
		img[5] = 7;
		ok &= feed(img, sizeof(img), good, sizeof(good), k) == 2;
		base = (uint32_t)(uintptr_t)img;
		ok &= be32(img + 2) == base + 7 && be32(img + 266) == base && be32(img + 1000) == base;
		ok &= be32(img + 6) == 0 && img[1] == 0;
	}
	check(ok, "a table fed a byte at a time and in bigger pieces");
	memcpy(tab, "\0\0\0\0", 4);
	check(feed(img, sizeof(img), tab, 4, 4) == 2, "no fixups (a first offset of 0)");
	memcpy(tab, "\0\0\0\2\3\0", 6);
	check(feed(img, sizeof(img), tab, 6, 6) == 0, "an odd step refused");
	memcpy(tab, "\0\0\x03\xfe\0", 5);
	check(feed(img, sizeof(img), tab, 5, 5) == 0, "a fixup past the image refused");
	memcpy(tab, "\0\0\0\3\0", 5);
	check(feed(img, sizeof(img), tab, 5, 5) == 0, "an odd first offset refused");
	memcpy(tab, "\0\0\0\2\2\2", 6);
	check(feed(img, sizeof(img), tab, 6, 6) == 1, "a table without its end wants more");
}

static void damaged(const char *path)
{
	long n, taken;
	unsigned char *file = slurp(path, &n);
	char err[120];
	FILE *f;
	void *p;
	p = ovl_load("build/none.ovl", &taken, err, sizeof(err));
	check(!p && strstr(err, "none.ovl is missing"), err);
	/* cut short in the text */
	f = fopen("build/short.ovl", "wb");
	fwrite(file, 1, (size_t)(n / 2), f);
	fclose(f);
	p = ovl_load("build/short.ovl", &taken, err, sizeof(err));
	check(!p && strstr(err, "damaged"), "a file cut short refused");
	/* cut short in the fixups */
	f = fopen("build/fixshort.ovl", "wb");
	fwrite(file, 1, (size_t)(n - 3), f);
	fclose(f);
	p = ovl_load("build/fixshort.ovl", &taken, err, sizeof(err));
	check(!p && strstr(err, "damaged"), "fixups cut short refused");
	/* not a program file */
	file[0] = 'X';
	f = fopen("build/bad.ovl", "wb");
	fwrite(file, 1, (size_t)n, f);
	fclose(f);
	p = ovl_load("build/bad.ovl", &taken, err, sizeof(err));
	check(!p && strstr(err, "damaged"), "a file that isn't one refused");
	free(file);
}

/* a program file: 64 bytes of text with a fixup at 4, 8 of BSS, the
   fixups' table (its first offset, steps of 254 (1) to make it ones bytes
   long, its end), then ntail bytes */
static void write_ovl(const char *path, long ones, const unsigned char *tl, long ntail)
{
	unsigned char hdr[28], text[64];
	FILE *f = fopen(path, "wb");
	long i;
	memset(hdr, 0, sizeof(hdr));
	hdr[0] = 0x60;
	hdr[1] = 0x1A;
	hdr[5] = 64;		/* text */
	hdr[13] = 8;		/* BSS */
	memset(text, 0, sizeof(text));
	text[7] = 0x10;		/* the long at 4: 0x10, moved by where it lands */
	fwrite(hdr, 1, sizeof(hdr), f);
	fwrite(text, 1, sizeof(text), f);
	fwrite("\0\0\0\4", 1, 4, f);
	for (i = 0; i < ones; i++)
		fputc(1, f);
	fputc(0, f);
	fwrite(tl, 1, (size_t)ntail, f);
	fclose(f);
}

struct got {
	unsigned char buf[4096];
	long n;
	int ends, pieces, refuse;
	unsigned char *base;
};

static int tail(void *ud, unsigned char *base, const unsigned char *p, long n)
{
	struct got *g = ud;
	g->base = base;
	if (!n) {
		g->ends++;
		return 1;
	}
	if (g->n + n > (long)sizeof(g->buf))
		return 0;
	memcpy(g->buf + g->n, p, (size_t)n);
	g->n += n;
	g->pieces++;
	return g->refuse ? 0 : 1;
}

static void tails(void)
{
	unsigned char tl[1500];
	struct got g;
	long taken, i;
	char err[120];
	unsigned char *img;
	int later, ok;
	for (i = 0; i < (long)sizeof(tl); i++)
		tl[i] = (unsigned char)(i * 7 + 3);
	/* the table ends inside the first piece read (5 bytes of 512) */
	write_ovl("build/tail.ovl", 0, tl, sizeof(tl));
	memset(&g, 0, sizeof(g));
	img = ovl_load_tail("build/tail.ovl", &taken, err, sizeof(err), tail, &g, &later);
	check(img && g.n == (long)sizeof(tl) && !memcmp(g.buf, tl, sizeof(tl)) && g.ends == 1 && g.base == img,
	      "the bytes after the fixups handed out whole, in order, then the end");
	check(img && be32(img + 4) == 0x10 + (uint32_t)(uintptr_t)img && taken == 72 && !img[64] && !img[71],
	      "the image relocated and its BSS zeroed as by ovl_load");
	check(g.pieces > 1, "in pieces as the file is read");
	free(img);
	/* the table ends with the first piece (4 + 507 + 1 bytes) */
	write_ovl("build/tail2.ovl", 507, tl, sizeof(tl));
	memset(&g, 0, sizeof(g));
	img = ovl_load_tail("build/tail2.ovl", &taken, err, sizeof(err), tail, &g, &later);
	check(img && g.n == (long)sizeof(tl) && !memcmp(g.buf, tl, sizeof(tl)) && g.ends == 1,
	      "a table ending with a piece: the tail from the next");
	free(img);
	/* no tail at all */
	write_ovl("build/tail3.ovl", 0, tl, 0);
	memset(&g, 0, sizeof(g));
	img = ovl_load_tail("build/tail3.ovl", &taken, err, sizeof(err), tail, &g, &later);
	check(img && g.n == 0 && g.ends == 1, "no bytes after the table: only the end");
	free(img);
	/* ovl_load leaves a tail alone */
	img = ovl_load("build/tail.ovl", &taken, err, sizeof(err));
	check(img && be32(img + 4) == 0x10 + (uint32_t)(uintptr_t)img, "ovl_load loads a file with a tail");
	free(img);
	/* a tail refused: damaged, for good */
	memset(&g, 0, sizeof(g));
	g.refuse = 1;
	later = -1;
	img = ovl_load_tail("build/tail.ovl", &taken, err, sizeof(err), tail, &g, &later);
	check(!img && strstr(err, "damaged") && later == 0 && !fh[0], "a tail refused: damaged, for good, closed");
	later = -1;
	img = ovl_load_tail("build/none.ovl", &taken, err, sizeof(err), tail, &g, &later);
	check(!img && strstr(err, "missing") && later == 0, "a missing file: for good");
	/* more than any overlay: refused as damaged before any memory is asked */
	ok = 1;
	{
		FILE *f = fopen("build/huge.ovl", "wb");
		unsigned char hdr[28];
		memset(hdr, 0, sizeof(hdr));
		hdr[0] = 0x60;
		hdr[1] = 0x1A;
		hdr[2] = 0x7f;		/* 2 GB of text */
		fwrite(hdr, 1, sizeof(hdr), f);
		fclose(f);
		later = -1;
		img = ovl_load_tail("build/huge.ovl", &taken, err, sizeof(err), tail, &g, &later);
		ok = !img && strstr(err, "damaged") && later == 0;
	}
	check(ok, "a header bigger than any overlay: damaged");
	ovl_flush();		/* (nothing here: the Atari's caches) */
}

/* ovl_load_into: the same image in a block the caller holds (relocated
   to it), refused when the block is too small (nothing read, the block
   untouched), the block never freed (a damaged file); ovl_need the sizes */
static void into(const char *path)
{
	long n, taken, need, t, d, b, i;
	unsigned char *file = slurp(path, &n), *img, *blk;
	char err[120];
	void *p;

	if (!file) {
		check(0, "TLS.OVL read");
		return;
	}
	t = be32(file + 2), d = be32(file + 6), b = be32(file + 10);
	need = ovl_need(path);
	check(need == t + d + b, "ovl_need: text, data and BSS");
	check(ovl_need("build/none.ovl") == -1, "ovl_need: a missing file -1");
	img = ovl_load(path, &taken, err, sizeof(err));
	blk = malloc((size_t)need + 64);
	memset(blk, 0xA5, (size_t)need + 64);
	p = ovl_load_into(path, blk, need + 64, &taken, err, sizeof(err));
	check(p == blk && taken == need, p ? "loaded into the block given, at its start" : err);
	{
		/* the same image, but for the fixups' longs (where it landed):
		   the fixups from the file, as real() finds them */
		unsigned char *fixed = calloc((size_t)(t + d), 1), *fx = file + 28 + t + d + be32(file + 14);
		long at = (long)be32(fx);

		if (at)
			for (fixed[at] = 1, fx += 4; *fx; fx++)
				if ((at += *fx == 1 ? 254 : *fx), *fx != 1)
					fixed[at] = 1;
		for (i = 0; p && img && i < t + d; i++) {
			if (fixed[i]) {
				if (be32(img + i) - (uint32_t)(uintptr_t)img != be32(blk + i) - (uint32_t)(uintptr_t)blk)
					break;
				i += 3;
			} else if (img[i] != blk[i])
				break;
		}
		free(fixed);
	}
	check(p && i >= t + d, "the same image as ovl_load's, relocated to the block");
	for (i = 0; p && i < b && !blk[t + d + i]; i++)
		;
	check(p && i == b, "its BSS zeroed");
	check(p && blk[need] == 0xA5, "nothing written past text, data and BSS");
	memset(blk, 0xA5, (size_t)need + 64);
	p = ovl_load_into(path, blk, need - 2, &taken, err, sizeof(err));
	check(!p && taken == 0 && strstr(err, "no memory for"), "a block too small: refused as ovl_load is");
	for (i = 0; i < need + 64 && blk[i] == 0xA5; i++)
		;
	check(i == need + 64, "the block too small untouched");
	p = ovl_load_into("build/short.ovl", blk, need + 64, &taken, err, sizeof(err));
	check(!p && strstr(err, "damaged"), "a damaged file into a block: refused");
	blk[0] = 1;			/* (still the caller's: ASan says if it was freed) */
	check(1, "the block kept by its caller");
	free(blk);
	free(img);
	free(file);
}

/* ovl_load_aligned: the image on a 256-byte boundary, the same bytes as
   ovl_load's but for the fixups' base, given back by ovl_free (ASan says
   if the block's own start wasn't what was freed) */
static void aligned(const char *path)
{
	long t1, t2, i, same = 0;
	char err[120];
	int k;
	for (k = 0; k < 8; k++) {
		void *pad = malloc((size_t)(k * 37 + 1));	/* the heap moved */
		unsigned char *a = ovl_load_aligned(path, &t1, err, sizeof(err));
		unsigned char *b = ovl_load(path, &t2, err, sizeof(err));
		check(a && b && t1 == t2, "loaded aligned and not");
		if (!a || !b)
			return;
		check(((unsigned long)a & 255) == 0, "on a 256-byte boundary");
		for (i = 0, same = 0; i < t1; i++)
			same += a[i] == b[i];
		check(same > t1 * 9 / 10, "the same bytes but the fixups'");
		ovl_free(a);
		free(b);
		free(pad);
	}
	ovl_free(0);
	check(1, "ovl_free(NULL) does nothing");
}

/* ovl_load_tail_pf: the block from the program's pf_ovl_alloc when it has
   one and it answers, else malloc's; either way the same image as
   ovl_load's, given back by ovl_free to the allocator that gave it. Built
   twice: with the program's allocator (-DTEST_PF) and without one (the weak
   pf_ovl_alloc left undefined, as in every program that hasn't it) */
#ifdef TEST_PF
static int pf_allocs, pf_frees, pf_refuse;
void *pf_ovl_alloc(long n)
{
	if (pf_refuse)
		return 0;
	pf_allocs++;
	return malloc((size_t)n);
}
void pf_ovl_free(void *p)
{
	pf_frees++;
	free(p);
}
#endif

static int tail_ok(void *ud, unsigned char *base, const unsigned char *p, long n)
{
	(void)ud;
	(void)base;
	(void)p;
	(void)n;
	return 1;
}

static void pfload(const char *path)
{
	long t1, t2, i, same;
	char err[120];
	int later, k;

	for (k = 0; k < 2; k++) {
		unsigned char *a, *b;
#ifdef TEST_PF
		int before = pf_allocs;
		pf_refuse = k;
#else
		if (k)
			break;
#endif
		a = ovl_load_tail_pf(path, &t1, err, sizeof(err), tail_ok, 0, &later);
		b = ovl_load(path, &t2, err, sizeof(err));
		check(a && b && t1 == t2, "loaded through the platform and by ovl_load");
		if (!a || !b)
			return;
		for (i = 0, same = 0; i < t1; i++)
			same += a[i] == b[i];
		check(same > t1 * 9 / 10, "the same bytes but the fixups'");
#ifdef TEST_PF
		check(pf_allocs == before + !k, k ? "pf_ovl_alloc refused: malloc's block" : "the block from pf_ovl_alloc");
		before = pf_frees;
		ovl_free(a);
		check(pf_frees == before + !k, k ? "given back to malloc" : "given back by pf_ovl_free");
#else
		ovl_free(a);
		check(1, "no pf_ovl_alloc in the program: malloc's block, given back to it");
#endif
		free(b);
	}
#ifdef TEST_PF
	/* a damaged file: its block given back to the allocator that gave it */
	pf_refuse = 0;
	{
		int a0 = pf_allocs, f0 = pf_frees;
		void *p = ovl_load_tail_pf("build/short.ovl", &t1, err, sizeof(err), tail_ok, 0, &later);
		check(!p && pf_allocs - a0 == pf_frees - f0, "a damaged file: the platform's block given back");
	}
#endif
}

/* ---- ovl_imports: overlays made here with an imports' part (mkovl.py's) */

static char prog_a[4], prog_b[4];		/* the program's two imports */
static const void *const imp_list[] = { prog_a, prog_b };
#define IMP_CRC 0x12345678UL

static void put32(unsigned char *q, uint32_t v)
{
	q[0] = (unsigned char)(v >> 24);
	q[1] = (unsigned char)(v >> 16);
	q[2] = (unsigned char)(v >> 8);
	q[3] = (unsigned char)v;
}

/* a 64-byte text (its long at 0: 16, at 8 a distance as the linker
   leaves it), no fixups, then the imports' part: tag, crc, count and the
   places given (cut: that many bytes short) */
static void imp_file(const char *path, const char *tag, uint32_t crc, uint32_t count,
		     const unsigned char *places, int nplaces, int cut)
{
	unsigned char f[256];
	long n = 0;
	FILE *o;

	memset(f, 0, sizeof f);
	f[0] = 0x60;
	f[1] = 0x1A;
	put32(f + 2, 64);			/* text */
	n = 28;
	put32(f + n, 16);			/* text's long at 0: 16 */
	put32(f + n + 8, (uint32_t)-8);	/* at 8: a distance as the linker leaves it (A - P: 0 - 8) */
	n += 64;
	put32(f + n, 0);			/* the fixups: a first offset of 0, none */
	n += 4;
	memcpy(f + n, tag, 4);
	put32(f + n + 4, crc);
	put32(f + n + 8, count);
	n += 12;
	memcpy(f + n, places, (size_t)(nplaces * 8));
	n += nplaces * 8 - cut;
	o = fopen(path, "wb");
	fwrite(f, 1, (size_t)n, o);
	fclose(o);
}

static void imports(void)
{
	/* place 4: prog_b's address; place 8: the distance to prog_a */
	static const unsigned char two[] = { 0, 0, 0, 4, 0, 1, 0, 0, 0, 0, 0, 8, 0, 0, 0, 1 };
	static const unsigned char odd[] = { 0, 0, 0, 5, 0, 1, 0, 0 };
	static const unsigned char far[] = { 0, 0, 0, 62, 0, 1, 0, 0 };
	static const unsigned char big[] = { 0, 0, 0, 4, 0, 2, 0, 0 };
	OVL_IMPORTS im;
	long taken;
	char err[120];
	unsigned char *m;

	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 2, two, 2, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(m && im.result == OVL_IMP_OK, m ? "an overlay with two imports loaded" : err);
	if (m) {
		uint32_t b = (uint32_t)(uintptr_t)m;

		check(be32(m + 4) == (uint32_t)(uintptr_t)prog_b, "an address import: the program's address");
		check(be32(m + 8) == (uint32_t)((uintptr_t)prog_a - b - 8), "a PC-relative import: the distance from its place");
		check(be32(m + 0) == 16, "a long no fixup names left as it was");
		free(m);
	}
	imp_file("build/himp.ovl", "TSTI", IMP_CRC ^ 1, 2, two, 2, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_OTHER, "another build's CRC: another version");
	imp_file("build/himp.ovl", "EWJI", IMP_CRC, 2, two, 2, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_OTHER, "another program's tag: another version");
	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 3, two, 2, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_DAMAGED && strstr(err, "damaged"), "a count past the places: damaged");
	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 2, two, 2, 3);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_DAMAGED, "a place cut short: damaged");
	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 1, odd, 1, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_DAMAGED, "an odd place: damaged");
	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 1, far, 1, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_DAMAGED, "a place past the image: damaged");
	imp_file("build/himp.ovl", "TSTI", IMP_CRC, 1, big, 1, 0);
	ovl_imports_start(&im, "TSTI", imp_list, 2, IMP_CRC);
	m = ovl_load_tail("build/himp.ovl", &taken, err, sizeof err, ovl_imports, &im, 0);
	check(!m && im.result == OVL_IMP_DAMAGED, "an import the program hasn't: damaged");
}

/* TLS_OVL's entries since 1.24 (tlsovl.h): the overlay built here has
   `waiting` at the end of its table, a pointer its fixups move; the
   committed TLS.OVL (1.23, until 1.24 is made) hasn't it, and a program
   takes it all the same and gives tls_waiting -1 (TLSOVL_SIZE_1,
   TLSOVL_HAS). The 68030's table: 16 bytes of head, then the entries, 4
   bytes each: `waiting` the 17th, at 80 */
static void entries(const char *built, const char *committed)
{
	long n, m, t, at;
	unsigned char *file = slurp(built, &n), *old = slurp(committed, &m), *fx;
	int fixed = 0;
	TLS_OVL o;
	if (!file || !old) {
		check(0, "TLS.OVL read, built and committed");
		return;
	}
	t = be32(file + 2);
	/* 1.26 adds nine entries after `waiting` (tlscrypto.h), 1.27 `aead`, 1.28 `random_bytes`, 1.31
	   sha256_begin, _update and _end, 1.32 `random_fast`: 144 bytes */
	check((file[28 + 6] << 8 | file[28 + 7]) == 144,
	      "the built table holds `waiting`, 1.26's nine, 1.27's aead, 1.28's random_bytes, 1.31's three "
	      "sha256_* and 1.32's random_fast: 144 bytes");
	check(be32(file + 28 + 80) != 0 && be32(file + 28 + 80) < (uint32_t)t, "`waiting` points into its code");
	fx = file + 28 + t + be32(file + 6) + be32(file + 14);
	at = (long)be32(fx);	/* (as real() walks them: 1 a step of 254 alone) */
	if (at == 80)
		fixed = 1;
	for (fx += 4; at && *fx && at < 80; fx++) {
		at += *fx == 1 ? 254 : *fx;
		if (*fx != 1 && at == 80)
			fixed = 1;
	}
	check(fixed, "`waiting` moved by the fixups as the other entries are");
	check((old[28 + 6] << 8 | old[28 + 7]) >= 80, "the committed TLS.OVL's table: at least TLSOVL_SIZE_1's 80");
	/* the program's side: TLSOVL_SIZE_1 and TLSOVL_HAS, on this machine's
	   layout (the overlay's is the 68030's: the same rule, other sizes) */
	memset(&o, 0, sizeof(o));
	o.size = TLSOVL_SIZE_1;
	check(TLSOVL_HAS(&o, dsp_ec_state) && !TLSOVL_HAS(&o, waiting),
	      "an overlay of the first table: taken, without `waiting` (tls_waiting -1)");
	o.size = (short)sizeof(TLS_OVL);
	check(TLSOVL_HAS(&o, waiting), "an overlay of 1.24's table: `waiting` there");
	check(TLSOVL_HAS(&o, pbkdf2_end), "an overlay of 1.26's table: tlscrypto's entries there");
	check(TLSOVL_HAS(&o, aead), "an overlay of 1.27's table: aead there");
	check(TLSOVL_HAS(&o, random_bytes), "an overlay of 1.28's table: random_bytes there");
	check(TLSOVL_HAS(&o, sha256_end), "an overlay of 1.31's table: sha256_begin, _update and _end there");
	check(TLSOVL_HAS(&o, random_fast), "an overlay of 1.32's table: random_fast there");
	o.size = (short)offsetof(TLS_OVL, random_fast);
	check(TLSOVL_HAS(&o, sha256_end) && !TLSOVL_HAS(&o, random_fast),
	      "an overlay of 1.31's table: sha256_*, no random_fast (tlsc_random_fast -1)");
	o.size = (short)offsetof(TLS_OVL, sha256_begin);
	check(TLSOVL_HAS(&o, random_bytes) && !TLSOVL_HAS(&o, sha256_begin) && !TLSOVL_HAS(&o, sha256_end),
	      "an overlay of 1.28's table: random_bytes, no sha256_* (tlsc_sha256_end zeros)");
	o.size = (short)offsetof(TLS_OVL, sha256_end);
	check(!TLSOVL_HAS(&o, sha256_end), "a table cut before sha256_end: not taken (each call asks for it)");
	o.size = (short)offsetof(TLS_OVL, random_bytes);
	check(TLSOVL_HAS(&o, aead) && !TLSOVL_HAS(&o, random_bytes),
	      "an overlay of 1.27's table: aead, no random_bytes (tlsc_random -1)");
	o.size = (short)offsetof(TLS_OVL, aead);
	check(TLSOVL_HAS(&o, pbkdf2_end) && !TLSOVL_HAS(&o, aead),
	      "an overlay of 1.26's table: tlscrypto's first nine, no aead (tlsc_aead -1)");
	o.size = (short)offsetof(TLS_OVL, sha1);
	check(TLSOVL_HAS(&o, waiting) && !TLSOVL_HAS(&o, pbkdf2_end),
	      "an overlay of 1.24's table: `waiting`, no tlscrypto (tlsc_have 0)");
	free(file);
	free(old);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: test_ovl TLS.OVL\n");
		return 2;
	}
	real(argv[1]);
	made();
	damaged(argv[1]);
	into(argv[1]);
	tails();
	aligned(argv[1]);
	pfload(argv[1]);
	imports();
	entries(argv[1], "../../tlsovl/tls.ovl");
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
