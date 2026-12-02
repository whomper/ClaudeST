/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the AES calls winset.c makes, for the host test (test_winset.c's
   stand-in window stack) */
#ifndef GEM_H
#define GEM_H
typedef struct object OBJECT;
#define WF_TOP 10
short wind_get(short h, short field, short *a, short *b, short *c, short *d);
short wind_set(short h, short field, short a, short b, short c, short d);
#endif
