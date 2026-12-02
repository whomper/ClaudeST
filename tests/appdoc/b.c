/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
#define APPDOC __attribute__((section(".bss.appdoc")))
static int b_doc APPDOC;
char b_app[9];
int *b_doc_at(void) { return &b_doc; }
