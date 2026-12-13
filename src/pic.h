/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * pic.h - pictures for the family's programs (pic.c): what kind a file
 * is, its size from its header, and the picture decoded straight to the
 * size it is shown at, in the Falcon's 16-bit colour with its
 * transparency; then made into the screen's own colours (Floyd-Steinberg)
 * for the modes with a palette.
 *
 * JPEG: ChaN's TJpgDec (third_party/tjpgd), unpacked at 1/2, 1/4 or 1/8
 * when the picture is shown that small, which is much quicker; the kinds
 * it won't take (progressive, SOF1, CMYK...) from their blocks' averages
 * (jpegdc.c), an eighth of their size. PNG: png.c. GIF: NetSurf's
 * libnsgif (third_party/nsgif), its first frame. WebP (a build with
 * PIC_LIBWEBP: EWeb's): Google's libwebp (third_party/libwebp), lossy and
 * lossless, with alpha; not an animation.
 */
#ifndef PIC_H
#define PIC_H

/* what kind of picture */
enum { PIC_NONE, PIC_JPEG, PIC_PNG, PIC_GIF, PIC_BMP, PIC_WEBP, PIC_AVIF, PIC_SVG, PIC_ICO };
int pic_kind(const unsigned char *d, long n);
/* the name of a kind, for messages: "JPEG" */
const char *pic_kind_name(int kind);

/* 1 and its size in pixels, from its header (JPEG, PNG, GIF; WebP
   with PIC_LIBWEBP); 0 when it can't be told */
int pic_size(const unsigned char *d, long n, long *w, long *h);

typedef struct {
	int w, h;
	unsigned short *px;		/* w * h, rows top to bottom, RGB 5-6-5 */
	unsigned char *alpha;		/* w * h, 0 clear .. 255 solid; NULL: all solid */
	int how;			/* PIC_JPEG ...; PIC_JPEG_AVG: from jpegdc */
	int scale;			/* JPEG: unpacked at 1 / (1 << scale) */
} PIC;
#define PIC_JPEG_AVG 100

/* why not */
enum { PIC_OK, PIC_DAMAGED, PIC_UNSUPPORTED, PIC_MEMORY, PIC_TOO_BIG, PIC_STOPPED };
const char *pic_why_text(int why);

/* the picture at w x h (shrunk by averaging, enlarged by repeating);
   NULL, and why. A picture with more than max_px pixels in its file is
   not taken (its memory: four bytes a pixel for a GIF or an interlaced
   PNG); it is checked before anything is decoded. */
PIC *pic_decode(const unsigned char *d, long n, int w, int h, long max_px, int *why);
void pic_free(PIC *p);
/* a JPEG read a piece at a time and made a row at a time at w x h, never
   whole in memory (TJpgDec's builds: a 1 MB ST's): fill(fu, buf, n) gives
   the file's next bytes (0 at the end), row(ru, y, px, alpha) each row
   shown, y from 0 to h - 1 (px w pixels 5-6-5, alpha w bytes), the same
   pixels as pic_decode's: a program can show them as they come, the
   picture from the top down. 1 done; 0 not (why); -1 not a JPEG made
   this way (progressive, CMYK, ...; libjpeg's builds): pic_decode */
int pic_jpeg_rows(long (*fill)(void *u, unsigned char *buf, long n), void *fu, int w, int h,
		  void (*row)(void *u, long y, const unsigned short *px, const unsigned char *alpha), void *ru, int *why);
#ifdef PIC_CHECK_HEADERS
/* the tests' (libjpeg's builds): JPEGs whose headers libjpeg and pic.c's
   own reader for the DSP (a TJpgDec build's) read the same, those only
   libjpeg gives the DSP (extended sequential), those that differ */
extern long pic_hdr_same, pic_hdr_lj_only, pic_hdr_differ;
#endif
/* called now and then while decoding; 0 stops it (PIC_STOPPED). NULL:
   never */
extern int (*pic_poll)(void);
/* the scaler (a decode to a size, row by row) calls pic_poll every this many
   source rows: 16, unless the program sets it. One row of an 800-pixel PNG
   takes about 9.5 ms on a 16 MHz 68030, so a program whose poll is cheap
   and that wants a turn under 50 ms sets 1 (EWeb: the pictures' page 180
   ms -> 75, the decode 1.8 % slower); one whose poll is dear keeps 16 */
extern int pic_scale_poll_rows;

/* ---- a baseline JPEG decoded on the Falcon's DSP (PIC_LIBJPEG builds;
   dsp/jpeg.a56) ---- */
typedef struct {
	/* get the DSP and start a program on it (PIC_DSP_JPEG: dsp/jpeg.a56,
	   PIC_DSP_DITHER: dsp/dither.a56; its bootstrap part and the rest):
	   1 loaded now, 2 it was there already (left clean); 0 if the DSP
	   couldn't be had */
	int (*begin)(int prog);
	/* let it go; clean: the program is back at its commands (the next
	   picture needn't load it again) */
	void (*end)(int clean);
	void (*put)(const unsigned long *w, long n);	/* n words to the DSP */
	/* n words of 16 bits to the DSP (the scan's bytes, two to a word: as
	   $00xxxx there; a port write of 2 bytes, not 3) */
	void (*put16)(const unsigned short *w, long n);
	/* n pixels to the DSP: each $00vvvv, or with an alpha (not NULL)
	   $01vvvv where it is under 128 */
	void (*putpx)(const unsigned short *px, const unsigned char *alpha, long n);
	/* an MCU's word from the DSP: 0, and then rows of cols words, pitch
	   apart, their low 16 bits (pitch in pixels) or their 3 bytes (pitch
	   in bytes), read into d; else the word (the DSP asks for data) */
	unsigned long (*get16)(unsigned short *d, int cols, int rows, long pitch);
	unsigned long (*get24)(unsigned char *d, int cols, int rows, long pitch);
	/* n words of 3 bytes each to the DSP, from b (a PNG's R G B row);
	   NULL in a port without it (the 68030 unfilters PNGs) */
	void (*put24)(const unsigned char *b, long n);
} PIC_DSP;
#define PIC_DSP_JPEG   0
#define PIC_DSP_DITHER 1
#define PIC_DSP_PNG    2		/* dsp/png.a56 */
/* set by the program where it may use the DSP (atari/dspjpeg.c's
   dspjpeg_port), NULL: the 68030 does it all. The first JPEG decoded
   with it checks it on a known picture; if the DSP gets it wrong, or
   ever stops answering, the 68030 does them from then on */
extern const PIC_DSP *pic_dsp;
/* put and the gets set it when the DSP stops answering, and then do
   nothing */
extern int pic_dsp_failed;
/* atari/dspjpeg.c: the DSP given back where a picture's decode holds it,
   for a terminate or crash handler; weak, so a program without the DSP
   tests it first: if (pic_dsp_give_back) pic_dsp_give_back(); */
extern void pic_dsp_give_back(void) __attribute__((weak));
extern unsigned long pic_dsp_bad;	/* dspjpeg.c: the refused destination of a DSP picture (0: none) */
/* 1 (as it starts): the DSP shrinks a JPEG shown smaller too, sending
   only the pixels shown; 0: it sends them all, for the scaler (the tests
   compare the two) */
extern int pic_dsp_shrink;
/* 1 (as it starts): pic_dither has the DSP dither too (16 colours and
   more, pictures big enough to be worth it); 0: the 68030 (the tests
   compare the two) */
extern int pic_dsp_dither;
/* 1 (as it starts): an 8-bit R G B PNG (not interlaced, no
   transparency) is unfiltered and scaled on the DSP (dsp/png.a56), where
   the port has put24; 0: the 68030 (the tests compare the two) */
extern int pic_dsp_png;
/* those PNGs of fewer source pixels than this the 68030's all the same: the
   DSP's start costs more than it saves (65536; 0: every one, the tests) */
extern long pic_dsp_png_min;
extern int pic_gif_own;		/* 0: every GIF through libnsgif (for the tests) */
/* where those PNGs are unfiltered: "DSP", "68030" (not to be had, or it
   failed its check or stopped answering), "-" (not tried yet) */
const char *pic_png_state(void);
/* where pictures are dithered (16 colours and more): "DSP", "68030"
   (not to be had, or it failed its check or stopped answering), "-" (not
   tried yet) */
const char *pic_dither_state(void);
/* where JPEGs are transformed: "DSP", "68030" (not to be had, or it
   failed), "-" (not tried yet); "68000" in TJpgDec's builds */
const char *pic_dsp_state(void);

/* ---- the screen's colours ---- */
typedef struct {
	int n;				/* pens, 2 .. 256 */
	unsigned char rgb[256][3];	/* each pen's colour */
	/* 32 x 32 x 32: a colour to its nearest pen + 1 (0: not worked out
	   yet), each component from -128 to 383 in steps of 16 (past the
	   cube's edges too, for the dither's errors); only for more than 4
	   pens (a monochrome ST's 32 KB back), NULL: each worked out */
	unsigned char *near;
	unsigned char order[256];	/* the pens sorted by their red */
	/* (last, as PIC.OVL reads a program's PIC_PAL by its places)
	   pic_pal_soft's share, in sixteenths; 0: 16, all of it */
	unsigned char soft;
} PIC_PAL;
/* n pens of these colours. A PIC_PAL starts zeroed (static, or memset)
   and may be made again; pic_pal_free gives its table back */
void pic_pal_init(PIC_PAL *pal, int n, const unsigned char rgb[][3]);
void pic_pal_free(PIC_PAL *pal);
/* Soft (decided 21 Nov 2026, EContact's photos): the share of each pixel's
   error the dithers pass on, in sixteenths, 1 to 16 (0 or 16: all of it,
   Floyd-Steinberg as it always was, byte for byte, at no cost). Less is
   less grain where the palette has no near colour (a pastel among 256's
   6-level cube, anything on 16), for a colour a little off. Every dither
   takes it: pic_dither, pic_dither_row and the DSP's (PIC.OVL 1.3 on;
   with an older one a soft dither is the 68030's, the same pens). EContact
   asks for 12 on 16 pens and 8 on more; off unless asked. pic_pal_init
   leaves it as it is */
void pic_pal_soft(PIC_PAL *pal, int sixteenths);
/* the pen nearest a colour (to 4 bits a component; -128..383 each) */
int pic_pal_nearest(PIC_PAL *pal, int r, int g, int b);
/* the picture as pens, Floyd-Steinberg (serpentine; a colour wanted past
   the cube's edges finds the pen that lies that way); out has w * h
   bytes. The pixels the alpha leaves less than half solid are given pen
   0 (they aren't drawn) and carry no error. pic_poll is called every 16
   rows (pic_dither's own; the scaler's is pic_scale_poll_rows): 1 done, 0 when it stopped it (out then partly made) */
int pic_dither(const PIC *p, PIC_PAL *pal, unsigned char *out);
/* the DSP's alone (PIC_OVL_BUILD: PIC.OVL's build): 1 done, 0 the 68030 must */
int pic_dither_dsp(const PIC *p, PIC_PAL *pal, unsigned char *out);
int pic_dither_dsp_prepare(PIC_PAL *pal);	/* its check now: 1 the DSP will */
/* the same a piece a call (PIC.OVL's prepare_step): -1 call again, then 1
   or 0 as pic_dither_dsp_prepare; NULL stops one under way. _forget: as
   if never checked (the tests) */
int pic_dither_dsp_prepare_step(PIC_PAL *pal);
void pic_dither_dsp_forget(void);
/* the same a row at a time, for a picture that isn't whole in memory: rows
   of w pixels (5-6-5, alpha or NULL) given top to bottom, each one's pens
   to out (w bytes); the same pens as pic_dither's for the same rows (not
   the DSP's way). NULL when its state (some 150 bytes) can't be had;
   without room for two rows' errors, each pixel's nearest pen, as
   pic_dither then does */
typedef struct pic_dither_rows PIC_DITHER;
PIC_DITHER *pic_dither_open(long w, PIC_PAL *pal);
void pic_dither_row(PIC_DITHER *dt, const unsigned short *px, const unsigned char *alpha, unsigned char *out);
void pic_dither_close(PIC_DITHER *dt);
/* Sharp (decided 5 Nov 2026, EPDF's first): from here each pixel its
   nearest pen, no dither, as without room for the errors. For a picture
   of few colours (a screenshot, a diagram) on 16 colours or fewer, whose
   letters a dither makes dots; photos keep the dither (the caller
   decides: EPDF, a palette of up to 128 colours). Off unless asked */
void pic_dither_sharp(PIC_DITHER *dt);

#endif
