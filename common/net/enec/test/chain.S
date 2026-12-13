/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
|
| chain.S - CHAIN.PRG, a test stand-in, started in AUTO before STING.PRG:
| a Timer C hook below STinG's and AERANEC's in the chain that, every
| EVERY ticks, lets TOS's handler run and then keeps the machine busy for
| STEPS of Timer C's 26 us steps at the IPL of the code the tick
| interrupted (as STinG does for its poll, and as a slow machine's longer
| poll or another driver would). Only where the tick interrupted IPL 3 or
| less, as STinG. Then it stays resident.
|
| 68000 code: m68k-linux-gnu-gcc -m68000.
EVERY	= 4
STEPS	= 300			| 7.8 ms
TCDR	= 0xfffffa23

	.text
	.globl	_start
_start:
	move.l	4(%sp),%a0		| the basepage
	move.l	12(%a0),%d7		| text
	add.l	20(%a0),%d7		| data
	add.l	28(%a0),%d7		| bss
	add.l	#256,%d7
	pea	hook(%pc)
	move.w	#69,-(%sp)		| Setexc(Timer C)
	move.w	#5,-(%sp)
	trap	#13
	addq.l	#8,%sp
	move.l	%d0,old
	pea	msg(%pc)
	move.w	#9,-(%sp)		| Cconws
	trap	#1
	addq.l	#6,%sp
	clr.w	-(%sp)
	move.l	%d7,-(%sp)
	move.w	#49,-(%sp)		| Ptermres
	trap	#1

	.long	0x58425241		| 'XBRA'
	.long	0x43484149		| 'CHAI'
old:	.long	0
hook:
	addq.w	#1,cnt
	cmp.w	#EVERY,cnt
	bcs.s	9f
	clr.w	cnt
	tas	busy
	bne.s	9f
	move.w	%d0,-(%sp)
	move.w	2(%sp),%d0		| the interrupted code's SR
	and.w	#0x0700,%d0
	cmp.w	#0x0300,%d0
	move.w	(%sp)+,%d0
	bhi.s	8f
	tst.w	(0x59e).w		| _longframe
	beq.s	1f
	move.w	#0x0114,-(%sp)
1:	pea	after(%pc)
	move.w	%sr,-(%sp)
	move.l	old(%pc),-(%sp)
	rts
8:	sf	busy
9:	move.l	old(%pc),-(%sp)
	rts
after:					| TOS's handler done: the frame below is the tick's
	movem.l	%d0-%d2,-(%sp)
	move.w	12(%sp),%d0
	or.w	#0x2000,%d0
	move.w	%d0,%sr
	move.w	#STEPS,%d2
	move.b	(TCDR).w,%d1
1:	move.b	(TCDR).w,%d0
	cmp.b	%d0,%d1
	beq.s	1b
	move.b	%d0,%d1
	subq.w	#1,%d2
	bne.s	1b
	movem.l	(%sp)+,%d0-%d2
	sf	busy
	rte

msg:	.asciz	"CHAIN: a slow Timer C hook below STinG\r\n"
	.data
cnt:	.word	0
busy:	.byte	0
	.even
