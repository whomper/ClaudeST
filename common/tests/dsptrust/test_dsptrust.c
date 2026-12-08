/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * src/dsptrust.h's decisions: which server alerts leave the DSP alone for
 * the session, and which curve jobs are slow enough for its self-test to
 * be run again. tests/tlsfiles's dsp case runs the whole of it against
 * openssl s_server with a DSP stand-in that gives wrong answers.
 */
#include <stdio.h>
#include "../../src/dsptrust.h"

static int failed;
static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		failed = 1;
}

int main(void)
{
	unsigned usual = 0;
	int i, slow;
	check(dsp_alert_suspect(20, 1, 0), "bad_record_mac after the DSP's work: suspect");
	check(dsp_alert_suspect(47, 1, 0), "illegal_parameter after the DSP's work: suspect");
	check(!dsp_alert_suspect(20, 0, 0), "bad_record_mac with nothing on the DSP: not suspect");
	check(!dsp_alert_suspect(40, 1, 0), "handshake_failure (no common cipher): not suspect");
	check(!dsp_alert_suspect(42, 1, 0), "bad_certificate: not suspect");
	check(!dsp_alert_suspect(20, 1, 1), "already left alone: nothing more to do");

	check(!dsp_slow(5, &usual) && usual == 5, "the first job: its turns become the usual");
	check(!dsp_slow(6, &usual) && usual == 5, "a little slower: not slow");
	check(!dsp_slow(15, &usual) && usual == 5, "three times as many: not slow");
	check(dsp_slow(16, &usual) && usual == 5, "over three times: slow, the usual kept");
	check(!dsp_slow(4, &usual) && usual == 4, "a faster one lowers the usual");
	check(dsp_slow(13, &usual), "then 13 is over three times 4");
	usual = 0;
	check(!dsp_slow(0, &usual) && usual == 1, "a job under 40 ms: counted as one turn");
	check(!dsp_slow(3, &usual) && dsp_slow(4, &usual), "then four turns are slow, three not");
	usual = 0;
	for (i = slow = 0; i < 100; i++)
		slow |= dsp_slow((unsigned)(10 + (i % 7)), &usual);
	check(!slow, "jobs of 10 to 16 turns over and over: never slow");
	printf("dsptrust: %s\n", failed ? "FAILED" : "all passed");
	return failed;
}
