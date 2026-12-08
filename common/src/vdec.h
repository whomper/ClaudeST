/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * vdec.h - VDEC.OVL's interface: an MP4's (MOV's) H.264 pictures and AAC
 * sound, decoded on the Atari by FFmpeg 7.1 (LGPL, cut to what these
 * need: common/third_party/ffmpeg). A byte source of the caller's (a
 * file, an HTTP address read in parts), its pictures as YUV 4:2:0 and
 * its sound as signed 16-bit samples, each with its time; or the sound
 * alone (EPlay's AAC). Nothing of a program's own in it.
 */
#ifndef VDEC_H
#define VDEC_H

/* the source: n bytes at pos into buf; the bytes read (fewer only at
   the end), 0 at the end, -1 when it failed. Called only from inside
   vdec_open, vdec_next and vdec_seek */
typedef long (*VDEC_READ)(void *u, long pos, unsigned char *buf, long n);

/* what vdec_open is to take */
#define VDEC_PICTURES 1		/* the pictures (none: the sound alone) */
#define VDEC_SOUND    2		/* the sound */
#define VDEC_FAST     4		/* the pictures cheaper: no deblocking filter */

typedef struct {
	int pictures, sound;	/* 1 where the file has them and they were asked for */
	int w, h;		/* the pictures' size (shown: cropped) */
	long fps_x100;		/* their rate, frames a second times 100 (0: not known) */
	long length_ms;		/* the whole, 0 when not known */
	long rate;		/* the sound's samples a second */
	int channels;		/* its channels, 1 or 2 (more are made 2) */
} VDEC_INFO;

#define VDEC_PICTURE 1
#define VDEC_PIECE   2		/* of sound */

typedef struct {
	int kind;			/* VDEC_PICTURE or VDEC_PIECE */
	long ms;			/* its time from the start */
	/* a picture: its three planes (Y at w x h, U and V at half each way),
	   each row lines[] bytes after the one before; held until the next
	   call */
	const unsigned char *plane[3];
	long lines[3];
	/* a piece of sound: frames of channels samples, interleaved */
	const short *pcm;
	long frames;
} VDEC_OUT;

typedef struct VDEC VDEC;

/* the file at the source (size bytes, -1 when not known): its index read,
   the decoders made ready. NULL with err said ("not a video EVideo can
   play: ..." is the caller's to word; err is what was wrong) */
VDEC *vdec_open(VDEC_READ read, void *u, long size, int want, VDEC_INFO *info, char *err, int errlen);
/* the next picture or piece of sound, in the order the file has them
   (each kind in time order): 1, or 0 at the end, -1 when it failed (err) */
int vdec_next(VDEC *d, VDEC_OUT *o, char *err, int errlen);
/* to the key picture at or before ms (the sound from there too): 1, or 0 */
int vdec_seek(VDEC *d, long ms);
void vdec_close(VDEC *d);

#endif
