/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 AERA | Erez Yaary */
/*
 * make gc: a program that runs a dialog, linked as the apps link (-ffunction-sections -fdata-sections,
 * --gc-sections), without dlg_countdown and, built with -DCD, with it. gc_check.sh reads their symbols with nm:
 * without it, none of the countdown's code or data is linked; with it, all of it is.
 */
#include "gem.h"
#include "dialog.h"

enum { ROOT, OK, NOBJ };
static OBJECT tree[NOBJ];

int main(void)
{
	tree[ROOT].ob_next = -1;
	tree[ROOT].ob_head = tree[ROOT].ob_tail = OK;
	tree[ROOT].ob_type = G_BOX;
	tree[ROOT].ob_width = 160, tree[ROOT].ob_height = 48;
	tree[OK].ob_next = ROOT;
	tree[OK].ob_head = tree[OK].ob_tail = -1;
	tree[OK].ob_type = G_BUTTON;
	tree[OK].ob_flags = SELECTABLE | DEFAULT | EXIT | LASTOB;
	tree[OK].ob_spec = (long)"OK";
	tree[OK].ob_x = 40, tree[OK].ob_y = 16, tree[OK].ob_width = 80, tree[OK].ob_height = 16;
#ifdef CD
	dlg_countdown(tree, OK, 3, "OK in %u:%02u", "OK");
#endif
	return dlg_modal(tree, 0, OK);
}
