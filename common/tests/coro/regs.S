/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
| regs.S - tests/coro's check that a switch keeps a C caller's registers:
| long regs_call(int (*f)(void), long seed) sets d2-d7 and a2-a6 to seed,
| seed + 1, ... seed + 10, calls f (coro_resume from the main stack,
| coro_yield from the job) and looks at them after: 0 all kept, else the
| number (1 to 11) of the first that wasn't. With a ColdFire's FPU (the
| FireBee's edition) fp2-fp7 too, as seed + 11 ... seed + 16 (12 to 17).
| In instructions a 68000 and a ColdFire both have.

#if defined(__mcoldfire__) && defined(__mcffpu__)
#define FPB 48			/* the caller's fp2-fp7 saved too */
#else
#define FPB 0
#endif
	.text
	.globl	regs_call
regs_call:
	lea	-44(%sp),%sp
	movem.l	%d2-%d7/%a2-%a6,(%sp)
#if FPB
	lea	-48(%sp),%sp
	fmovem.d %fp2-%fp7,(%sp)
	move.l	52+FPB(%sp),%d0
	add.l	#11,%d0
	fmove.l	%d0,%fp2
	addq.l	#1,%d0
	fmove.l	%d0,%fp3
	addq.l	#1,%d0
	fmove.l	%d0,%fp4
	addq.l	#1,%d0
	fmove.l	%d0,%fp5
	addq.l	#1,%d0
	fmove.l	%d0,%fp6
	addq.l	#1,%d0
	fmove.l	%d0,%fp7
#endif
	move.l	48+FPB(%sp),%a0		| f
	move.l	52+FPB(%sp),%d0		| seed
	move.l	%d0,%d2
	addq.l	#1,%d0
	move.l	%d0,%d3
	addq.l	#1,%d0
	move.l	%d0,%d4
	addq.l	#1,%d0
	move.l	%d0,%d5
	addq.l	#1,%d0
	move.l	%d0,%d6
	addq.l	#1,%d0
	move.l	%d0,%d7
	addq.l	#1,%d0
	move.l	%d0,%a2
	addq.l	#1,%d0
	move.l	%d0,%a3
	addq.l	#1,%d0
	move.l	%d0,%a4
	addq.l	#1,%d0
	move.l	%d0,%a5
	addq.l	#1,%d0
	move.l	%d0,%a6
	jsr	(%a0)
	move.l	52+FPB(%sp),%d0
	moveq	#1,%d1
	cmp.l	%d2,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%d3,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%d4,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%d5,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%d6,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%d7,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%a2,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%a3,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%a4,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%a5,%d0
	bne	.Lbad
	addq.l	#1,%d0
	addq.l	#1,%d1
	cmp.l	%a6,%d0
	bne	.Lbad
#if FPB
	.irp	r,2,3,4,5,6,7
	addq.l	#1,%d0
	addq.l	#1,%d1
	fmove.l	%fp\r,%d2
	cmp.l	%d2,%d0
	bne	.Lbad
	.endr
#endif
	moveq	#0,%d1
.Lbad:
	move.l	%d1,%d0
#if FPB
	fmovem.d (%sp),%fp2-%fp7
	lea	48(%sp),%sp
#endif
	movem.l	(%sp),%d2-%d7/%a2-%a6
	lea	44(%sp),%sp
	rts
