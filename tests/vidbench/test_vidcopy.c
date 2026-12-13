/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_vidcopy: common's vid_frame and vid_frame6 (atari/vidcopy.S), as
 * 68000 code under qemu-m68k -cpu m68000, playing every frame of a .VID
 * (videnc.py) into a window of a screen buffer; the buffer written out
 * for test_vidcopy.py to compare with the frames decoded in Python.
 *
 *   test_vidcopy FILE.VID OUT
 *   test_vidcopy FILE.VIQ OUT q     (vid_frame_q and vid_frame_q6: its frames codebook frames)
 */
#include "rt.h"
#include "../../atari/vidcopy.h"

static unsigned char vid[4 << 20];
static unsigned char book[4096 * 32];

static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long be32(const unsigned char *p) { return (unsigned long)be16(p) << 16 | be16(p + 2); }

int main(int argc, char **argv)
{
	long n, fd, stride, at;
	unsigned fmt, w, h, frames, npal, i, upr, gb, shift;
	unsigned char *scr;
	int q = argc == 4 && argv[3][0] == 'q';
	if (argc != 3 && !q)
		return 2;
	n = read_file(argv[1], vid, sizeof(vid));
	if (n < 64 || memcmp(vid, "AVID", 4))
		return 2;
	fmt = be16(vid + 6), w = be16(vid + 8), h = be16(vid + 10), frames = be16(vid + 14), npal = be16(vid + 18);
	upr = w / 16;
	gb = fmt == 6 ? 16 : fmt * 2;		/* a screen group's bytes: f6 lands as 8 planes */
	for (shift = 0; (1u << shift) < gb; shift++)
		;
	/* a window of w x h in a screen 32 groups wider, so a run that went
	   past its row's end would show */
	stride = (long)(upr + 32) * gb;
	scr = calloc((size_t)stride, h);
	at = 64 + npal * 3;
	at += at & 1;
	for (i = 0; i < frames && at + 4 <= n; i++) {
		unsigned long len = be32(vid + at);
		const unsigned char *end = q ? (fmt == 6 ? vid_frame_q6(vid + at + 4, scr, stride, upr, book) :
						vid_frame_q(vid + at + 4, scr, stride, upr, shift, book)) :
			fmt == 6 ? vid_frame6(vid + at + 4, scr, stride, upr) :
			vid_frame(vid + at + 4, scr, stride, upr, shift);
		if (end != vid + at + 4 + len) {
			out("frame ");
			out_num(i);
			out(": vid_frame ended at the wrong place\n");
			return 1;
		}
		at += 4 + len;
	}
	fd = sys_open(argv[2], 0x241, 0644);	/* O_WRONLY | O_CREAT | O_TRUNC */
	sys_write(fd, scr, stride * h);
	sys_close(fd);
	out("frames ");
	out_num(i);
	out("\n");
	return 0;
}
