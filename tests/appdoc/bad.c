/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* a per-document variable with an initialiser: GCC refuses it (run.py) */
int bad_doc __attribute__((section(".bss.appdoc"))) = 3;
