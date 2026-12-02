/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* alert.h for tests/winset: the text kept by test_winset.c */
short alert(short def, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
