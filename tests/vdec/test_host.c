/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_host.c - vdecovl/vdec.c on the host, with FFmpeg built from
 * third_party/ffmpeg (vdecovl/ffconfig/host) under AddressSanitizer and
 * UBSan:
 *
 *   test_host dump MP4 OUTDIR [fast]   every picture (Y, U, V) and every piece of sound
 *                                     (16-bit, the host's order) to OUTDIR/pic.yuv and
 *                                     OUTDIR/snd.raw, a line for each to stdout
 *   test_host seek MP4 MS OUTDIR       the same from vdec_seek(MS)
 *   test_host checks                   the cases with no file of their own: a source
 *                                     that isn't an MP4, one that fails, the tx cap (an
 *                                     FFT past 2048 points still made, and right)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "vdec.h"
#include "libavutil/tx.h"

static int fails;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

static long file_read(void *u, long pos, unsigned char *buf, long n)
{
	FILE *f = u;
	if (fseek(f, pos, SEEK_SET))
		return -1;
	return (long)fread(buf, 1, (size_t)n, f);
}

static long mem_read(void *u, long pos, unsigned char *buf, long n)
{
	const unsigned char *m = u;
	long size = 4096;
	if (pos >= size)
		return 0;
	if (n > size - pos)
		n = size - pos;
	memcpy(buf, m + pos, (size_t)n);
	return n;
}

static long failing_read(void *u, long pos, unsigned char *buf, long n)
{
	(void)u, (void)pos, (void)buf, (void)n;
	return -1;
}

static unsigned long fnv(unsigned long h, const unsigned char *p, long n)
{
	while (n--)
		h = (h ^ *p++) * 16777619UL;
	return h & 0xffffffffUL;
}

static int dump(const char *mp4, long seek_ms, const char *dir, int fast)
{
	FILE *f = fopen(mp4, "rb"), *py, *ps;
	char err[160], path[512];
	VDEC_INFO in;
	VDEC_OUT o;
	VDEC *d;
	long size, np = 0, ns = 0;
	int r, y;
	if (!f) {
		printf("FAIL no %s\n", mp4);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	d = vdec_open(file_read, f, size, VDEC_PICTURES | VDEC_SOUND | (fast ? VDEC_FAST : 0), &in, err, sizeof(err));
	if (!d) {
		printf("refused: %s\n", err);
		fclose(f);
		return 3;
	}
	printf("%dx%d pictures %d, %ld/100 fps, %ld ms, sound %d %ld Hz x%d\n", in.w, in.h, in.pictures, in.fps_x100,
	       in.length_ms, in.sound, in.rate, in.channels);
	if (seek_ms >= 0 && !vdec_seek(d, seek_ms)) {
		printf("FAIL seek to %ld\n", seek_ms);
		return 1;
	}
	snprintf(path, sizeof(path), "%s/pic.yuv", dir);
	py = fopen(path, "wb");
	snprintf(path, sizeof(path), "%s/snd.raw", dir);
	ps = fopen(path, "wb");
	while ((r = vdec_next(d, &o, err, sizeof(err))) > 0) {
		unsigned long h = 2166136261UL;
		if (o.kind == VDEC_PICTURE) {
			for (y = 0; y < in.h; y++)
				fwrite(o.plane[0] + y * o.lines[0], 1, (size_t)in.w, py), h = fnv(h, o.plane[0] + y * o.lines[0], in.w);
			for (y = 0; y < in.h / 2; y++)
				fwrite(o.plane[1] + y * o.lines[1], 1, (size_t)in.w / 2, py), h = fnv(h, o.plane[1] + y * o.lines[1], in.w / 2);
			for (y = 0; y < in.h / 2; y++)
				fwrite(o.plane[2] + y * o.lines[2], 1, (size_t)in.w / 2, py), h = fnv(h, o.plane[2] + y * o.lines[2], in.w / 2);
			printf("P %ld %08lx\n", o.ms, h);
			np++;
		} else {
			fwrite(o.pcm, 2, (size_t)(o.frames * in.channels), ps);
			printf("S %ld %ld\n", o.ms, o.frames);
			ns++;
		}
	}
	if (r < 0)
		printf("failed: %s\n", err);
	printf("%ld pictures, %ld pieces\n", np, ns);
	vdec_close(d);
	fclose(py);
	fclose(ps);
	fclose(f);
	return r < 0;
}

static void checks(void)
{
	static unsigned char junk[4096];
	char err[160];
	VDEC_INFO in;
	AVTXContext *tx = NULL;
	av_tx_fn fn;
	float scale = 1.0f;
	long i;
	VDEC *d;
	for (i = 0; i < (long)sizeof(junk); i++)
		junk[i] = (unsigned char)(i * 7 + (i >> 3));
	d = vdec_open(mem_read, junk, sizeof(junk), VDEC_PICTURES | VDEC_SOUND, &in, err, sizeof(err));
	check(!d && err[0], "4 KB that isn't an MP4: refused");
	printf("     (%s)\n", err);
	d = vdec_open(failing_read, NULL, 100000, VDEC_PICTURES | VDEC_SOUND, &in, err, sizeof(err));
	check(!d && err[0], "a source that fails at once: refused");
	/* the tx cap (third_party/ffmpeg/patches/0001): the power-of-two tables and codelets to 2048 points;
	   past it FFmpeg makes the transform of its slower kinds (no table of 4096), and it is right */
	check(av_tx_init(&tx, &fn, AV_TX_FLOAT_FFT, 0, 2048, &scale, 0) == 0 && tx, "the tx cap: an FFT of 2048 points made");
	av_tx_uninit(&tx);
	{
		enum { N = 4096 };
		static AVComplexFloat in[N], out[N];
		double worst = 0;
		int k, j;
		for (j = 0; j < N; j++) {
			in[j].re = (float)(sin(j * 0.37) + 0.5 * cos(j * 1.91));
			in[j].im = (float)(0.25 * sin(j * 2.3));
		}
		check(av_tx_init(&tx, &fn, AV_TX_FLOAT_FFT, 0, N, &scale, 0) == 0 && tx, "the tx cap: an FFT of 4096 made all the same");
		if (tx) {
			fn(tx, out, in, sizeof(AVComplexFloat));
			for (k = 0; k < N; k += 97) {	/* (40 of its answers against the DFT's, in doubles) */
				double re = 0, im = 0, e;
				for (j = 0; j < N; j++) {
					double a = -2 * M_PI * (double)k * j / N;
					re += in[j].re * cos(a) - in[j].im * sin(a);
					im += in[j].re * sin(a) + in[j].im * cos(a);
				}
				e = fabs(re - out[k].re) + fabs(im - out[k].im);
				if (e > worst)
					worst = e;
			}
			av_tx_uninit(&tx);
		}
		printf("     (the most apart from the DFT: %.2g)\n", worst);
		check(worst < 0.05, "the tx cap: the FFT of 4096 is right");
	}
	check(av_tx_init(&tx, &fn, AV_TX_FLOAT_MDCT, 1, 1024, &scale, 0) == 0 && tx, "AAC's MDCT of 1024 made");
	av_tx_uninit(&tx);
	check(av_tx_init(&tx, &fn, AV_TX_FLOAT_MDCT, 1, 960, &scale, 0) == 0 && tx, "AAC's MDCT of 960 made");
	av_tx_uninit(&tx);
}

int main(int argc, char **argv)
{
	if (argc >= 4 && !strcmp(argv[1], "dump"))
		return dump(argv[2], -1, argv[3], argc > 4);
	if (argc >= 5 && !strcmp(argv[1], "seek"))
		return dump(argv[2], atol(argv[3]), argv[4], 0);
	if (argc >= 2 && !strcmp(argv[1], "checks")) {
		checks();
		return fails != 0;
	}
	fprintf(stderr, "test_host dump MP4 OUTDIR [fast] | seek MP4 MS OUTDIR | checks\n");
	return 2;
}
