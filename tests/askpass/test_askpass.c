/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * test_askpass.c - ui/askpass.c, the family's password prompt, on the
 * build machine against the Settings test's stand-in AES (../settings/
 * aes_stub.c), keys scripted: a password typed and OK (Return), the
 * caller's buffer holding it; Undo (Cancel) and Esc then Return (an empty
 * field) giving 0 and a buffer of zeros; a password at the field's cap;
 * the wrong-password line; and no block the dialog gives back holding the
 * password (free wrapped: each block read before it goes). That a
 * password field is never copied out, eye open or shut, is tests/dialog's;
 * askpass_said with the caller's own two lines.
 *   make test
 */
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include "gem.h"
#include "dialog.h"
#include "askpass.h"
#include "aes_stub.h"

OBJECT *stub_tree;
static int failed, checks;
static short eye_obj = -1;

/* the dialog's tree, as the stand-in draws it (askpass builds its own) */
short __real_objc_draw(OBJECT *t, short start, short depth, short x, short y, short w, short h);
short __wrap_objc_draw(OBJECT *t, short start, short depth, short x, short y, short w, short h)
{
	stub_tree = t;
	return __real_objc_draw(t, start, depth, x, y, w, h);
}

/* the eye: the password field's G_IMAGE button */
static void find_eye(void)
{
	short i = 0;

	eye_obj = -1;
	if (!stub_tree)
		return;
	do {
		if ((stub_tree[i].ob_type & 0xff) == G_IMAGE && (stub_tree[i].ob_flags & TOUCHEXIT))
			eye_obj = i;
	} while (!(stub_tree[i++].ob_flags & LASTOB));
}
static const char *secret;		/* what no freed block may hold */
static int leaks;

void __real_free(void *p);
void __wrap_free(void *p)
{
	if (p && secret && secret[0]) {
		size_t n = malloc_usable_size(p), k = strlen(secret), i;
		const char *b = p;

		for (i = 0; i + k <= n; i++)
			if (!memcmp(b + i, secret, k)) {
				leaks++;
				break;
			}
	}
	__real_free(p);
}

static void check(int ok, const char *what)
{
	checks++;
	if (!ok)
		failed++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static int zeros(const char *b, int n)
{
	while (n-- > 0)
		if (*b++)
			return 0;
	return 1;
}

/* a G_STRING in the dialog's tree reading text */
static int shows(const char *text)
{
	short i = 0;

	if (!stub_tree)
		return 0;
	do {
		if ((stub_tree[i].ob_type & 0xff) == G_STRING && stub_tree[i].ob_spec
		    && !strcmp((const char *)stub_tree[i].ob_spec, text))
			return 1;
	} while (!(stub_tree[i++].ob_flags & LASTOB));
	return 0;
}

static int lines_seen;
static void note_lines(void)
{
	lines_seen = shows("Saved passwords") && shows("The master password:");
}

static int run(const STEP *s, char *buf, int max, int again)
{
	script = s;
	if (setjmp(script_out))
		return -9;		/* (the script ran out with the dialog up) */
	return askpass("EPDF", "C:\\BOOKS\\MANUAL.PDF", buf, max, again);
}

int main(void)
{
	char buf[128];
	int r;

	{
		static const STEP s[] = { KEY(K('s')), KEY(K('3')), KEY(K('c')), KEY(K('r')), KEY(K('e')), KEY(K('T')),
					  KEY(KEY_RETURN), END };
		secret = "s3creT";
		leaks = 0;
		memset(buf, 'x', sizeof buf);
		r = run(s, buf, sizeof buf, 0);
		check(r == 1 && !strcmp(buf, "s3creT"), "typed and OK: 1, the password in the caller's buffer");
		check(leaks == 0, "... no block given back holds it");
		check(zeros(buf + 7, (int)sizeof buf - 7), "... the rest of the buffer zeros");
	}
	{
		static const STEP s[] = { KEY(K('a')), KEY(K('b')), KEY(K('c')), KEY(KEY_UNDO), END };
		secret = "abc";
		leaks = 0;
		r = run(s, buf, sizeof buf, 0);
		check(r == 0 && zeros(buf, sizeof buf), "typed and Undo (Cancel): 0, the buffer zeros");
		check(leaks == 0, "... no block given back holds it");
	}
	{
		static const STEP s[] = { KEY(K('a')), KEY(K('b')), KEY(KEY_ESC), KEY(KEY_RETURN), END };
		secret = "ab";
		leaks = 0;
		r = run(s, buf, sizeof buf, 0);
		check(r == 0 && zeros(buf, sizeof buf), "Esc empties it, then OK: 0 (no password), the buffer zeros");
		check(leaks == 0, "... no block given back holds it");
	}
	{
		STEP s[40];
		char want[40];
		int i;

		for (i = 0; i < 30; i++) {
			s[i] = (STEP)KEY(K('a' + i % 26));
			want[i] = (char)('a' + i % 26);
		}
		s[30] = (STEP)KEY(KEY_RETURN);
		s[31] = (STEP)END;
		want[30] = 0;
		secret = NULL;
		r = run(s, buf, 21, 0);		/* (a 20-character cap) */
		want[20] = 0;
		check(r == 1 && !strcmp(buf, want), "a buffer of 21: the first 20 typed, nothing past it");
	}
	{
		static const STEP s[] = { KEY(K('z')), KEY(KEY_RETURN), END };
		r = run(s, buf, sizeof buf, 1);
		check(r == 1 && !strcmp(buf, "z"), "again (the wrong-password line): asked as before");
	}
	{
		/* the eye opened: the field's view holds the password in clear,
		   and must be wiped before its block goes back */
		static const STEP s[] = { KEY(K('o')), KEY(K('p')), KEY(K('e')), KEY(K('n')), CALL(find_eye),
					  OBJ(eye_obj), KEY(KEY_RETURN), END };
		secret = "open";
		leaks = 0;
		r = run(s, buf, sizeof buf, 0);
		check(eye_obj > 0, "the eye found");
		check(r == 1 && !strcmp(buf, "open"), "the eye opened, then OK: the password");
		check(leaks == 0, "... the field shown in clear: no block given back holds it");
	}
	{
		static const STEP s[] = { KEY(K('o')), KEY(K('p')), KEY(K('e')), KEY(K('n')), CALL(find_eye),
					  OBJ(eye_obj), KEY(KEY_UNDO), END };
		secret = "open";
		leaks = 0;
		r = run(s, buf, sizeof buf, 0);
		check(r == 0 && zeros(buf, sizeof buf) && leaks == 0, "the eye opened, then Cancel: zeros, no copy left");
	}
	{
		/* the caller's own two lines (EWeb's master password) */
		static const STEP s[] = { KEY(K('m')), KEY(K('k')), CALL(note_lines), KEY(KEY_RETURN), END };
		secret = "mk";
		leaks = 0;
		script = s;
		lines_seen = 0;
		if (setjmp(script_out))
			r = -9;
		else
			r = askpass_said("EWeb", "Saved passwords", "The master password:", buf, sizeof buf);
		check(r == 1 && !strcmp(buf, "mk"), "askpass_said: typed and OK, the password");
		check(lines_seen,
		      "... the caller's two lines shown");
		check(leaks == 0, "... no block given back holds it");
		script = s;
		if (setjmp(script_out))
			r = -9;
		else
			r = askpass_said("EWeb", "x", "y", buf, 1);
		check(r == -1, "askpass_said: a buffer of 1 refused");
	}
	check(run((const STEP[]){ END }, buf, 1, 0) == -1, "a buffer of 1: refused");
	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
