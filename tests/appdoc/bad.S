| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 AERA | Erez Yaary
| a per-document variable with a value, in assembly (GCC refuses one in C):
| refused by appdoc_check.py
	.section .bss.appdoc,"aw",@progbits
	.globl	bad_doc
bad_doc:
	.long	3
