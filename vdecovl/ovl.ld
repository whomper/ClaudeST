/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* VDEC.OVL: text (+rodata) | data | bss, linked at 0 like a program, with
   head.c's VDEC_OVL first (tlsovl/ovl.ld's, each part's end at 32 bytes:
   FFmpeg's tables are DECLARE_ALIGNED(32), and the BSS must follow the
   data with no gap; ovl_load_aligned puts the start at 256) */
ENTRY(vdecovl)
SECTIONS
{
  . = 0;
  .text : {
    KEEP(*(.tlsovl))
    *(.text .text.*)
    *(.rodata .rodata.*)
    . = ALIGN(32);
  }
  .data : {
    *(.data .data.*)
    . = ALIGN(32);
  }
  .bss : {
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(32);
  }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) }
}
