| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 AERA | Erez Yaary
| AES in counter mode on the 68020/030, with four T-tables (gcm_te, made
| by src/gcmfast.c), for TLS.OVL's AES-GCM records.
|
| uint32_t gcm030_ctr(const uint32_t *skey, unsigned rounds,
|                     const uint32_t *iv3, uint32_t cc,
|                     unsigned char *data, unsigned long nblk)
| nblk whole blocks of data XORed with AES(skey, iv3[0..2] || cc++), as
| BearSSL's br_aes_big_ctr_run (skey its br_aes_keysched words); answers
| the next counter. The state lives on the stack as 16 bytes, so each
| table index is one byte load (GCC's bfextu was three to four
| instructions): 16 lookups a round of a byte load, a long load and an
| eor. TLSBENCH on Falcon-4 (16 MHz): 213 cycles a byte, gcmfast.c's C
| 254 (GCC's), BearSSL's br_aes_big_ctr 293 to 354.
	.text
	.globl	gcm030_ctr
	.globl	gcm_te
	.globl	br_aes_S

| the frame: state 0..15, the last round's bytes 16..31 (sp), 11 saved
| registers, the return address, then the arguments
SKEY	= 80
ROUNDS	= 84
IV3	= 88
CC	= 92
DATA	= 96
NBLK	= 100

gcm030_ctr:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	-32(%sp),%sp
	lea	gcm_te,%a0
	lea	1024(%a0),%a1
	lea	2048(%a0),%a2
	lea	3072(%a0),%a3
	move.l	CC(%sp),%d3
	move.l	DATA(%sp),%a6
	moveq	#0,%d0			| the index: its upper bits stay 0
	tst.l	NBLK(%sp)
	beq	.Ldone
.Lblock:
	move.l	SKEY(%sp),%a5
	move.l	IV3(%sp),%a4
	movem.l	(%a5)+,%d4-%d7
	move.l	(%a4)+,%d1
	eor.l	%d1,%d4
	move.l	(%a4)+,%d1
	eor.l	%d1,%d5
	move.l	(%a4),%d1
	eor.l	%d1,%d6
	eor.l	%d3,%d7
	movem.l	%d4-%d7,(%sp)
	move.l	ROUNDS(%sp),%d2
	subq.l	#2,%d2			| rounds - 1 full rounds
.Lround:
	movem.l	(%a5)+,%d4-%d7		| the round's key, the lookups XORed in
	move.b	0(%sp),%d0
	move.l	(%a0,%d0.w*4),%d1
	eor.l	%d1,%d4
	move.b	5(%sp),%d0
	move.l	(%a1,%d0.w*4),%d1
	eor.l	%d1,%d4
	move.b	10(%sp),%d0
	move.l	(%a2,%d0.w*4),%d1
	eor.l	%d1,%d4
	move.b	15(%sp),%d0
	move.l	(%a3,%d0.w*4),%d1
	eor.l	%d1,%d4
	move.b	4(%sp),%d0
	move.l	(%a0,%d0.w*4),%d1
	eor.l	%d1,%d5
	move.b	9(%sp),%d0
	move.l	(%a1,%d0.w*4),%d1
	eor.l	%d1,%d5
	move.b	14(%sp),%d0
	move.l	(%a2,%d0.w*4),%d1
	eor.l	%d1,%d5
	move.b	3(%sp),%d0
	move.l	(%a3,%d0.w*4),%d1
	eor.l	%d1,%d5
	move.b	8(%sp),%d0
	move.l	(%a0,%d0.w*4),%d1
	eor.l	%d1,%d6
	move.b	13(%sp),%d0
	move.l	(%a1,%d0.w*4),%d1
	eor.l	%d1,%d6
	move.b	2(%sp),%d0
	move.l	(%a2,%d0.w*4),%d1
	eor.l	%d1,%d6
	move.b	7(%sp),%d0
	move.l	(%a3,%d0.w*4),%d1
	eor.l	%d1,%d6
	move.b	12(%sp),%d0
	move.l	(%a0,%d0.w*4),%d1
	eor.l	%d1,%d7
	move.b	1(%sp),%d0
	move.l	(%a1,%d0.w*4),%d1
	eor.l	%d1,%d7
	move.b	6(%sp),%d0
	move.l	(%a2,%d0.w*4),%d1
	eor.l	%d1,%d7
	move.b	11(%sp),%d0
	move.l	(%a3,%d0.w*4),%d1
	eor.l	%d1,%d7
	movem.l	%d4-%d7,(%sp)
	dbra	%d2,.Lround
	lea	br_aes_S,%a4		| the last round: the S-box alone
	move.b	0(%sp),%d0
	move.b	(%a4,%d0.w),16(%sp)
	move.b	5(%sp),%d0
	move.b	(%a4,%d0.w),17(%sp)
	move.b	10(%sp),%d0
	move.b	(%a4,%d0.w),18(%sp)
	move.b	15(%sp),%d0
	move.b	(%a4,%d0.w),19(%sp)
	move.b	4(%sp),%d0
	move.b	(%a4,%d0.w),20(%sp)
	move.b	9(%sp),%d0
	move.b	(%a4,%d0.w),21(%sp)
	move.b	14(%sp),%d0
	move.b	(%a4,%d0.w),22(%sp)
	move.b	3(%sp),%d0
	move.b	(%a4,%d0.w),23(%sp)
	move.b	8(%sp),%d0
	move.b	(%a4,%d0.w),24(%sp)
	move.b	13(%sp),%d0
	move.b	(%a4,%d0.w),25(%sp)
	move.b	2(%sp),%d0
	move.b	(%a4,%d0.w),26(%sp)
	move.b	7(%sp),%d0
	move.b	(%a4,%d0.w),27(%sp)
	move.b	12(%sp),%d0
	move.b	(%a4,%d0.w),28(%sp)
	move.b	1(%sp),%d0
	move.b	(%a4,%d0.w),29(%sp)
	move.b	6(%sp),%d0
	move.b	(%a4,%d0.w),30(%sp)
	move.b	11(%sp),%d0
	move.b	(%a4,%d0.w),31(%sp)
	movem.l	16(%sp),%d4-%d7
	move.l	(%a5)+,%d1
	eor.l	%d1,%d4
	move.l	(%a5)+,%d1
	eor.l	%d1,%d5
	move.l	(%a5)+,%d1
	eor.l	%d1,%d6
	move.l	(%a5),%d1
	eor.l	%d1,%d7
	eor.l	%d4,(%a6)+
	eor.l	%d5,(%a6)+
	eor.l	%d6,(%a6)+
	eor.l	%d7,(%a6)+
	addq.l	#1,%d3
	subq.l	#1,NBLK(%sp)
	bne	.Lblock
.Ldone:
	move.l	%d3,%d0
	lea	32(%sp),%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
	.section .note.GNU-stack,"",%progbits
