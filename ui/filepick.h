/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * filepick.h - the family's file dialog: several files (and folders)
 * chosen at once, which TOS's file selector can't give. From EPlay's File >
 * Open... (Add files; decided 4 Nov 2026). A dialog of the AES's own objects
 * (3D where the AES has it, in a window on MiNT and MagiC), Selectric's
 * width and ways: the drive in one pop-up at the folder line's start, the
 * last folders, the type, the sort, a name mask, each file's size and
 * date, a selection (a click, Shift-click, a drag, Control+A, All and
 * None), the selected files' count and bytes. Return or a double click
 * opens a folder alone; Up goes up, a double click on it to the root.
 *
 * Built on dialog.c (dlg_open, dlg_evnt with idle, dlg_more, dlg_cut),
 * popup.c and click.c, and src/dirlist.c for the folder; it draws with
 * the app's own drawing (gemui.h: fill, frame, line_col, text_at,
 * clip_on, clip_off). 42 x 24 cells of the system font.
 *
 *     static const DL_TYPE types[] = { { "Music files", "MP3 WAV AIF AIFF AIFC M3U" },
 *                                      { "MP3", "MP3" }, { "All files", "" } };
 *     static const FP_SPEC spec = { "Add files", "Add", "No folder added from yet",
 *                                   "EPLAY", types, 3 };
 *     n = filepick_run(&spec, dir, recent, take_one, feed_music);
 */
#ifndef AERA_FILEPICK_H
#define AERA_FILEPICK_H

#include "dirlist.h"

#define FP_RECENT 10		/* the Folders pop-up's: the last folders taken from */
#define FP_PATH 128
#define FP_NAMEW 32		/* save mode: the Save as field's cells (a name of 31 at most) */

typedef struct {
	const char *title;	/* the band's and the dialog window's: "Add files" */
	const char *ok;		/* the default button (8 cells): "Add" */
	const char *none;	/* the Folders pop-up with none yet (37 at most) */
	const char *log;	/* the rigs' picture times on the console, "EPLAY
				   picture folder 45 ms"; 0: none */
	const DL_TYPE *types;	/* the Type pop-up (names of 13 at most), the first
				   the dialog's own; 0: All files alone */
	int ntypes;		/* DL_TYPES at most */
} FP_SPEC;

/* The app's setting "Use the system file selector" (decided 9 Nov 2026; off by default: this dialog is the default):
   when set (a global, not a field of FP_SPEC, which the apps keep const), filepick_run() doesn't open this dialog but
   the AES's own file selector through fsel_exinput, titled with spec->title where the AES is 1.4 or newer. It gives
   ONE file at a time on plain TOS (and on MiNT's and MagiC's, which are the same call): take() is called once, with
   the folder and the name, and 1 is returned, or 0 on Cancel. The folder is left in dir and put first in recent[]
   as the dialog does. The selector shows every file in the folder (the AES has one mask; the app's types are not
   applied), and idle() is not called while it is open. A folder cannot be chosen (filepick_folder can). The app sets the flag from its
   Settings before each call, or once at its start. */
extern short filepick_system;

/* the dialog, at folder dir (ending in '\'; "" for the current drive's
   root) and left in it; recent[] the last folders, the newest first, kept
   up to date (each FP_PATH long, "" where none). Each file chosen goes to
   take() in the list's order, a folder with a '\' at its end; idle() is
   called every 20 ms or so while it is open (music fed, a transfer on).
   The number taken, 0 when cancelled */
int filepick_run(const FP_SPEC *spec, char *dir, char recent[FP_RECENT][FP_PATH], void (*take)(const char *path),
		 void (*idle)(void));

/* The same dialog to save one file (decided 25 Nov 2026): "Save as" and its
   name (filled with name, the proposal) in place of the filter, one row
   chosen at a time (a file's name goes to the field), All and None hidden;
   the list shows the folders and the files of the type chosen. Return or
   the default button saves; Return on a chosen folder opens it. The name
   is made whole there: the type's first extension added when it has none,
   * ? \ : refused, 8+3 checked off MiNT; a file of that name is replaced
   only after "NAME is there already. Replace it?". 1 with the whole path
   in path (and the name in name, the folder in dir and first in recent[]),
   0 when cancelled. idle() as filepick_run's. With filepick_system set, the
   AES's selector with the name, then the same question. The app writes the
   file itself */
int filepick_save(const FP_SPEC *spec, char *dir, char recent[FP_RECENT][FP_PATH], char *name, int namelen,
		  char *path, int pathlen, void (*idle)(void));

/* The same dialog to choose a folder (decided 3 Dec 2026: EConvert's Write to..., the family's target folders):
   the default button, FP_CHOOSE_OK, takes the folder shown; a double click or Return on a folder opens it (Return
   again, or Choose, takes it); files are shown greyed and can't be chosen (FP_FOLDER_FILES 0: hidden, the Type
   pop-up "Folders" alone); one folder row at a time, All and None hidden. 1 with the folder, ending in '\', in
   path (and in dir, and first in recent[]), 0 when cancelled; in a place the folder with its prefix
   ("LIB:\Manuals\"), through the place's list() as for files. idle() as filepick_run's. With filepick_system set,
   the AES's selector: the folder of the file chosen, or of its path line when only a folder was given. Built
   with -DFP_FOLDERS on filepick.c (and -DFP_PLACES for a place); without it it isn't there, nor its bytes. */
#define FP_CHOOSE_OK "Choose"		/* the button's word (decided 3 Dec 2026) */
#define FP_FOLDER_FILES 1		/* 1: files shown greyed (decided 3 Dec 2026); 0: hidden */
int filepick_folder(const FP_SPEC *spec, char *dir, char recent[FP_RECENT][FP_PATH], char *path, int pathlen,
		    void (*idle)(void));

/* A place beside the drives (the Library, decided 1 Dec 2026; its screens 2 Dec 2026), given by the app: the
   dialog has no network code. With filepick_place 0 (the default) the dialog is as before, to the pixel.
   The place is the drive pop-up's last entry, below a line, once ready() says it answers (greyed with
   the place's waiting words while it connects); its folders are
   dir and recent[] entries that begin with prefix ("LIB:\\Manuals\\"), and the paths given back too
   ("LIB:\\Manuals\\Atari ST Internals.pdf"), the app fetching or storing them itself. In the place: one
   document at a time (All and None hidden), pages in place of size, By name and By date alone, the Name
   field is find's, searching from the folder shown; in save mode the name may be up to FP_LONG - 1
   characters (scrolled where the app links field.c), no 8+3 check, the line under the list save_note().
   An entry of recent[] in the place is passed over while the place isn't ready. Names are the place's own
   (UTF-8 for the Library): shown() gives what the system font draws ('_' for the rest). All the words are
   the app's. The place's code is built only with -DFP_PLACES on filepick.c (decided 2 Dec 2026: an app without
   one keeps the dialog's size, 80 bytes more on a 68000); without it filepick_place isn't there. */
#define FP_LONG 128
typedef struct {
	const char *name;	/* the drive pop-up's: "Library" */
	const char *button;	/* the drive button's (3 cells): "Lib" */
	const char *prefix;	/* "LIB:" */
	const char *find;	/* the field's label and its button: "Find" */
	const char *found;	/* the line under results, a long and a folder's name: "%ld found, best first. Esc: back
				   to %s" */
	const char *bad;	/* the characters a name can't have, and the alert that says so */
	const char *bad_alert;
	/* 1 once it answers, 0 while it is connecting, -1 when it isn't there (none set up, or it gave up:
	   the place's own timeout): called every idle turn and before the drive pop-up opens, it must never
	   wait (a connect is the place's own turns) */
	int (*ready)(void);
	/* the folder after the prefix ('\\' at both ends) into d by dl_add and dl_add_doc: 0, or -1 when it
	   failed (the place's own alert said why; the dialog goes back to a drive) */
	int (*list)(const char *dir, DLIST *d);
	/* the documents matching words in dir and under it, from the from'th best, a page of them added to d
	   with their whole path as the name ("\\Manuals\\Atari ST Internals.pdf") and hit their best page;
	   *total all there are. 0, or -1 as list() */
	int (*find_in)(const char *dir, const char *words, int from, DLIST *d, long *total);
	void (*shown)(const char *name, char *out, int n);
	const char *(*save_note)(void);	/* save mode: the line under the list */
	const char *(*propose)(void);	/* save mode: the name proposed in the place (0: the one given) */
	/* the drive pop-up's entry while ready() is 0, greyed below the line: "Library (connecting...)"
	   (decided 4 Dec 2026); 0: nothing shown till it answers, as before */
	const char *waiting;
} FP_PLACE;
extern const FP_PLACE *filepick_place;

#endif
