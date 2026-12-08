| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 AERA | Erez Yaary
|
| const u8 *vid_frame(const u8 *src, u8 *row, long stride, long upr, long shift)
|
| One frame of a .VID (videnc.py) onto the screen: src at the frame's u16
| run count (past its u32 length), row the window's first line, stride the
| screen's bytes a line, upr the window's groups a row, shift log2 of a
| group's bytes (1 mono, 3 st4, 4 f8, 5 tc16). Each run: u16 skip (groups
| from the last run's end, in row order), u16 count, then the bytes,
| copied a long at a time (a move.l (a0)+,(a2)+ is 20 cycles on a 68000:
| 5 a byte; eight to a turn of dbra), a word for the odd one out. Returns
| src past the frame. 68000 code: no multiply or divide, word-aligned
| moves only (every run's data starts on an even byte). Empty for the
| ColdFire, whose code is vidcopy_cf.c's.

#ifndef __mcoldfire__
	.text
	.globl	vid_frame
vid_frame:
	movem.l	%d2-%d7/%a2,-(%sp)
	move.l	32(%sp),%a0		| src
	move.l	36(%sp),%a1		| the current row's start
	move.l	40(%sp),%d5		| stride
	move.l	44(%sp),%d6		| groups a row
	move.l	48(%sp),%d7		| shift
	move.w	(%a0)+,%d4		| runs
	moveq	#0,%d3			| x, in groups, within the row
	bra.s	9f
1:	add.w	(%a0)+,%d3		| skip
2:	cmp.w	%d6,%d3			| past the row's end: the next rows
	blo.s	3f
	sub.w	%d6,%d3
	add.l	%d5,%a1
	bra.s	2b
3:	moveq	#0,%d0
	move.w	%d3,%d0
	lsl.l	%d7,%d0
	lea	0(%a1,%d0.l),%a2		| where the run goes
	moveq	#0,%d2
	move.w	(%a0)+,%d2		| count
	add.w	%d2,%d3
	lsl.l	%d7,%d2			| bytes
	moveq	#2,%d0
	and.w	%d2,%d0			| a word left over (mono's odd group)
	lsr.l	#2,%d2			| longs
	moveq	#7,%d1
	and.w	%d2,%d1
	lsr.l	#3,%d2			| turns of eight
	add.w	%d1,%d1
	neg.w	%d1
	jmp	5f(%pc,%d1.w)		| the odd longs first
4:	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
5:	dbra	%d2,4b
	tst.w	%d0
	beq.s	9f
	move.w	(%a0)+,(%a2)+
9:	dbra	%d4,1b
	move.l	%a0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2
	rts

| const u8 *vid_frame6(const u8 *src, u8 *row, long stride, long upr)
|
| The same for f6 (EVideo, 256 colours with the family's picture pens
| 192-255: guidelines 5.2): each group comes as its six low planes, 12
| bytes, and goes to the screen's 16-byte group of 8 interleaved planes,
| planes 6 and 7 all ones (pens 192 and up). A quarter fewer bytes on the
| network than f8. 68000 code: a group is three move.l and one of all
| ones (20 + 20 + 20 + 12 cycles).

	.section .text.vid_frame6,"ax"	| (its own: a program that doesn't call it links without it)
	.globl	vid_frame6
vid_frame6:
	movem.l	%d2-%d7/%a2,-(%sp)
	move.l	32(%sp),%a0		| src
	move.l	36(%sp),%a1		| the current row's start
	move.l	40(%sp),%d5		| stride
	move.l	44(%sp),%d6		| groups a row
	moveq	#-1,%d7			| planes 6 and 7
	move.w	(%a0)+,%d4		| runs
	moveq	#0,%d3			| x, in groups, within the row
	bra.s	9f
1:	add.w	(%a0)+,%d3		| skip
2:	cmp.w	%d6,%d3			| past the row's end: the next rows
	blo.s	3f
	sub.w	%d6,%d3
	add.l	%d5,%a1
	bra.s	2b
3:	moveq	#0,%d0
	move.w	%d3,%d0
	lsl.l	#4,%d0
	lea	0(%a1,%d0.l),%a2	| where the run goes
	move.w	(%a0)+,%d2		| count
	add.w	%d2,%d3
	bra.s	5f
4:	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	(%a0)+,(%a2)+
	move.l	%d7,(%a2)+
5:	dbra	%d2,4b
9:	dbra	%d4,1b
	move.l	%a0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2
	rts
#endif
