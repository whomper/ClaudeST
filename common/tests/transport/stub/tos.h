/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the GEMDOS calls transport.c makes (xalloc.h's), for the host test */
#include <stdlib.h>
#define Mxalloc(n, mode) malloc((size_t)(n))
#define Malloc(n) malloc((size_t)(n))
#define Mfree(p) free(p)
