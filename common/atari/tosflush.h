/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
#ifndef TOSFLUSH_H
#define TOSFLUSH_H
/* futil.c's hook, called after a rename over NAME has worked */
extern void (*pf_flush)(const char *path);

/* EmuTOS only: Dfree on NAME's drive, which writes the directory sector
   EmuTOS holds in its buffers (a rename or a file made is otherwise on the
   disk only at the drive's next write). Nothing on TOS, MagiC or MiNT:
   TOS 1.x's Dfree counts the whole FAT, slow on a big partition. An app
   sets pf_flush = tos_flush; and may call it after its own renames. */
void tos_flush(const char *path);
#endif
