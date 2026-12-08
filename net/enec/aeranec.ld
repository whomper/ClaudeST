/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* AERANEC.STX: text (its start first) | data | bss, at 0; elf2tos.py makes
   the relocatable PRG STinG loads */
ENTRY(_start)
SECTIONS
{
  . = 0;
  .text : { *(.text) *(.text.*) *(.rodata*) . = ALIGN(4); }
  .data : { *(.data) *(.data.*) . = ALIGN(4); }
  .bss : { *(.bss) *(.bss.*) *(COMMON) . = ALIGN(4); }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) }
}
