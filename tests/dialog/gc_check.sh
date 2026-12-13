#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
# gc_check.sh NM NONE.elf WITH.elf: the countdown's symbols (dialog.c's cd_op, cd_set, cd_find, the slots' pointer
# cd, dlg_countdown) absent from the program that never calls dlg_countdown, present in the one that does; cd_hook,
# the one pointer dlg_do tests, in both
NM=$1 NONE=$2 WITH=$3
CD='^(cd|cd_op|cd_set|cd_find|dlg_countdown|dlg_countdown_left)$'
fail=0
none=$($NM "$NONE" | awk '{print $NF}' | grep -E "$CD")
with=$($NM "$WITH" | awk '{print $NF}' | grep -E "$CD" | tr '\n' ' ')
hook=$($NM -S "$NONE" | grep ' cd_hook$')
if [ -n "$none" ]; then echo "FAIL without dlg_countdown, linked: $none"; fail=1
else echo "ok   without dlg_countdown: no countdown symbol linked (nm)"; fi
echo "     its one: $hook"
$NM -S "$NONE" | grep -E ' [bBdD] ' | grep -iE 'cd' | sed 's/^/     data: /'
case "$with" in *cd_op*cd_set*|*cd_set*cd_op*) echo "ok   with dlg_countdown: $with";;
*) echo "FAIL with dlg_countdown, the countdown not seen: $with"; fail=1;; esac
exit $fail
