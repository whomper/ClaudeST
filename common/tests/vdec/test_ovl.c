/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_ovl.c - a VDEC.OVL (vdec060.ovl, vdecfb.ovl or vdec040.ovl) loaded by
 * src/ovl.c as a program loads it, its imports placed from vdec_imports
 * (common's libc.c, this program's, and a heap of its own), under
 * qemu-m68k -cpu m68060, cfv4e or m68040 as a Linux program with no C
 * library (tests/coldfire's rt.S): an MP4 decoded, a line for each picture
 * and piece of sound, as test_host's, and both written whole, for run.py
 * to compare with the host's.
 *
 *   test_ovl OVL MP4 OUTDIR [SEEKMS]
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "ovl.h"
#include "vdecovl.h"

long sys_write(long fd, const void *p, long n);
long sys_read(long fd, void *p, long n);
long sys_open(const char *path, long flags, long mode);
long sys_close(long fd);
long sys_call4(long nr, long a, long b, long c, long d);
void sys_exit(long code) __attribute__((noreturn));

extern const void *const vdec_imports[];
extern const unsigned long vdec_imports_n, vdec_imports_crc;
extern int mem_unaligned_ok;

/* ---- a heap: blocks in powers of two, each kept on its size's list ---- */
#define ARENA (96L << 20)
static unsigned char arena[ARENA] __attribute__((aligned(16)));
static long used;
static void *lists[32];
static long in_use, peak;

static int class_of(size_t n)
{
	int k = 4;
	while (((size_t)1 << k) < n + 16)
		k++;
	return k;
}
void *malloc(size_t n)
{
	int k = class_of(n);
	unsigned char *p;
	if (k >= 32)
		return NULL;
	if (lists[k]) {
		p = lists[k];
		lists[k] = *(void **)(p + 16);
	} else {
		if (used + (1L << k) > ARENA)
			return NULL;
		p = arena + used;
		used += 1L << k;
	}
	*(long *)p = k;
	in_use += 1L << k;
	if (in_use > peak)
		peak = in_use;
	return p + 16;
}
void free(void *q)
{
	unsigned char *p = q;
	int k;
	if (!p)
		return;
	p -= 16;
	k = (int)*(long *)p;
	in_use -= 1L << k;
	*(void **)(p + 16) = lists[k];
	lists[k] = p;
}
void *realloc(void *q, size_t n)
{
	unsigned char *p = q, *r;
	size_t have;
	if (!p)
		return malloc(n);
	have = ((size_t)1 << *(long *)(p - 16)) - 16;
	if (n <= have)
		return p;
	r = malloc(n);
	if (r) {
		memcpy(r, p, have);
		free(p);
	}
	return r;
}
void *calloc(size_t a, size_t b)
{
	void *p = malloc(a * b);
	if (p)
		memset(p, 0, a * b);
	return p;
}

/* ---- the platform ovl.c reads the file through ---- */
void (*pf_idle)(void);
int pf_open(const char *path, int mode) { long fd = sys_open(path, mode ? 01 | 0100 | 01000 : 0, 0644); return fd < 0 ? -1 : (int)fd; }
long pf_read(int h, void *buf, long n) { long r = sys_read(h, buf, n); return r < 0 ? -1 : r; }
long pf_write(int h, const void *buf, long n) { long r = sys_write(h, buf, n); return r < 0 ? -1 : r; }
long pf_seek(int h, long off) { long r = sys_call4(19, h, off, 0, 0); return r < 0 ? -1 : r; }
void pf_close(int h) { if (h >= 0) sys_close(h); }

static void say(const char *fmt, ...)
{
	char b[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	sys_write(1, b, (long)strlen(b));
}

/* the source: the MP4 on Linux's file */
static long src_read(void *u, long pos, unsigned char *buf, long n)
{
	int h = *(int *)u;
	if (pf_seek(h, pos) != pos)
		return -1;
	return pf_read(h, buf, n);
}

static unsigned long fnv(unsigned long h, const unsigned char *p, long n)
{
	while (n--)
		h = (h ^ *p++) * 16777619UL;
	return h & 0xffffffffUL;
}

int main(int argc, char **argv)
{
	OVL_IMPORTS im;
	const VDEC_OVL *v;
	VDEC *d;
	VDEC_INFO in;
	VDEC_OUT o;
	char err[120], path[200];
	long taken, np = 0, ns = 0;
	int h, py, ps, r, y;
	if (argc < 4) {
		say("test_ovl OVL MP4 OUTDIR [SEEKMS]\n");
		return 2;
	}
	mem_unaligned_ok = 1;
	ovl_imports_start(&im, "VDCI", vdec_imports, vdec_imports_n, vdec_imports_crc);
	v = ovl_load_tail_pf(argv[1], &taken, err, sizeof(err), ovl_imports, &im, NULL);
	if (!v) {
		say("FAIL the overlay: %s (imports %d)\n", err, im.result);
		return 1;
	}
	if (v->magic != VDEC_OVL_MAGIC || v->abi != VDEC_OVL_ABI) {
		say("FAIL its head: %lx %lu\n", v->magic, v->abi);
		return 1;
	}
	say("ok   %s loaded: %s, %ld bytes at %lx\n", argv[1], v->version, taken, (unsigned long)v);
	h = pf_open(argv[2], 0);
	if (h < 0) {
		say("FAIL no %s\n", argv[2]);
		return 1;
	}
	d = v->open(src_read, &h, sys_call4(19, h, 0, 2, 0), VDEC_PICTURES | VDEC_SOUND, &in, err,
		    sizeof(err));
	if (!d) {
		say("refused: %s\n", err);
		return 3;
	}
	say("%dx%d pictures %d, %ld/100 fps, %ld ms, sound %d %ld Hz x%d\n", in.w, in.h, in.pictures, in.fps_x100, in.length_ms,
	    in.sound, in.rate, in.channels);
	if (argc > 4 && !v->seek(d, atol(argv[4]))) {
		say("FAIL seek to %s\n", argv[4]);
		return 1;
	}
	snprintf(path, sizeof(path), "%s/pic.yuv", argv[3]);
	py = pf_open(path, 1);
	snprintf(path, sizeof(path), "%s/snd.raw", argv[3]);
	ps = pf_open(path, 1);
	while ((r = v->next(d, &o, err, sizeof(err))) > 0) {
		unsigned long hs = 2166136261UL;
		if (o.kind == VDEC_PICTURE) {
			for (y = 0; y < in.h; y++) {
				hs = fnv(hs, o.plane[0] + y * o.lines[0], in.w);
				pf_write(py, o.plane[0] + y * o.lines[0], in.w);
			}
			/* (U's rows, then V's: test_host's order, for its digest) */
			for (y = 0; y < in.h / 2; y++) {
				hs = fnv(hs, o.plane[1] + y * o.lines[1], in.w / 2);
				pf_write(py, o.plane[1] + y * o.lines[1], in.w / 2);
			}
			for (y = 0; y < in.h / 2; y++) {
				hs = fnv(hs, o.plane[2] + y * o.lines[2], in.w / 2);
				pf_write(py, o.plane[2] + y * o.lines[2], in.w / 2);
			}
			say("P %ld %08lx\n", o.ms, hs);
			np++;
		} else {
			pf_write(ps, o.pcm, o.frames * in.channels * 2);
			say("S %ld %ld\n", o.ms, o.frames);
			ns++;
		}
	}
	if (r < 0)
		say("failed: %s\n", err);
	v->close(d);
	pf_close(py);
	pf_close(ps);
	say("%ld pictures, %ld pieces\n", np, ns);
	ovl_free((void *)v);
	say("memory: at most %ld KB, the overlay's %ld; %ld KB still taken once it is let go\n", peak / 1024, taken / 1024,
	    in_use / 1024);
	return r < 0;
}
