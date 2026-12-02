/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/* Flat TOS image: text (+rodata) | data | bss, linked at address 0.
   elf2tos.py turns the --emit-relocs output into a relocatable PRG. */
ENTRY(_start)
SECTIONS
{
  . = 0;
  .text : {
    *crt0.o(.text)
    *(.text .text.*)
    *(.rodata .rodata.*)
    . = ALIGN(4);
  }
  .data : {
    *(.data .data.*)
    . = ALIGN(4);
  }
  .bss : {
    /* a program's per-document state (EPDF's several documents): its
       variables marked __attribute__((section(".bss.appdoc"))), zero-
       initialised, kept together so the program can copy them as one
       block between __appdoc_start and __appdoc_end; empty in a program
       that marks none (tests/appdoc) */
    __appdoc_start = .;
    *(.bss.appdoc)
    __appdoc_end = .;
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(4);
  }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.gnu*) }
}
