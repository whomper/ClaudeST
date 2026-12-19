/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * arith.c - the 68000's multiply and divide for the picture overlay's
 * 68000 build, in place of libgcc's: the 68000 multilib's __divsi3 calls
 * with bsr.l, a 68020 instruction (EPDF found it). The division is
 * common/atari/tos.c's (two divu.w for a divisor of 16 bits); the multiply
 * three mulu.w.
 */
unsigned long __udivsi3(unsigned long a, unsigned long b);
unsigned long __umodsi3(unsigned long a, unsigned long b);
long __divsi3(long a, long b);
long __modsi3(long a, long b);

/* a * b, the low 32 bits: one mulu.w when both fit in 16 bits (most of
   them: the DSP JPEG's feed spent 1.6 s of a 1280 x 960 picture here),
   else three. In assembler: gcc made (unsigned long)short * short in C
   into a call to __mulsi3 itself, which recursed until the stack ran out */
#ifndef __mcoldfire__
__asm__(
	"	.text\n"
	"	.globl	__mulsi3\n"
	"__mulsi3:\n"
	"	move.l	4(%sp),%d0\n"
	"	move.l	8(%sp),%d1\n"
	"	move.l	%d0,%a0\n"		/* (a0, a1: the caller's to lose) */
	"	move.l	%d1,%a1\n"
	"	swap	%d0\n"
	"	swap	%d1\n"
	"	or.w	%d0,%d1\n"
	"	bne.s	1f\n"
	"	move.l	%a0,%d0\n"		/* both below 65536 */
	"	move.l	%a1,%d1\n"
	"	mulu.w	%d1,%d0\n"
	"	rts\n"
	"1:	move.l	%a0,%d0\n"
	"	move.l	%a1,%d1\n"
	"	move.l	%d2,-(%sp)\n"
	"	move.l	%d0,%d2\n"
	"	swap	%d2\n"			/* ah */
	"	mulu.w	%d1,%d2\n"		/* ah * bl */
	"	swap	%d1\n"			/* bh */
	"	mulu.w	%d0,%d1\n"		/* bh * al */
	"	add.w	%d1,%d2\n"		/* the middle's low word is all that counts */
	"	swap	%d2\n"
	"	clr.w	%d2\n"
	"	move.l	%a1,%d1\n"
	"	mulu.w	%d1,%d0\n"		/* al * bl */
	"	add.l	%d2,%d0\n"
	"	move.l	(%sp)+,%d2\n"
	"	rts\n");
#endif

static unsigned long udivmod(unsigned long n, unsigned long d, unsigned long *rem)
{
	unsigned long q = 0, bit = 1;
	if (d && d < 0x10000UL) {
		unsigned long t = n >> 16, q1, q0;
		__asm__("divu.w %1,%0" : "+d"(t) : "d"(d));
		q1 = t & 0xffff;
		t = (t & 0xffff0000UL) | (n & 0xffff);
		__asm__("divu.w %1,%0" : "+d"(t) : "d"(d));
		q0 = t & 0xffff;
		*rem = t >> 16;
		return (q1 << 16) | q0;
	}
	if (d == 0) {
		*rem = n;
		return 0xffffffffUL;
	}
	while (d < n && !(d & 0x80000000UL)) {
		d <<= 1;
		bit <<= 1;
	}
	while (bit) {
		if (n >= d) {
			n -= d;
			q |= bit;
		}
		d >>= 1;
		bit >>= 1;
	}
	*rem = n;
	return q;
}

unsigned long __udivsi3(unsigned long a, unsigned long b)
{
	unsigned long r;
	return udivmod(a, b, &r);
}

unsigned long __umodsi3(unsigned long a, unsigned long b)
{
	unsigned long r;
	udivmod(a, b, &r);
	return r;
}

long __divsi3(long a, long b)
{
	unsigned long r;
	int neg = (a < 0) ^ (b < 0);
	unsigned long q = udivmod(a < 0 ? -(unsigned long)a : (unsigned long)a,
				  b < 0 ? -(unsigned long)b : (unsigned long)b, &r);
	return neg ? -(long)q : (long)q;
}

long __modsi3(long a, long b)
{
	unsigned long r;
	udivmod(a < 0 ? -(unsigned long)a : (unsigned long)a,
		b < 0 ? -(unsigned long)b : (unsigned long)b, &r);
	return a < 0 ? -(long)r : (long)r;
}
