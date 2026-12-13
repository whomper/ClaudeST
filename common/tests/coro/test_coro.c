/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * atari/coro.h's job: started, resumed and yielding (from deep in its
 * calls too, as pic_poll does), refused while one is under way or on too
 * small a stack, ended early by a flag and drained, its stack reused, the
 * bytes it used told; a resume from inside the job and a yield outside one
 * do nothing. On the build machine with coro_host.c (ucontext); with
 * -DCORO_BARE the same as a program of its own (no C library: Linux's
 * write and exit) with the real atari/coro.S, under qemu-m68k as a 68000,
 * a 68030 and a ColdFire, where regs.S also checks that each switch keeps
 * the C caller's registers.
 *   make test, make test68k
 */
#include "coro.h"

#ifdef CORO_BARE
/* ---- no C library: Linux's system calls (trap #0) ---- */
static long sys(long n, long a, long b, long c)
{
	register long d0 __asm__("d0") = n;
	register long d1 __asm__("d1") = a;
	register long d2 __asm__("d2") = b;
	register long d3 __asm__("d3") = c;
	__asm__ volatile("trap #0" : "+r"(d0) : "r"(d1), "r"(d2), "r"(d3) : "memory");
	return d0;
}

static void out(const char *s)
{
	long n = 0;
	while (s[n])
		n++;
	sys(4, 1, (long)s, n);		/* write */
}

void *memset(void *p, int c, unsigned long n)
{
	unsigned char *q = p;
	while (n--)
		*q++ = (unsigned char)c;
	return p;
}

long regs_call(int (*f)(void), long seed);	/* regs.S */
#else
#include <stdio.h>
#include <string.h>
static void out(const char *s)
{
	fputs(s, stdout);
}
#endif

/* a number (by subtraction: a 68000's division needs libgcc) */
static void out_num(unsigned long v)
{
	static const unsigned long ten[] = { 1000000000UL, 100000000UL, 10000000UL, 1000000UL, 100000UL,
					     10000UL, 1000UL, 100UL, 10UL, 1UL };
	char b[11];
	int i, n = 0;
	for (i = 0; i < 10; i++) {
		char d = '0';
		while (v >= ten[i]) {
			v -= ten[i];
			d++;
		}
		if (d != '0' || n || i == 9)
			b[n++] = d;
	}
	b[n] = 0;
	out(b);
}

static int checks, failed;

static void check(int ok, const char *what)
{
	checks++;
	if (!ok) {
		failed++;
		out("FAIL ");
		out(what);
		out("\n");
	}
}

#define STACK 16384
static long stack_a[STACK / 4 + 1], stack_b[STACK / 4];

/* ---- a job that counts, yielding after each step ---- */

struct count {
	int n, upto, ended;
	char log[40];
	int at;
};

static void counter(void *arg)
{
	struct count *c = arg;
	while (c->n < c->upto) {
		c->n++;
		c->log[c->at++] = (char)('0' + c->n);
		coro_yield();
	}
	c->log[c->at++] = 'e';
	c->ended = 1;
}

static void basic(void)
{
	struct count c;
	int r, k = 0, a = 11, b = 22, d = 33;
	memset(&c, 0, sizeof(c));
	c.upto = 5;
	check(coro_resume() == 0, "a resume with no job says 0");
	coro_yield();			/* outside a job: nothing */
	check(coro_start(counter, &c, stack_a, STACK) == 1, "started");
	check(c.n == 0, "not run before its first resume");
	check(coro_start(counter, &c, stack_b, STACK) == 0, "a second job refused while one waits");
	while ((r = coro_resume()) == 1) {
		k++;
		c.log[c.at++] = 'm';	/* the main stack's turn between */
		a += 1;
		b += 2;
		d += 3;
		if (k > 20)
			break;
	}
	check(r == 0, "the last resume says 0");
	check(k == 5, "five yields");
	check(c.ended == 1 && c.n == 5, "the job ran to its end");
	c.log[c.at] = 0;
	{
		static const char want[] = "1m2m3m4m5me";
		int i, same = 1;
		for (i = 0; want[i] || c.log[i]; i++)
			if (want[i] != c.log[i])
				same = 0;
		check(same, "the job and the main stack in turn");
	}
	check(a == 16 && b == 32 && d == 48, "the main stack's locals kept across the resumes");
	check(coro_resume() == 0, "a resume after the end says 0");
	check(coro_used(stack_a, STACK) > 0 && coro_used(stack_a, STACK) < 2048, "a few bytes of its stack used");
}

/* ---- deep in its calls, as pic_poll is (pic_decode -> TJpgDec -> poll) ---- */

static int (*poll)(void);
static int stop;
static int polls;

static int yielding_poll(void)
{
	polls++;
	coro_yield();
	return !stop;
}

static long deep(int depth, long seed)
{
	volatile long mine[16];
	long s = 0;
	int i;
	for (i = 0; i < 16; i++)
		mine[i] = seed + i;
	if (depth > 0)
		s = deep(depth - 1, seed + 100);
	else if (poll)
		poll();
	for (i = 0; i < 16; i++)
		s += mine[i] - (seed + i) + 1;	/* 16 a level while they are kept */
	return s;
}

static long deep_sum;
static char *job_local;

static void deep_job(void *arg)
{
	char here;
	(void)arg;
	job_local = &here;
	deep_sum = deep(30, 5);
}

static void depth(void)
{
	int k = 0;
	long used30;
	poll = yielding_poll;
	polls = 0;
	stop = 0;
	check(coro_start(deep_job, 0, stack_b, STACK) == 1, "the deep job started (another stack)");
	while (coro_resume())
		k++;
	check(k == 1 && polls == 1, "one yield from 31 calls down");
	check(deep_sum == 31 * 16, "each level's locals kept across the yield");
	check(job_local >= (char *)stack_b && job_local < (char *)stack_b + STACK, "the job ran on its own stack");
	used30 = coro_used(stack_b, STACK);
	check(coro_start(deep_job, 0, stack_b, STACK) == 1, "the same stack again once the job has ended");
	while (coro_resume())
		;
	check(coro_used(stack_b, STACK) == used30, "the same depth, the same bytes used");
	check(used30 > 31 * 64, "31 levels of 16 longs told by coro_used");
	poll = 0;
}

/* ---- ended early: a flag its poll answers 0 to, then drained ---- */

static int cleaned, loops;

static void endless(void *arg)
{
	(void)arg;
	while (yielding_poll())
		loops++;
	cleaned = 1;			/* what it holds given back on its way out */
}

static void early(void)
{
	int k, r = 1;
	stop = 0;
	loops = cleaned = 0;
	check(coro_start(endless, 0, stack_a, STACK) == 1, "the endless job started");
	for (k = 0; k < 3; k++)
		coro_resume();
	check(loops == 2 && !cleaned, "it runs while resumed");
	stop = 1;
	for (k = 0; k < 10 && (r = coro_resume()); k++)
		;
	check(r == 0 && k == 0, "told to stop, it ends at the next resume");
	check(cleaned, "and gave back what it held");
	check(coro_start(endless, 0, stack_a, STACK) == 1, "a job after one stopped");
	stop = 1;
	while (coro_resume())
		;
}

/* ---- a resume from inside the job; odd stacks ---- */

static int inner;

static void resumer(void *arg)
{
	(void)arg;
	inner = coro_resume();	/* (from the job: 0, nothing done) */
	coro_yield();
	inner += 10;
}

static void odd(void)
{
	inner = -1;
	check(coro_start(resumer, 0, stack_a, CORO_MIN - 4) == 0, "too small a stack refused");
	/* (an odd address: the frame long-aligned all the same, which a
	   68000 needs) */
	check(coro_start(resumer, 0, (char *)stack_a + 1, STACK + 1) == 1, "an odd stack taken");
	check(coro_resume() == 1 && inner == 0, "a resume inside the job says 0");
	check(coro_resume() == 0 && inner == 10, "and the job went on");
}

#ifdef CORO_BARE
/* ---- the C caller's registers kept by each switch (regs.S) ---- */

static long job_regs;

static int do_yield(void)
{
	coro_yield();
	return 0;
}

static void regs_job(void *arg)
{
	(void)arg;
	job_regs = regs_call(do_yield, 0x20000000L);
}

/* which (1 d2 ... 6 d7, 7 a2 ... 11 a6) */
static void lost(long r)
{
	if (r) {
		out("  the first lost: register ");
		out_num((unsigned long)r);
		out("\n");
	}
}

static void registers(void)
{
	long r;
	job_regs = -1;
	check(coro_start(regs_job, 0, stack_b, STACK) == 1, "the registers' job started");
	r = regs_call(coro_resume, 0x10000000L);
	check(r == 0, "d2-d7 and a2-a6 kept across a resume that yielded");
	lost(r);
	r = regs_call(coro_resume, 0x30000000L);
	check(r == 0, "and across one that ended the job");
	lost(r);
	check(job_regs == 0, "the job's kept across its yield");
	lost(job_regs);
}
#endif

static int run(void)
{
	basic();
	depth();
	early();
	odd();
#ifdef CORO_BARE
	registers();
#endif
	out("coro: ");
	out_num((unsigned long)checks);
	out(failed ? " checks, some FAILED\n" : " checks, all passed\n");
	return failed != 0;
}

#ifdef CORO_BARE
void _start(void)
{
	sys(1, run(), 0, 0);		/* exit */
	for (;;)
		;
}
#else
int main(void)
{
	return run();
}
#endif
