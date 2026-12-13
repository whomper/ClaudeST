/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * coro_host.c - atari/coro.h's job on the build machine: coro_start,
 * coro_resume and coro_yield on ucontext, with atari/coro.S's rules (one
 * job at a time, the stack filled with 0xA5, 0 from a resume made inside
 * the job, a yield outside one does nothing), for a program's own host
 * tests and tests/coro. coro_switch isn't here.
 */
#include <ucontext.h>
#include <string.h>
#include "coro.h"

static ucontext_t main_uc, job_uc;
static void (*job_fn)(void *);
static void *job_arg;
static int job_on;		/* 0 none, 1 waiting, 2 running */

static void entry(void)
{
	job_fn(job_arg);
	job_on = 0;		/* ended: back to coro_resume, which says 0 */
	swapcontext(&job_uc, &main_uc);
}

int coro_start(void (*fn)(void *), void *arg, void *stack, long size)
{
	if (job_on || size < CORO_MIN)
		return 0;
	memset(stack, 0xA5, (size_t)size);
	if (getcontext(&job_uc) != 0)
		return 0;
	job_uc.uc_stack.ss_sp = stack;
	job_uc.uc_stack.ss_size = (size_t)size;
	job_uc.uc_link = NULL;
	makecontext(&job_uc, entry, 0);
	job_fn = fn;
	job_arg = arg;
	job_on = 1;
	return 1;
}

int coro_resume(void)
{
	if (job_on != 1)
		return 0;
	job_on = 2;
	swapcontext(&main_uc, &job_uc);
	return job_on;
}

void coro_yield(void)
{
	if (job_on != 2)
		return;
	job_on = 1;
	swapcontext(&job_uc, &main_uc);
}
