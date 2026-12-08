/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* assert.h for VDEC.OVL: none kept (NDEBUG's) */
#undef assert
#define assert(x) ((void)0)
#ifndef static_assert
#define static_assert _Static_assert
#endif
