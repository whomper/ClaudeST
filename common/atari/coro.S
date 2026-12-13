/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
| coro.S - a long job on a stack of its own (coro.h), for the 68000 and
| up and the ColdFire. coro_switch is EPDF's (its src/gem/coro.S): d2-d7
| and a2-a6 are the registers a C function keeps for its caller: they go
| on the stack being left, its stack pointer into *from, and the other
| stack's come back from *to. coro_start, coro_resume and coro_yield are
| one job's on top of it: EPDF's coro_start with the stack filled a long
| at a time (coro_start_long), its job's "done" flag, and its two
| switches, to the job and back.
|
| Written in instructions a 68000, a 68030 and a ColdFire all have, but
| for coro_switch's movem (its ColdFire edition as EPDF's): no dbra, no
| memory-to-memory move, no cmp.w.

#if defined(__mcoldfire__) && defined(__mcffpu__)
#define CORO_WORDS (11 + 12)
#else
#define CORO_WORDS 11
#endif
#define CORO_MIN 512

	.text
	.globl	coro_switch
coro_switch:
	move.l	4(%sp),%a0		| from
	move.l	8(%sp),%a1		| to
#ifdef __mcoldfire__
| the FireBee's edition: a ColdFire's movem has no -(sp) or (sp)+, and
| with its FPU fp2-fp7 are kept for the caller too (coro.h's CORO_WORDS)
	lea	-44(%sp),%sp
	movem.l	%d2-%d7/%a2-%a6,(%sp)
#ifdef __mcffpu__
	lea	-48(%sp),%sp
	fmovem.d %fp2-%fp7,(%sp)
#endif
	move.l	%sp,(%a0)
	move.l	(%a1),%sp
#ifdef __mcffpu__
	fmovem.d (%sp),%fp2-%fp7
	lea	48(%sp),%sp
#endif
	movem.l	(%sp),%d2-%d7/%a2-%a6
	lea	44(%sp),%sp
	rts
#else
	movem.l	%d2-%d7/%a2-%a6,-(%sp)	| 11 registers, 44 bytes
	move.l	%sp,(%a0)
	move.l	(%a1),%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
#endif

| int coro_start(void (*fn)(void *), void *arg, void *stack, long size):
| the stack filled with 0xA5 (for coro_used), then made so that the first
| switch to it goes to coro_entry, which calls fn(arg). 1 done; 0 a job
| under way, or too small a stack
	.globl	coro_start
coro_start:
	tst.l	job_on
	bne	.Lrefuse
	move.l	16(%sp),%d0		| size
	cmp.l	#CORO_MIN,%d0
	blt	.Lrefuse
	move.l	12(%sp),%d1		| stack
	add.l	%d1,%d0
	and.l	#-4,%d0
	move.l	%d0,%a0			| its top, long-aligned
	addq.l	#3,%d1
	and.l	#-4,%d1
	move.l	%d1,%a1			| its bottom, long-aligned
	move.l	#0xA5A5A5A5,%d1
.Lfill:
	cmpa.l	%a0,%a1
	bcc	.Lfilled
	move.l	%d1,(%a1)+
	bra	.Lfill
.Lfilled:
	clr.l	-(%a0)			| fn's return address: never used
	move.l	#coro_entry,-(%a0)	| where coro_switch's rts goes
	moveq	#CORO_WORDS-1,%d1
.Lclear:
	clr.l	-(%a0)			| d2-d7, a2-a6 (and fp2-fp7)
	subq.l	#1,%d1
	bpl	.Lclear
	move.l	%a0,job_co
	move.l	4(%sp),%d0
	move.l	%d0,job_fn
	move.l	8(%sp),%d0
	move.l	%d0,job_arg
	moveq	#1,%d0
	move.l	%d0,job_on		| waiting for its first coro_resume
	rts
.Lrefuse:
	moveq	#0,%d0
	rts

| the job's first instructions, on its own stack: fn(arg), then the job
| has ended and goes back to the main stack for good
coro_entry:
	move.l	job_arg,-(%sp)
	move.l	job_fn,%a0
	jsr	(%a0)
	addq.l	#4,%sp
	clr.l	job_on			| ended: coro_resume never comes back here
	pea	main_co
	pea	job_co
	bsr	coro_switch
	bra	coro_entry		| (never reached)

| int coro_resume(void): to the job's stack, until it yields (1) or ends (0)
	.globl	coro_resume
coro_resume:
	move.l	job_on,%d0
	subq.l	#1,%d0
	bne	.Lnone			| none (0), or called from the job (2)
	moveq	#2,%d0
	move.l	%d0,job_on		| running
	pea	job_co
	pea	main_co
	bsr	coro_switch
	addq.l	#8,%sp
	move.l	job_on,%d0		| 1 it yielded, 0 it ended
	rts
.Lnone:
	moveq	#0,%d0
	rts

| void coro_yield(void): from the job, back to the main stack (its
| coro_resume says 1); nothing when no job is running
	.globl	coro_yield
coro_yield:
	moveq	#2,%d0
	cmp.l	job_on,%d0
	bne	.Lout
	moveq	#1,%d0
	move.l	%d0,job_on		| waiting again
	pea	main_co
	pea	job_co
	bsr	coro_switch
	addq.l	#8,%sp
.Lout:
	rts

	.bss
	.balign	4
main_co:	.space	4		| the main stack's CORO, while the job runs
job_co:		.space	4		| the job's, while the main stack runs
job_fn:		.space	4
job_arg:	.space	4
job_on:		.space	4		| 0 none, 1 waiting, 2 running
