| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 AERA | Erez Yaary
| AES in IGE mode on the 68020/030 (and the 68060), with four T-tables a
| direction, for src/tlscrypto.c's tlsc_aes_ige (MTProto's AES-256-IGE).
|
| void ige030_enc(const uint32_t *skey, unsigned rounds, unsigned char *pa,
|                 unsigned char *pb, unsigned char *data, unsigned long nblk)
| void ige030_dec(the same)
| nblk whole blocks of data in place, each block b becoming
|     o = AES(b ^ pa[0..15]) ^ pb[0..15], then pa = o and pb = b:
| encryption with pa the previous ciphertext and pb the previous plaintext
| (c_i = E(p_i ^ c_{i-1}) ^ p_{i-1}), decryption with them the other way
| round (p_i = D(c_i ^ p_{i-1}) ^ c_{i-1}). skey: ige030_enc takes
| br_aes_keysched's words; ige030_dec br_aes_big_keysched_inv's with its
| round keys in the order they are used (the last first: tlscrypto.c turns
| them round). The tables: gcm_te and br_aes_S for encryption (as
| gcm030.S), ige_td and ige_is for decryption, all made by tlscrypto.c.
| As gcm030.S, the state lives on the stack as 16 bytes, so each table
| index is one byte load: 16 lookups a round of a byte load, a long load
| and an eor. TLSBENCH on Falcon-4 (16 MHz), AES-256: 299 cycles a byte
| encrypting, 302 decrypting; tlscrypto.c's C (BearSSL's aes_big a block
| at a time) 572 and 673.
	.text
	.globl	ige030_enc
	.globl	ige030_dec

| the frame: state 0..15, the last round's bytes 16..31, the block as it
| came 32..47 (sp), 11 saved registers, the return address, the arguments
SKEY	= 96
ROUNDS	= 100
PA	= 104
PB	= 108
DATA	= 112
NBLK	= 116

| one lookup: the table at \t indexed by state byte \o, into \r
	.macro	LK t, o, r
	move.b	\o(%sp),%d0
	move.l	(\t,%d0.w*4),%d1
	eor.l	%d1,\r
	.endm

| the last round's byte: the S-box at a4 of state byte \o, to byte \d
	.macro	SB o, d
	move.b	\o(%sp),%d0
	move.b	(%a4,%d0.w),\d(%sp)
	.endm

| the block's start: in, kept, XORed with pa and the first round key
	.macro	BEGIN
	move.l	SKEY(%sp),%a5
	move.l	PA(%sp),%a4
	movem.l	(%a6)+,%d4-%d7
	movem.l	%d4-%d7,32(%sp)
	move.l	(%a4)+,%d1
	eor.l	%d1,%d4
	move.l	(%a4)+,%d1
	eor.l	%d1,%d5
	move.l	(%a4)+,%d1
	eor.l	%d1,%d6
	move.l	(%a4),%d1
	eor.l	%d1,%d7
	move.l	(%a5)+,%d1
	eor.l	%d1,%d4
	move.l	(%a5)+,%d1
	eor.l	%d1,%d5
	move.l	(%a5)+,%d1
	eor.l	%d1,%d6
	move.l	(%a5)+,%d1
	eor.l	%d1,%d7
	movem.l	%d4-%d7,(%sp)
	move.l	ROUNDS(%sp),%d2
	subq.l	#2,%d2			| rounds - 1 full rounds
	.endm

| the block's end: the last round's bytes XORed with the last round key
| and pb, written over the block and to pa; pb the block as it came
	.macro	END
	movem.l	16(%sp),%d4-%d7
	move.l	(%a5)+,%d1
	eor.l	%d1,%d4
	move.l	(%a5)+,%d1
	eor.l	%d1,%d5
	move.l	(%a5)+,%d1
	eor.l	%d1,%d6
	move.l	(%a5),%d1
	eor.l	%d1,%d7
	move.l	PB(%sp),%a4
	move.l	(%a4)+,%d1
	eor.l	%d1,%d4
	move.l	(%a4)+,%d1
	eor.l	%d1,%d5
	move.l	(%a4)+,%d1
	eor.l	%d1,%d6
	move.l	(%a4),%d1
	eor.l	%d1,%d7
	movem.l	%d4-%d7,-16(%a6)
	move.l	PA(%sp),%a4
	movem.l	%d4-%d7,(%a4)
	movem.l	32(%sp),%d4-%d7
	move.l	PB(%sp),%a4
	movem.l	%d4-%d7,(%a4)
	.endm

ige030_enc:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	-48(%sp),%sp
	lea	gcm_te,%a0
	lea	1024(%a0),%a1
	lea	2048(%a0),%a2
	lea	3072(%a0),%a3
	move.l	DATA(%sp),%a6
	moveq	#0,%d0			| the index: its upper bits stay 0
	tst.l	NBLK(%sp)
	beq	.Ldone
.Leblock:
	BEGIN
.Leround:
	movem.l	(%a5)+,%d4-%d7		| the round's key, the lookups XORed in
	LK	%a0, 0, %d4
	LK	%a1, 5, %d4
	LK	%a2, 10, %d4
	LK	%a3, 15, %d4
	LK	%a0, 4, %d5
	LK	%a1, 9, %d5
	LK	%a2, 14, %d5
	LK	%a3, 3, %d5
	LK	%a0, 8, %d6
	LK	%a1, 13, %d6
	LK	%a2, 2, %d6
	LK	%a3, 7, %d6
	LK	%a0, 12, %d7
	LK	%a1, 1, %d7
	LK	%a2, 6, %d7
	LK	%a3, 11, %d7
	movem.l	%d4-%d7,(%sp)
	dbra	%d2,.Leround
	lea	br_aes_S,%a4		| the last round: the S-box alone
	SB	0, 16
	SB	5, 17
	SB	10, 18
	SB	15, 19
	SB	4, 20
	SB	9, 21
	SB	14, 22
	SB	3, 23
	SB	8, 24
	SB	13, 25
	SB	2, 26
	SB	7, 27
	SB	12, 28
	SB	1, 29
	SB	6, 30
	SB	11, 31
	END
	subq.l	#1,NBLK(%sp)
	bne	.Leblock
.Ldone:
	| the frame held the state, the last block's plaintext and ciphertext:
	| wiped before it is given back, as the scratch register that last held them
	moveq	#0,%d0
	move.l	%sp,%a0
	moveq	#11,%d1			| 12 longs: the 48 bytes
.Lwipe:
	move.l	%d0,(%a0)+
	dbra	%d1,.Lwipe
	moveq	#0,%d1
	lea	48(%sp),%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

ige030_dec:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	-48(%sp),%sp
	lea	ige_td,%a0
	lea	1024(%a0),%a1
	lea	2048(%a0),%a2
	lea	3072(%a0),%a3
	move.l	DATA(%sp),%a6
	moveq	#0,%d0
	tst.l	NBLK(%sp)
	beq	.Ldone
.Ldblock:
	BEGIN
.Ldround:
	movem.l	(%a5)+,%d4-%d7
	LK	%a0, 0, %d4
	LK	%a1, 13, %d4
	LK	%a2, 10, %d4
	LK	%a3, 7, %d4
	LK	%a0, 4, %d5
	LK	%a1, 1, %d5
	LK	%a2, 14, %d5
	LK	%a3, 11, %d5
	LK	%a0, 8, %d6
	LK	%a1, 5, %d6
	LK	%a2, 2, %d6
	LK	%a3, 15, %d6
	LK	%a0, 12, %d7
	LK	%a1, 9, %d7
	LK	%a2, 6, %d7
	LK	%a3, 3, %d7
	movem.l	%d4-%d7,(%sp)
	dbra	%d2,.Ldround
	lea	ige_is,%a4		| the last round: the inverse S-box alone
	SB	0, 16
	SB	13, 17
	SB	10, 18
	SB	7, 19
	SB	4, 20
	SB	1, 21
	SB	14, 22
	SB	11, 23
	SB	8, 24
	SB	5, 25
	SB	2, 26
	SB	15, 27
	SB	12, 28
	SB	9, 29
	SB	6, 30
	SB	3, 31
	END
	subq.l	#1,NBLK(%sp)
	bne	.Ldblock
	bra	.Ldone
	.section .note.GNU-stack,"",%progbits
