/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * askpass.h - the family's password prompt: a file needs a password now
 * (EPDF's protected PDFs first, decided 1 Dec 2026). One field, the
 * family's password field (dlgbuild.c's db_pass: stars, the eye to show
 * it, never copied or cut out, 4.4), Cancel then OK, 10 wide, the band
 * (D22); Esc empties the field, Undo cancels (3.5); in a window where the
 * AES runs several programs (dlg_open).
 *
 * Its care of the password: the caller's buffer is the only copy kept;
 * the dialog's own memory (the field's view, shown in clear with the eye)
 * is wiped before it is given back, on OK and on Cancel, and the caller's
 * buffer is wiped on Cancel; nothing is logged, not even its length.
 */
#ifndef AERA_ASKPASS_H
#define AERA_ASKPASS_H

/* app: the program's name (the band's words, the window's name); file:
   the file's name as the user knows it; buf: max bytes, the password typed
   (the Atari's characters, its end a 0); again: the last one was wrong
   (the line saying so, in place of the first). 1 OK with a password, 0
   Cancel (buf all zeros), -1 no memory for the dialog (buf all zeros) */
int askpass(const char *app, const char *file, char *buf, int max, int again);

/* the same with two lines of the caller's (each up to 36 characters) in
   place of the file's name and "This file needs a password." (EWeb's
   master password: "Saved passwords are locked." and the like) */
int askpass_said(const char *app, const char *first, const char *said, char *buf, int max);

/* the bytes at p wiped, so the compiler can't leave them out (a memset
   before free is one it may) */
void askpass_wipe(void *p, long n);

#endif
