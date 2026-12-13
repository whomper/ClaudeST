/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_backrun.c - ui/backrun.c on the build machine against a stand-in AES
 * and GEMDOS: the words taken, the round trip asked only where TOS's AES
 * runs one program, the file there, and --resume its tail (make test)
 */
#include <stdio.h>
#include <string.h>
#include "backrun.h"

static int checks, fails, count = 1, magx, exists = 1, asked;
static char cmd[256], tail[32];
short aes_count(void) { return (short)count; }
long get_cookie(long id) { return id == 0x4D616758L ? magx : 0; }
long Fattrib(const char *n, int w, int a) { (void)n, (void)w, (void)a; return exists ? 0 : -33; }
short shel_write(short mode, short wisgr, short wiscr, const void *c, const void *t)
{
	(void)wisgr, (void)wiscr;
	asked++;
	snprintf(cmd, sizeof(cmd), "%s", (const char *)c);
	memcpy(tail, t, 16);
	return mode == 1 ? 1 : 0;
}

static void check(int ok, const char *what)
{
	checks++;
	if (!ok)
		fails++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

int main(void)
{
	check(!back_arg("https://www.youtube.com/watch?v=abc") && !back_arg("C:\\V.MP4") && !back_arg(""),
	      "an address and a file: not options (0)");
	check(!back_quit() && !asked, "no --back= given: nothing started at quit");
	check(back_arg("--resume") && !back_path()[0], "another option: passed over, not kept");
	check(back_arg("--back=C:\\EWEB\\EWEB.PRG") && !strcmp(back_path(), "C:\\EWEB\\EWEB.PRG"), "--back=PATH kept");
	count = -1;
	check(!back_quit() && !asked, "a multitasking AES: nothing started (both run side by side)");
	count = 1, magx = 1;
	check(!back_quit() && !asked, "MagiC (MagX): nothing started");
	magx = 0, exists = 0;
	check(!back_quit() && !asked, "the program gone: nothing started");
	exists = 1;
	check(back_quit() && asked == 1 && !strcmp(cmd, "C:\\EWEB\\EWEB.PRG") && tail[0] == 8 && !memcmp(tail + 1, "--resume", 9),
	      "TOS: started again with --resume (the tail its length first)");
	printf("backrun: %s, %d of %d checks\n", fails ? "FAILED" : "all passed", checks - fails, checks);
	return fails != 0;
}
