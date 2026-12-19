/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libsave.c - "Save to Library" (libsave.h): the Library overlay loaded for a
 * Save dialog and given back. From EMail's ui/library.c (decided 19 Dec 2026).
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "util.h"
#include "plat.h"
#include "tos.h"
#include "ovl.h"
#include "alert.h"
#include "libovl.h"
#include "libsave.h"

#define LIB_PREFIX "LIB:"
#define LIB_SLACK (16 * 1024L)	/* the overlay's BSS beyond the file */
#define LIB_HEAP (24 * 1024L)	/* its session's stack and buffers (LIB_OVL.heap) */

static void *image;		/* the overlay while it is loaded */
#define LIB ((const LIB_OVL *)image)

/* the overlay loaded: 1; 0 where it can't be (said once a run for a missing or damaged file) */
static int lib_get(const LIBSAVE *ls)
{
	OVL_IMPORTS im;
	char err[80];
	static char said;
	long taken, size;
	int later;
	const LIB_OVL *ov;
	if (image)
		return 1;
	if (!pf_exists(ls->ovl_path)) {
		nf_debug("LIBRARY ovl missing\n");
		if (!said++)
			alert(1, "[1][%s is missing: copy it from the program's release, beside it.][ OK ]", ls->ovl_name);
		return 0;
	}
	size = pf_size(ls->ovl_path);
	if ((long)Malloc(-1L) - size - LIB_SLACK - LIB_HEAP < ls->floor_kb * 1024L) {
		nf_debug("LIBRARY ovl memory\n");
		return 0;
	}
	ovl_imports_start(&im, ls->tag, ls->imports, *ls->imports_n, *ls->imports_crc);
	image = ovl_load_tail_pf(ls->ovl_path, &taken, err, sizeof(err), ovl_imports, &im, &later);
	ov = image;
	if (ov && (ov->magic != LIBOVL_MAGIC || ov->major != LIBOVL_MAJOR || ov->size < (int16_t)sizeof(LIB_OVL))) {
		ovl_free(image);
		image = NULL;
		im.result = OVL_IMP_OTHER;
	}
	if (!image) {
		nf_debug(later ? "LIBRARY ovl memory\n" : im.result == OVL_IMP_OTHER ? "LIBRARY ovl other\n" : "LIBRARY ovl damaged\n");
		if (!later && !said++) {
			if (im.result == OVL_IMP_OTHER)
				alert(1, "[1][%s doesn't suit this program: take the one from its release.][ OK ]", ls->ovl_name);
			else
				alert(1, "[1][%s is damaged: copy it again from the program's release.][ OK ]", ls->ovl_name);
		}
		return 0;
	}
	ovl_flush();		/* its code was written as data */
	return 1;
}

int libsave_path(const char *path)
{
	return !strncmp(path, LIB_PREFIX, 4);
}

int libsave_store(const char *local, const char *path)
{
	char err[200], t[130];
	int r;
	if (!image)
		return 0;
	r = LIB->store(local, path, err, sizeof(err));
	if (r == 0) {
		short n = 0, col = 0;
		const char *s;
		for (s = err; *s && n < (short)sizeof(t) - 2; s++) {
			if (*s == '|')
				col = -1;
			if (col >= 30 && *s == ' ') {
				t[n++] = '|';
				col = 0;
				continue;
			}
			t[n++] = *s == '[' || *s == ']' ? ' ' : *s;
			col++;
		}
		t[n] = 0;
		alert(1, "[1][%s][ OK ]", t);
	}
	return r;
}

void libsave_clean(const char *name, char *out, int n)
{
	char *p;
	str_copy(out, name && name[0] ? name : "attachment", n);
	for (p = out; *p; p++)
		if (strchr("\\/:*?\"<>|", *p) || (unsigned char)*p < 32)
			*p = '_';
}

/* new functions last in the file (the apps link with --gc-sections) */
int libsave_open(const LIBSAVE *ls)
{
	static LIBPLACE lp;
	filepick_place = 0;
	if (!ls->host || !ls->host[0] || !lib_get(ls))
		return 0;
	memset(&lp, 0, sizeof(lp));
	lp.host = ls->host;
	lp.port = 0;			/* 2121 */
	lp.pass = "";			/* a Library with a password: its own words */
	lp.cache = ls->cache;
	lp.all_files = ls->all_files;
	lp.propose = ls->propose;
	lp.shown = ls->shown;
	lp.log = ls->log;
	LIB->setup(&lp);
	filepick_place = LIB->place();
	return filepick_place != 0;
}

const char *libsave_temp(const LIBSAVE *ls)
{
	static char tmp[220];
	char dir[210];
	str_copy(dir, ls->cache, sizeof(dir));
	if (dir[0] && dir[strlen(dir) - 1] == '\\')
		dir[strlen(dir) - 1] = 0;
	if (dir[0])
		pf_mkdir(dir);
	snprintf(tmp, sizeof(tmp), "%sSAVE.TMP", ls->cache);
	return tmp;
}

void libsave_close(void)
{
	filepick_place = 0;
	if (image) {
		LIB->close();
		ovl_free(image);
		image = NULL;
		nf_debug("LIBRARY ovl freed\n");
	}
}
