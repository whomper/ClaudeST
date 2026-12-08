/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
| tcyuv_s.S - tc_yuv_row's pixels in assembly (tcyuv.h; tcyuv.c says when):
| the same tables and the same sums as the C, so the same bytes (tests/tcyuv
| compares them, pixel for pixel, under QEMU's 68060, 68040 and ColdFire),
| for the screens of 2 bytes a pixel (the Falcon's 5-6-5, 15 bits) and of 4
| (32 bits), each in Motorola's order. A 68020 or better (the CT63's 68060,
| the V4SA's 68080, a 68040) or the FireBee's ColdFire (-mcpu=5475: its
| mvz and mvs for the 68020's moveq and move, ext): a program's 68000 build
| carries the 68020's, and tcyuv.c calls it only where _CPU says 20 or
| more.
|
|   void tc_yuv_run2(const TC_YUV *t, int line, const uint8_t *y,
|                    const uint8_t *u, const uint8_t *v, uint8_t *dst, long n)
|   void tc_yuv_run4(the same)
|
| n pixels, a multiple of 4 and more than 0: four at a time, two pairs that
| share their U and V, each pixel's dither the row's (line & 3) and its
| column's (0 to 3). For each colour the table's place with the dither
| added (t->r + dr[k]) is worked out once a row, 12 of them on the stack:
| t->r[c + dr[k]] is that place's [c], so a pixel is its Y's sum, then for
| each colour the clip, the table and an or.
|
| The C's sums are ints: yy + bu reaches 34239 (Y 235, U 240), past a word,
| so each table's word is taken sign-extended to a long and summed as one.

#if defined(__mcoldfire__)
| (the ColdFire: mvz.b and mvs.w)
#define ZB(src, dn)	mvz.b src, dn
#define SW(src, dn)	mvs.w src, dn
#else
	.cpu	68020
#define ZB(src, dn)	moveq #0, dn; move.b src, dn
#define SW(src, dn)	move.w src, dn; ext.l dn
#endif
| a byte into d0 or d7, whose upper 24 bits stay 0 the whole row
#define B0(src, dn)	move.b src, dn

| TC_YUV's parts (tcyuv.h; tcyuv.c's _Static_assert keeps them so)
#define T_Y	4
#define T_RV	516
#define T_GU	1028
#define T_GV	1540
#define T_BU	2052
#define T_CLIP	2564
#define T_R	3588
#define T_G	4740
#define T_B	5892
#define T_DR	7044		/* dg 16 on, db 32 */
#define TF_FILL	524		/* TC_FORM's fill */

| the frame: 12 places (r, g, b each for k 0..3), the fill (4 bytes'), the count;
| then d2-d7/a2-a6 (44), the return, the arguments
#define F_R	0
#define F_G	16
#define F_B	32
#define F_FILL	48
#define F_N	52
#define FRAME	56
#define ARG	(FRAME + 44 + 4)
#define A_T	(ARG + 0)
#define A_LINE	(ARG + 4)
#define A_Y	(ARG + 8)
#define A_U	(ARG + 12)
#define A_V	(ARG + 16)
#define A_DST	(ARG + 20)
#define A_N	(ARG + 24)

| a pixel: its Y's sum in d5, then each colour clipped, its table's word at
| the place for dither k, or'ed into d1 (with the fill: the store's); d2
| rv, d3 gu + gv, d4 bu; a4 t, a5 clip + 384; d0 and d7 bytes alone
#define PIXEL(k, STORE) \
	B0((%a0)+, %d7); \
	SW(T_Y(%a4,%d7.l*2), %d5); \
	move.l	%d5, %d6; \
	add.l	%d2, %d6; \
	asr.l	#6, %d6; \
	B0((%a5,%d6.l), %d0); \
	movea.l	F_R+4*k(%sp), %a6; \
	move.l	(%a6,%d0.l*4), %d1; \
	move.l	%d5, %d6; \
	sub.l	%d3, %d6; \
	asr.l	#6, %d6; \
	B0((%a5,%d6.l), %d0); \
	movea.l	F_G+4*k(%sp), %a6; \
	or.l	(%a6,%d0.l*4), %d1; \
	move.l	%d5, %d6; \
	add.l	%d4, %d6; \
	asr.l	#6, %d6; \
	B0((%a5,%d6.l), %d0); \
	movea.l	F_B+4*k(%sp), %a6; \
	or.l	(%a6,%d0.l*4), %d1; \
	STORE

| a pair's U and V: d2 rv[V], d3 gu[U] + gv[V], d4 bu[U]
#define CHROMA \
	B0((%a2)+, %d7); \
	lea	(%a4,%d7.l*2), %a6; \
	SW(T_RV(%a6), %d2); \
	SW(T_GV(%a6), %d3); \
	B0((%a1)+, %d7); \
	lea	(%a4,%d7.l*2), %a6; \
	SW(T_GU(%a6), %d4); \
	add.l	%d4, %d3; \
	SW(T_BU(%a6), %d4)

| a colour's place for dither k: the table (at a1) + 4 * the dither's byte (at a0 + k)
#define PLACE(k, frame) \
	ZB(k(%a0), %d0); \
	lsl.l	#2, %d0; \
	lea	(%a1,%d0.l), %a6; \
	move.l	%a6, frame+4*k(%sp)

#define PLACES(frame) PLACE(0, frame); PLACE(1, frame); PLACE(2, frame); PLACE(3, frame)

#define ROW(name, STORE) \
	.globl	name; \
	.even; \
name: \
	lea	-(FRAME + 44)(%sp), %sp; \
	movem.l	%d2-%d7/%a2-%a6, FRAME(%sp); \
	movea.l	A_T(%sp), %a4; \
	move.l	A_LINE(%sp), %d0; \
	moveq	#3, %d1; \
	and.l	%d1, %d0; \
	lsl.l	#2, %d0; \
	lea	T_DR(%a4), %a0; \
	adda.l	%d0, %a0; \
	lea	T_R(%a4), %a1; \
	PLACES(F_R); \
	lea	16(%a0), %a0; \
	lea	T_G(%a4), %a1; \
	PLACES(F_G); \
	lea	16(%a0), %a0; \
	lea	T_B(%a4), %a1; \
	PLACES(F_B); \
	movea.l	(%a4), %a6; \
	move.l	TF_FILL(%a6), F_FILL(%sp); \
	moveq	#0, %d0; \
	moveq	#0, %d7; \
	move.l	A_N(%sp), %d0; \
	lsr.l	#2, %d0; \
	move.l	%d0, F_N(%sp); \
	movea.l	A_Y(%sp), %a0; \
	movea.l	A_U(%sp), %a1; \
	movea.l	A_V(%sp), %a2; \
	movea.l	A_DST(%sp), %a3; \
	lea	T_CLIP+384(%a4), %a5; \
1: \
	CHROMA; \
	PIXEL(0, STORE); \
	PIXEL(1, STORE); \
	CHROMA; \
	PIXEL(2, STORE); \
	PIXEL(3, STORE); \
	subq.l	#1, F_N(%sp); \
	bne	1b; \
	movem.l	FRAME(%sp), %d2-%d7/%a2-%a6; \
	lea	(FRAME + 44)(%sp), %sp; \
	rts

| (the pixel stored: GAS's macros, a comma in an argument being cpp's divider)
| (2 bytes: tcyuv.c takes it here only with no fill)
	.macro	store2
	move.w	%d1, (%a3)+
	.endm
	.macro	store4
	or.l	F_FILL(%sp), %d1
	move.l	%d1, (%a3)+
	.endm

	.text
	ROW(tc_yuv_run2, store2)
	ROW(tc_yuv_run4, store4)
