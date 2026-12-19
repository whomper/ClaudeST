/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libsave.h - "Save to Library" for an app's Save dialogs (decided 19 Dec
 * 2026; from EMail's ui/library.c): the Library as a place in filepick_save and
 * filepick_folder, its code in the app's Library overlay (libovl.h) loaded for
 * the length of one dialog and its store, where the memory after it keeps the
 * app's floor, and given back. Where it can't be loaded the place is hidden and
 * the dialog is as it was.
 *
 *	static const LIBSAVE ls = { host, "C:\\APP\\LIB\\", overlay_path, "APPLIB.OVL", "ALIB",
 *				    app_imports, &app_imports_n, &app_imports_crc, 300, 1, 0, 0, 0 };
 *	libsave_open(&ls);		(before filepick_save / filepick_folder)
 *	if (!filepick_save(...)) { libsave_close(); return; }
 *	if (libsave_path(full)) {	("LIB:\\Docs\\a.zip": stored from a file of the app's own)
 *		... write the file to libsave_temp(&ls) ...
 *		libsave_store(tmp, full);
 *	}
 *	libsave_close();
 *
 * The app builds the overlay with libovl.mk (mkovl.py's imports in a C file of
 * its own, linked into the program) and carries the pf_bigbuf, pf_bigfree and
 * pf_settime_h that ftp.c asks of its platform (an app that only stores
 * answers 0, 0 and -1), for as long as common's ftp.c does not. libsave_open's
 * host and the strings in ls must stay valid until libsave_close.
 */
#ifndef AERA_LIBSAVE_H
#define AERA_LIBSAVE_H

#include "libplace.h"

typedef struct {
	const char *host;	/* the Gateway's address; "" or 0: no place */
	const char *cache;	/* the folder for the session's copies, with its '\' (made if it isn't there) */
	const char *ovl_path;	/* the overlay's file, with its folder */
	const char *ovl_name;	/* its name for the alerts: "EMAILLIB.OVL" */
	const char *tag;	/* mkovl.py's --tag */
	const void *const *imports;	/* mkovl.py's list, its count and its CRC (the app's generated C file) */
	const unsigned long *imports_n, *imports_crc;
	long floor_kb;		/* the memory left free after the load, at least */
	int all_files;		/* libplace.h's */
	const char *(*propose)(void);	/* libplace.h's: the name proposed, 0 the one given */
	void (*shown)(const char *utf8, char *out, int n);	/* 0: converted to the Atari set */
	void (*log)(const char *what, const char *a, const char *b);	/* 0: none */
} LIBSAVE;

/* the place for the next dialog (filepick_place set): 1, or 0 where it is hidden (no host, no memory, no
   overlay: a missing or damaged one is said in an alert, once a run) */
int libsave_open(const LIBSAVE *ls);
/* 1 when the path the dialog gave back is the Library's */
int libsave_path(const char *path);
/* a file stored at that path: 1 stored, 0 not (the alert has said why), -1 stopped */
int libsave_store(const char *local, const char *path);
/* the file a part is written to on the way to the Library: cache's SAVE.TMP */
const char *libsave_temp(const LIBSAVE *ls);
/* the name proposed for a file's own: the characters a Library name can't have turned into '_' */
void libsave_clean(const char *name, char *out, int n);
/* the session closed and the overlay given back; filepick_place cleared */
void libsave_close(void);

#endif
