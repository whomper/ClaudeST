/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 AERA | Erez Yaary */
/* One delta frame onto the screen (vidcopy.S; the frame layout is
 * common/tests/vidbench/videnc.py's): src at the frame's u16 run count,
 * row the window's first line, stride the screen's bytes a line, upr the
 * window's groups a row, shift log2 of a group's bytes (1 mono, 3 st4,
 * 4 f8, 5 tc16). Returns src past the frame. 68000 code. */
#ifndef VIDCOPY_H
#define VIDCOPY_H
const unsigned char *vid_frame(const unsigned char *src, unsigned char *row,
                               long stride, long upr, long shift);
/* the same for f6 (EVideo): each group 12 bytes, its six low planes, onto
   the screen's 16-byte group of 8 interleaved planes, planes 6 and 7 set
   (pens 192-255) */
const unsigned char *vid_frame6(const unsigned char *src, unsigned char *row,
                                long stride, long upr);
/* a codebook frame (EVideo's Q): each group a u16, under 0x8000 the
   book's group of that number, else 0x8000 | N and the group's bytes,
   shown and put in the book as N. book: 4096 groups of the screen's
   bytes, the caller's. shift 3 st4, 4 f8, 5 tc16 (no mono) */
const unsigned char *vid_frame_q(const unsigned char *src, unsigned char *row,
                                 long stride, long upr, long shift, unsigned char *book);
/* the same for f6: 12 bytes come, 16 go to the screen and the book */
const unsigned char *vid_frame_q6(const unsigned char *src, unsigned char *row,
                                  long stride, long upr, unsigned char *book);
#endif
