/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libovl.h - the Library as a place in the file dialogs, in an overlay of
 * its own (libovl_head.c): libplace.c with ftp.c, repo.c and the
 * coroutines' coro.S. 68000 code (a ColdFire build for the FireBee), loaded
 * by the program only where the memory after it keeps the start's floor, for
 * the length of a Save dialog and its store, and let go after: none of it
 * stays resident. It calls the program's C library, files and connection
 * (common/tools/mkovl.py's imports): an overlay from another build is refused
 * by their tag and CRC.
 *
 * Common's, from EMail's EMAILLIB.OVL (decided 19 Dec 2026): the table only
 * ever grows at the end (LIBOVL_MAJOR otherwise). The app's rule is
 * libovl.mk, its glue libsave.c.
 */
#ifndef LIBOVL_H
#define LIBOVL_H
#include <stdint.h>
#include "libplace.h"

#define LIBOVL_MAGIC 0x4C494F56UL	/* "LIOV" */
#define LIBOVL_MAJOR 1

typedef struct {
	uint32_t magic;			/* LIBOVL_MAGIC */
	int16_t major;			/* LIBOVL_MAJOR */
	int16_t size;			/* sizeof(LIB_OVL) as the overlay knows it */
	char version[8];		/* "1.0" */
	/* libplace.h's, as they are */
	void (*setup)(const LIBPLACE *lp);
	const FP_PLACE *(*place)(void);
	int (*store)(const char *local, const char *path, char *err, int errlen);
	void (*close)(void);
	/* the memory the overlay wants beside its image: the session's stack and buffers, for the loader's check */
	int32_t heap;
} LIB_OVL;

#endif
