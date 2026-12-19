/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* the Library overlay (libovl.h): text (+rodata) | data | bss, linked at 0
   like a program (atari/link.ld), with libovl_head.c's LIB_OVL table first: the
   program finds it at the start of the text. mkovl.py writes the fixups. */
ENTRY(libovl)
SECTIONS
{
  . = 0;
  .text : {
    KEEP(*(.libovl))
    *(.text .text.*)
    *(.rodata .rodata.*)
    . = ALIGN(4);
  }
  .data : {
    *(.data .data.*)
    . = ALIGN(4);
  }
  .bss : {
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(4);
  }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) }
}
