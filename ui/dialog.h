/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * dialog.h - the AERA programs' dialog loop (the guidelines, 3.5): form_do
 * written out with the AES's own calls, so that Esc and Undo close the
 * dialog as Cancel does. TOS's and EmuTOS's form_do hand Esc to the text
 * field, which it clears.
 *
 *   r = dlg_modal(tree, 0, CANCEL);	centred, drawn, run and put away
 *   if (r == CANCEL) ...		Esc and Undo come here too
 *
 * Or, for a dialog the app draws itself, dlg_do(tree, 0, CANCEL) in place
 * of form_do(tree, 0).
 */
#ifndef AERA_DIALOG_H
#define AERA_DIALOG_H

#include "gem.h"

/* form_do: the cursor starts in field start (0: the first editable one);
   Return picks the DEFAULT object, Tab and the arrows go from field to
   field, clicks go through form_button; the exit object comes back, with
   the high bit set for a double click on a TOUCHEXIT one, and it is left
   SELECTED as form_do leaves it. Esc and Undo end it at once with cancel
   (drawn deselected), the field's text as it was. A dialog with no button
   that does nothing (EFTP's Skip|Resume|Replace while a transfer runs,
   where Esc stops the transfer) passes -1: Esc and Undo then give -1,
   told apart from every button, and no object is drawn or changed.
   cancel 0: Esc and Undo take the tree's "Cancel" exit button, else its only exit button (OK in a box that only
   says something), else do nothing. In a short field ^C ^X ^V go to clip_edit, where the app has clip.c and
   clipedit.c; a long field's are lf_key's (a password, LFIELD.secret, is never copied or cut out). */
short dlg_do(OBJECT *tree, short start, short cancel);
/* start < 0: no text field gets the cursor (the focus is on a control: settings.c's keyboard reach, D25) */

/* The app's own key, offered to dlg_do before its own (after F10): key as evnt_multi gives it, kstate, edit the object whose
   text field has the cursor (0: none), *field set by the function: > 0 the text field that gets the cursor, < 0 the
   cursor leaves its field, 0 as it is. It returns:
     0  the key isn't the app's: dlg_do handles it as its own;
     1  the app took the key (the focus moved, a radio turned): dlg_do does nothing else with it, the text cursor
        going where *field says;
     2  the key acts on the object *field (> 0; Space on a button, a tick, a choice: the keyboard reach, D25): dlg_do
        ends and returns it, as a click on it would. An EXIT button is drawn selected first, for the caller to
        deselect, as after a click; any other state (a tick's cross, a radio's dot) is the app's to set, here or once
        dlg_do has returned it. A text field's cursor ends as on an exit. There is no press to wait for, so a
        DLG_CLICK build's dlg_touch_up returns at once, and the double click's bit (0x8000) is never set.
        *field 0 or less with 2: as 1.
   NULL by default; settings.c sets it while its dialog is up (Tab, Space, arrows: the keyboard reach, 5.10).
   A function that serves one tree checks `tree` and takes nothing of another dialog's (a button's own dialog) */
extern int (*dlg_keys)(OBJECT *tree, short key, short kstate, short edit, short *field);

/* Objects a dialog's own loop changed, drawn a slice at a time by dlg_do (EFTP's form_loop, 11 Nov 2026): a loop
   that changes many objects at once (a list's row chosen fills ten fields: 200 ms of an 8 MHz ST) calls dlg_later
   for each instead of drawing them, then dlg_do again. dlg_do draws the queue 30 ms a turn, between looks at the
   mouse and keys: a key draws the rest first, a press is taken at once (a quick double click's second press counts).
   In a dialog window, for the root, or when more than half the tree waits, dlg_later draws at once (dlg_draw).
   dlg_close drops what is still queued; dlg_later_drop does too (the caller draws the whole itself). A tree of more
   than 256 objects is drawn at once. */
void dlg_later(OBJECT *tree, short obj);
void dlg_later_drop(void);
int dlg_later_waiting(void);		/* 1 while objects wait */

/* A press a loop took itself while it drew in turns (settings.c's page: evnt_multi with MU_BUTTON and a timer of 0
   between turns), handed on: the next dlg_evnt that asks for the mouse (dlg_do's) gets it as its own event, at once.
   TOS 1.04 drops a press made while a program draws; a press taken between turns isn't lost. */
void dlg_press_later(short x, short y, short kstate);
int dlg_press_waiting(void);		/* 1 while one waits */

/* A countdown on a button (EChat's sign-in: "Send again in 0:59" ... "0:01", then "Send it again"):
     dlg_countdown(tree, AGAIN, 60, "Send again in %u:%02u", "Send it again");
     r = dlg_modal(tree, 0, CANCEL);
   From now the button obj is greyed (DISABLED) and its text is fmt with the minutes and seconds left (two unsigned
   ints; the seconds rounded up, so 60 shows "1:00", then "0:59"), written into a buffer of dialog.c's (47 characters
   at most) that the button points to while it counts: fmt and plain are only read and must last until it ends. At
   zero the button takes plain as its text and is live again. dlg_do counts it: it asks evnt_multi for a timer only
   while a button of its own tree counts, wakes when the text changes, and draws that button alone (dlg_draw) when it
   does; it goes on across dlg_do calls (a loop that runs dlg_do again), and a dialog put away and shown again finds
   the time gone by. A press on the button, Return when it is the DEFAULT, or a dlg_keys key acting on it, does
   nothing while it counts; Esc and Undo are as ever (cancel is never refused). Nothing is drawn by dlg_countdown
   itself: call it before the dialog is drawn, or dlg_draw the button after. seconds 0 ends a countdown at once (the
   plain text, live). Four buttons may count at once, in all the dialogs: 0 when there is no room, or no memory for
   the four's slots (taken from the heap at the first call; the button as it was), else 1. dlg_do reaches the
   countdown through one pointer that only dlg_countdown sets: an app that never calls it links none of it. dlg_countdown_left: the seconds left (rounded up), 0 when it doesn't count; the button's text and
   state are brought up to date, not drawn. End a countdown (seconds 0) before its tree is freed; one forgotten is let
   go, never written, once its button no longer shows the countdown's text (the app set the button itself, or the
   tree's memory was taken again). */
int dlg_countdown(OBJECT *tree, short obj, unsigned seconds, const char *fmt, const char *plain);
unsigned dlg_countdown_left(OBJECT *tree, short obj);

/* The band's badge (the Hebrew keyboard's, the guidelines 5.3), drawn by the app over the dialog's title band from
   dlg_band, on TOS where the band shows: when dlg_do starts and after F10 (the band drawn again first). NULL: none */
extern void (*dlg_badge)(OBJECT *tree, short band);

/* the whole of it: the screen and mouse kept (wind_update), the tree
   centred (form_center) on a multiple of 16 pixels across (its text on a
   byte), the screen under it saved (dlg_under), drawn, dlg_do, the screen
   put back, the exit object deselected; returns it without the
   double-click bit (or a cancel below 0 as it is). On TOS the windows
   under it get no WM_REDRAW (the guidelines' Speed; decided 26 Oct 2026),
   except when there was no memory to save it: an app whose window's
   content changed while the box showed draws it again itself. */
short dlg_modal(OBJECT *tree, short start, short cancel);

/* the same (it was dlg_modal with the screen saved, before every dialog
   saved it) */
short dlg_modal_save(OBJECT *tree, short start, short cancel);

/* the screen under a box (x, y, w, h, and 4 pixels round it for the
   outline and shadow) kept in memory, as form_alert does; 0 when there's
   no memory for it (then form_dial(FMD_FINISH) as before). dlg_under_back
   puts it back and lets it go. dlg_open, dlg_modal, popups and the About
   box use them on TOS. */
void *dlg_under(short x, short y, short w, short h);
void dlg_under_back(void *saved);

/* ---- a dialog in a window, where the AES runs several programs at once
   (MiNT with XaAES, N.AES or MyAES; MagiC: the guidelines, 3.5; decided
   25 Oct 2026). There the AES draws the frame, the dialog can be moved and
   closed with its closer (as Esc), and other programs go on running. On
   TOS and EmuTOS it is drawn over the screen as before.

     dlg_open(tree, &x, &y, &w, &h);	in place of form_center, wind_update
					(BEG_UPDATE, BEG_MCTRL), form_dial
					(FMD_START) and objc_draw
     ... dlg_do(tree, 0, CANCEL), or the app's own loop with dlg_evnt in
     place of evnt_multi_, and dlg_draw for an object that changed ...
     dlg_close();			in place of form_dial(FMD_FINISH) and
					wind_update's ends

   They nest (a list over the settings): each dlg_open has its dlg_close.
   x, y, w, h are where the dialog is; it may be moved, so draw through
   dlg_draw, or dlg_area for where it is now. The screen is the
   dialog's (BEG_UPDATE) between them, except while dlg_evnt waits. */
short dlg_open(OBJECT *tree, short *x, short *y, short *w, short *h);
/* a dialog the app draws itself (VDI), w by h, centred: draw(x, y, w, h)
   draws that part of it, clipped, when the AES asks */
short dlg_open_area(void (*draw)(short x, short y, short w, short h),
		    short *x, short *y, short *w, short *h);
void dlg_close(void);
/* evnt_multi_ for a dialog's loop: in a window it also takes the AES's
   messages for it (drawn again, moved, brought to the front; the closer
   comes back as Esc), hands WM_REDRAW for the app's other windows to
   dlg_redraw_hook, and gives the key or click only when the dialog is in
   front (a click outside it rings the bell). Elsewhere evnt_multi_. */
short dlg_evnt(short flags, short clicks, short mask, short state,
	       unsigned long timer, short *msg, AEVENT *e);
/* the app's work while a dialog waits for the user (a player's queue
   that must go on being fed while Settings or About is open): when set,
   a wait with no timer of its own (dlg_do, the About box, any dlg_evnt
   without MU_TIMER) wakes every 20 ms and calls it, short work (a
   Speed turn: well under 50 ms). NULL by default; set it while the app's
   job runs and clear it when the job ends. */
extern void (*dlg_idle)(void);
/* what the app draws itself over the open dialog's tree (lists, a
   sample, with the VDI): draw(x, y, w, h) draws that piece of it again,
   called after the tree when the AES asks for a piece of the window (on
   TOS the app draws it as before) */
void dlg_more(void (*draw)(short x, short y, short w, short h));
/* the app's own drawing in a dialog keeps within what it may draw now:
   x, y, w, h cut to the piece being drawn again; 0 when nothing of it
   may be drawn (the dialog behind another program's window: the AES is
   then asked to have it drawn where it shows). Everything when no
   dialog window is open. Use it before clip_on and for lines. */
int dlg_cut(short *x, short *y, short *w, short *h);
/* an object of the open dialog drawn again, through what shows of it */
void dlg_draw(OBJECT *tree, short obj);
/* Part of the open dialog drawn again without the AES's walk through every object (a flat tree: all the root's
   children; a Settings dialog has a hundred, 35 ms of an 8 MHz ST's walk for each tab drawn, 9 Nov 2026):
   dlg_draw_one: object obj alone, its own box;
   dlg_draw_range: the area of object `area` and 3 pixels round it: with `ground` the root alone first (its fill), then
   objects first to end - 1 that are not HIDETREE, each alone, in order. The objects must not need anything of the others
   drawn under them but the root. Through what shows of the window, as dlg_draw; with -DDLG_CPU, the CPU draws what it
   can, as dlg_open's does. budget_ms (0: none; not in a window): no object is started after that many ms, and the
   first one not drawn comes back (end when all are): the caller makes an event call (evnt_timer_(0)) and goes on from
   there with ground 0, so no stretch between event calls is long (the guidelines' Speed) */
void dlg_draw_one(OBJECT *tree, short obj);
short dlg_draw_range(OBJECT *tree, short area, short first, short end, int ground, unsigned long budget_ms);
/* objc_find(tree, 0, 8, x, y) without the AES's walk (45 to 50 ms a click on a Settings dialog on an 8 MHz ST): the
   last object that shows and holds the point, -1 outside the box. Where the AES draws 3D, the AES's own only for a
   point just outside a raised button or indicator (its border is part of the object in AES 4's objc_find); every
   other click is ours there too. dlg_find_own 0 (the tests) asks it always. dlg_do takes its clicks through it */
short dlg_find(OBJECT *tree, short x, short y);
extern int dlg_find_own;
/* where the open dialog is now */
void dlg_area(short *x, short *y, short *w, short *h);
/* 1 where dialogs open in a window (aes_count() != 1, or MagiC);
   dlg_window_on 1 or 0 forces it (tests), -1 (the default) asks the AES */
int dlg_windowed(void);
extern int dlg_window_on;
/* 1 while the innermost open dialog is in a window */
int dlg_in_window(void);
/* the dialog windows' title: the app's name (set it at start) */
extern const char *dlg_title;
/* the next dlg_open's window title, the dialog's own name ("Font",
   "Account"); the app's name (dlg_title) when none is given. The string
   must last while the dialog is open */
void dlg_name(const char *name);
/* the next dlg_open's own title band (the black bar with the dialog's
   name at its top): in a window, where the window's title bar names it,
   it is hidden and what was below it moves up by its height, the box as
   much shorter (all put back at dlg_close); the window is named from its
   text when dlg_name gave none. Over the screen (TOS) nothing changes */
void dlg_band(short obj);
/* the app's redraw for its own windows while a dialog window is open
   (msg is WM_REDRAW's); without it the AES's requests are kept, a
   window's areas as one, and given back to the app as WM_REDRAW when the
   last dialog window closes. So are the app's other messages that come
   while a dialog loop that takes none waits (a PEOPLE question, VA_START,
   AP_TERM): up to eight, given back as they came */
extern void (*dlg_redraw_hook)(const short *msg);
/* The app's menu bar (mbar.h's MBAR.tree; mbar_build sets it where dialog.c is linked, an app with its own bar sets it):
   a menu title chosen while a dialog window is open (MN_SELECTED: the AES doesn't hold the bar there) is dropped, not
   kept and run after the dialog closes, and the title is shown normal again (menu_tnormal) (MENUS 1.8, MD17). Without it
   the choice is dropped all the same and the app's menu_tnormal is the app's. A dialog over the screen (TOS) can't have one. */
extern OBJECT *dlg_menu;

/* 1 for Esc and Undo, as evnt_multi gives them (scan code in the high
   byte) */
int dlg_esc(short key);
/* 1 for Undo alone */
int dlg_undo(short key);
/* 1 when key cancels a dialog (the guidelines, 3.5; decided 27 Oct 2026):
   Undo always, Esc only where no text field has the cursor (in_field 0).
   In a text field Esc empties the field, as GEM's form_do does */
int dlg_cancel_key(short key, int in_field);

/* the AES's own 3D look (the guidelines, 5.x; decided 24 Oct 2026), where it
   has one (AES 3.4 and newer: TOS 4, MagiC, N.AES, XaAES; asked through
   appl_getinfo(13) where it can be): the box and its text on the 3D
   background, exit buttons as activators, radio buttons and toggles as
   indicators, editable fields left white. Call it once a tree is built,
   before it is drawn; dlg_modal calls it itself. Nothing changes on an
   AES without 3D (TOS 1 to 3; EmuTOS in fewer than 16 colours). */
void dlg_3d(OBJECT *tree);
/* 1 where the AES draws 3D objects */
int dlg_3d_ok(void);
int dlg_3d_why(char *buf, int size);	/* a log line: why 3D is on or off */
/* 1, the default: 3D wherever the AES has it. No app sets it: there is no
   setting for it (a tester's report, 27 Oct 2026: an AES without 3D ignores
   the flags anyway). The tests set 0 to see the flat look on a 3D AES */
extern int dlg_3d_on;

/* Built with -DDLG_CPU only (a program for the ST; not an accessory, nor a
   program for the 68030 alone: 5 KB more for nothing there). Then
   dlg_open and dlg_draw over TOS's own screen, in an app with text.c:
   the root's fill, flat G_BOXTEXTs and plain G_STRINGs by the CPU where
   text.c draws into the screen and the look is flat, the rest by
   objc_draw, the screen the same as objc_draw's (tests/dialog: make cmp).
   1, the default; the tests set 0 for objc_draw alone. dlg_fast_count:
   the draws done so (each one, and each object the CPU drew) */
extern int dlg_fast_on;
/* dlg_draw: the fast way from this share of the dialog on, in 1/8ths
   (4: half of it; smaller parts are objc_draw's, which is as fast there).
   The tests set 0 */
extern int dlg_fast_part;
long dlg_fast_count(void);

/* Built with -DDLG_CLICK (the app links click.c; the guidelines, 5.8):
   dlg_do asks the AES for one click, so a press comes at once (asking for
   two held every press back for the double-click time). DLG_CLICKS is
   what a dialog loop asks dlg_evnt for. A loop of the app's own calls
   dlg_touch after form_button ended the dialog on a press at x, y:
   on a TOUCHEXIT object (a list's row) *next is the object, handed back
   on the press, or the object | 0x8000 when the press was the second of
   a double click and was let go over it, as form_button gave for two
   clicks. The next dlg_evnt first waits for a row's press to be let go
   (the AES would give a button still down as another press).
   dlg_touch_up waits for it now, for a loop that acts on the release
   (5.8: the row drawn on the press, the rest on the release): PRESS_IN,
   PRESS_OUT or PRESS_DRAG (click.h), or -1 when no row is held.
   A loop that does anything before it calls dlg_do again, even a short
   redraw, loses a quick double click on an ST: the next dlg_do's
   dlg_touch_up reads the second press as the first one's release. So call
   dlg_touch_up() (or _idle) right after a row's press comes back, before
   any drawing, then draw the changed rows only (the old and the new
   chosen, a button that became enabled) and the rest after the release
   (EMail's Move dialog, 2.16; EFTP's time-zone list, 2.4: the double was
   never seen) */
#ifdef DLG_CLICK
#define DLG_CLICKS 1
void dlg_touch(OBJECT *tree, short *next, short x, short y);
int dlg_touch_up(void);
/* the same, idle() called at each turn of the wait (press_track's): the
   old row drawn in the next turn after the pressed one (5.8, 1bad614).
   Not called when the button was let go before the first turn: the
   caller calls it once more after */
int dlg_touch_up_idle(void (*idle)(void));
#else
#define DLG_CLICKS 2
#endif

/* a window's own object tree (not a dialog: a program's main window of
   buttons, EConvert's): a press on its EXIT button o taken as a dialog's
   are, only when let go over it, shown pressed meanwhile (graf_watchbox).
   1: let go over it (its SELECTED taken off again; the caller redraws o
   and acts); 0: not one, the button already up (a click a file selector
   left: fsel.h), or let go elsewhere. A button that acted on the press
   emptied EConvert's list on a click it never had (5 Nov 2026) */
int dlg_win_button(OBJECT *tree, short o);

/* the pen of the first npens (16 at most: the UI's) whose colour is nearest
   r, g, b (VDI's 0-1000), read with vq_color; text: one dark enough to read
   on white, where there is one. A UI colour in 16 colours or fewer is never
   a fixed pen number: on a TT pens 9-14 are light (the guidelines 5.x) */
short pen_nearest(short h, short npens, short r, short g, short b, int text);

#endif
