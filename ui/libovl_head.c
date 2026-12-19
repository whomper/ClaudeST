/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * libovl_head.c - the Library overlay's side of libovl.h: the LIB_OVL table at
 * the start of its text (ovl.ld). The work is common's libplace.c, whose
 * functions it gives out as they are.
 */
#include "libovl.h"

#ifndef LIBOVL_VERSION
#define LIBOVL_VERSION "1.0"
#endif

/* libplace.c's coroutine stack (12 KB) and ftp.c's buffer, malloc'd while a session is open */
#define LIBOVL_HEAP (24 * 1024L)

__attribute__((section(".libovl"), used))
const LIB_OVL libovl = {
	LIBOVL_MAGIC, LIBOVL_MAJOR, sizeof(LIB_OVL), LIBOVL_VERSION,
	libplace_setup, libplace, libplace_store, libplace_close, LIBOVL_HEAP
};
