| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 AERA | Erez Yaary
|
| netcopy.S - the card's data port (an RTL8019AS on the cartridge port,
| NE2000's register 0x10) read and written n bytes at a time, unrolled
| eight to a turn. 68000 code (68030 too): supervisor mode, the data cache
| off (nettest.c).
|
| void ne_in(u8 *dst, long n): each byte a read at $FA0000 + 0x10 * 512.
| void ne_out(const u8 *src, long n): each byte a read at $FB0000 +
| 0x10 * 512 + byte * 2 (the port can't be written: the byte goes on the
| address lines).

DATA_RD = 0xfa2000
DATA_WR = 0xfb2000

	.text
	.globl	ne_in
ne_in:
	move.l	4(%sp),%a1
	move.l	8(%sp),%d0
	lea	DATA_RD,%a0
	move.l	%d0,%d1
	and.w	#7,%d1			| the odd ones first
	bra.s	2f
1:	move.b	(%a0),(%a1)+
2:	dbra	%d1,1b
	lsr.l	#3,%d0
	bra.s	4f
3:	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
	move.b	(%a0),(%a1)+
4:	dbra	%d0,3b
	rts

	.globl	ne_out
ne_out:
	move.l	%d2,-(%sp)
	move.l	8(%sp),%a1
	move.l	12(%sp),%d0
	lea	DATA_WR,%a0
	moveq	#0,%d1
	move.l	%d0,%d2
	and.w	#7,%d2
	bra.s	2f
1:	move.b	(%a1)+,%d1
	add.w	%d1,%d1
	tst.b	0(%a0,%d1.w)
	moveq	#0,%d1
2:	dbra	%d2,1b
	lsr.l	#3,%d0
	bra.s	4f
	.macro	ONE
	move.b	(%a1)+,%d1
	add.w	%d1,%d1
	tst.b	0(%a0,%d1.w)
	moveq	#0,%d1
	.endm
3:	ONE
	ONE
	ONE
	ONE
	ONE
	ONE
	ONE
	ONE
4:	dbra	%d0,3b
	move.l	(%sp)+,%d2
	rts

| u32 csum_acc(const u8 *p, long n, u32 sum): the Internet checksum's sum
| of p's big-endian 16-bit words (an odd last byte as its high half) added
| to sum, 32 bits with the carries folded in (the caller folds to 16). p
| even. 68000 code: longs added with addx, 64 bytes a turn.
	.globl	csum_acc
csum_acc:
	movem.l	%d2-%d3,-(%sp)
	move.l	12(%sp),%a0
	move.l	16(%sp),%d1
	move.l	20(%sp),%d0
	move.l	%d1,%d2
	lsr.l	#6,%d2			| 64-byte blocks
	moveq	#0,%d3
	add.l	%d3,%d3			| X clear
	bra.s	2f
	.macro	ADDL
	move.l	(%a0)+,%d3
	addx.l	%d3,%d0
	.endm
1:	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
	ADDL
2:	dbra	%d2,1b
	moveq	#0,%d3
	addx.l	%d3,%d0			| the last carry
	moveq	#63,%d2
	and.w	%d1,%d2
	lsr.w	#2,%d2			| longs left
	moveq	#0,%d3
	add.l	%d3,%d3			| X clear
	bra.s	4f
3:	move.l	(%a0)+,%d3
	addx.l	%d3,%d0
4:	dbra	%d2,3b
	moveq	#0,%d3
	addx.l	%d3,%d0
	btst	#1,%d1			| a word left
	beq.s	5f
	moveq	#0,%d3
	move.w	(%a0)+,%d3
	add.l	%d3,%d0
	moveq	#0,%d3
	addx.l	%d3,%d0
5:	btst	#0,%d1			| a byte left
	beq.s	6f
	moveq	#0,%d3
	move.b	(%a0),%d3
	lsl.w	#8,%d3
	add.l	%d3,%d0
	moveq	#0,%d3
	addx.l	%d3,%d0
6:	movem.l	(%sp)+,%d2-%d3
	rts
