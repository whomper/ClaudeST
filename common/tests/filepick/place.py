#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""FPTEST.PRG (make) with a place beside the drives (filepick.h's FP_PLACE; fptest.c's stand-in Library,
C:\\FPPLACE.TXT there). Four sessions:

  open   the drive pop-up gains "Library" below a line once it answers; chosen, the dialog shows its top
         folder (Lib on the drive button, pages and dates, Find in the Name field's place, All and None
         gone); Return on Manuals opens it; "internals" and Return searches from there (60 found, 50 a
         page: Down to the list's end fetches the next 50); Esc empties the field, Esc again brings the
         folder back; Return on a document takes LIB:\\Manuals\\ and its name;
  result a result taken: its whole path (LIB:\\Manuals\\Atari\\Atari ST Internals.pdf);
  save   save mode opened in the Library: the place's note under the list, the name it proposes (57
         characters: the field scrolls); a name with '/' refused with the app's alert; a name in the folder
         asks "... is there already. Replace it?"; the proposal saved with ".pdf" added;
  late   a place that never answers, connecting all the time: the drive pop-up shows its waiting words
         greyed below a line ("Library (connecting...)"), and a dialog asked to open in it opens on a
         drive; cancelled, dir is that drive's folder and recent[0] unchanged;
  gone   a place that gave up (ready() -1): the drives alone in the pop-up, as late was before;
  lone   as late with no drive's folder among the recent: the drive's root, and the program's empty
         strings (one merged literal) never written (EPDF 2.55's took the dialog's folder).

Checks the console's calls, each step changes the screen, no CRASH.LOG. A screenshot each step in WORK/shots.

    place.py WORK MACHINE [--nvdi]
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run  # noqa: E402  (its files, dates and the rig)


def wait_for(r, text, secs=30):
    t_end = time.time() + secs
    while time.time() < t_end and text not in r.console():
        time.sleep(0.5)
    return text in r.console()


def keys(r, ks):
    for k in ks:
        if k.startswith("type:"):
            r.type(k[5:])
        else:
            r.key(k)


def start(r, prg, how, save=False):
    open(os.path.join(r.hd, "FPPLACE.TXT"), "w").write(how + "\n")
    if save:
        open(os.path.join(r.hd, "FPSAVE.TXT"), "w").write("save\n")
    os.makedirs(os.path.join(r.hd, "MUSIC"), exist_ok=True)
    run.shutil.copy(prg, os.path.join(r.hd, "FPTEST.PRG"))
    r.start("C:\\FPTEST.PRG", ready="picture add", boot=900)
    return "picture add" in r.console()


def drive_pop(r, geom, name):
    """the drive pop-up opened: its box (w, h, x, y) in the screen's pixels"""
    x, y, w, h = geom["drive"]
    run.move(r, x + w // 2, y + h // 2)	# (the pointer where the click will be: the box is the pop-up's alone)
    r.still(most=5)
    before = r.shot(name + "-before")
    r.click(x * run.SX + w * run.SX // 2, y * run.SY + h * run.SY // 2)
    r.still(most=10)
    after = r.shot(name)
    return run.diff_box(before, after), after


def cancel(r, geom):
    """Cancel clicked (Esc leaves the dialog open)"""
    x, y, w, h = geom["cancel"]
    r.click((x + w // 2) * run.SX, (y + h // 2) * run.SY)


def session(work, machine, nvdi, prg, display, how):
    run.scale_for(machine)
    r = run.speed.Rig(work, machine, nvdi=nvdi, display=display)
    fails, shots = [], {}
    prev = None

    def step(name, ks, changes=True):
        nonlocal prev
        keys(r, ks)
        r.still(most=20)
        shots[name] = r.shot(name)
        if changes and prev is not None and run.same(prev, shots[name]):
            fails.append("%s: the screen didn't change" % name)
        prev = shots[name]

    try:
        if not start(r, prg, {"late": "late", "gone": "gone", "lone": "lone", "save": "now"}.get(how, "on"), save=how == "save"):
            fails.append("the dialog never came")
            return fails, shots
        geom = run.geometry(r.console())
        rowh = geom["type"][3]
        time.sleep(1.5)			# (the place's polls: it answers from its fifth)
        if how == "lone":
            # recent[] holds no drive's folder: the dialog opens on the drive's root; cancelled, the
            # folder shown comes back in dir and the program's empty strings stay empty
            cancel(r, geom)
            if not wait_for(r, "FPT empty"):
                fails.append("lone: the dialog didn't end")
            if "FPT list" in r.console():
                fails.append("lone: a place that never answered was listed")
            if "FPT empty kept" not in r.console():
                fails.append("lone: the dialog wrote its folder over the program's empty string")
            if not any(l.startswith("FPT dir ") and l[8:9] != "L" and l[9:11] == ":\\"
                       for l in r.console().splitlines()):
                fails.append("lone: dir isn't the drive's folder shown: %s" %
                             [l for l in r.console().splitlines() if l.startswith("FPT dir")])
            print("  lone: %s" % [l for l in r.console().splitlines() if l.startswith(("FPT dir", "FPT empty"))])
            return fails, shots
        if how in ("late", "gone"):
            box, shot = drive_pop(r, geom, how + "-drive")
            r.key("Escape")
            r.still(most=10)
            if "FPT list" in r.console():
                fails.append("a place that never answered was listed")
            bh = box[1] // run.SY if box else 0
            # A: B: C: alone (gone), or with a line and the greyed waiting words (late)
            if how == "gone" and (not box or bh > 4 * (rowh + 2) + 6):
                fails.append("gone: the drive pop-up is %s high, the drives' alone %d" % (bh, 3 * (rowh + 2)))
            if how == "late" and (not box or bh < 5 * (rowh + 2) - 6 or bh > 6 * (rowh + 2) + 6):
                fails.append("late: the drive pop-up is %s high, the drives' and two rows %d" % (bh, 5 * (rowh + 2)))
            print("  %s: the drive pop-up %s px high, the dialog on %s" %
                  (how, bh, "a drive" if "FPT list" not in r.console() else "the place"))
            cancel(r, geom)		# (the drive's folder the dialog showed back in dir)
            if not wait_for(r, "FPT empty"):
                fails.append("%s: the dialog didn't end" % how)
            if "FPT dir C:\\MUSIC\\LIVE\\; recent C:\\MUSIC\\LIVE\\" not in r.console():
                fails.append("%s: dir and recent[0]: %s" % (how,
                             [l for l in r.console().splitlines() if l.startswith("FPT dir")]))
            if "FPT empty kept" not in r.console():
                fails.append("%s: the program's empty string written" % how)
            return fails, shots
        if how == "save":
            run.move(r, 5, 5)
            r.still(most=5)
            prev = shots["s1-open"] = r.shot("s1-open")
            if "FPT list \\Manuals\\" not in r.console():
                fails.append("save: the dialog didn't open in the Library's \\Manuals\\")
            step("s2-bad", ["type:/x", "Return"])
            step("s3-bad-ok", ["Return"])
            step("s4-there", ["Escape", "type:Atari ST Internals", "Return"])
            step("s5-kept", ["Return"])
            step("s6-proposed", ["Escape", "type:Atari ST Internals, second edition with the BIOS listings"])
            r.key("Return")
            if not wait_for(r, "FPT saved"):
                fails.append("save: nothing saved")
            want = "FPT saved 1 LIB:\\Manuals\\Atari ST Internals, second edition with the BIOS listings.pdf"
            if want not in r.console():
                fails.append("saved: %s" % [l for l in r.console().splitlines() if l.startswith("FPT saved")])
            print("  save in the place on %s" % r.describe())
            return fails, shots
        # open, result: the Library from the drive pop-up's last row
        box, shot = drive_pop(r, geom, "l1-drive")
        if not box:
            fails.append("the drive pop-up didn't open")
            return fails, shots
        bw, bh, bx, by = box[0] // run.SX, box[1] // run.SY, box[2] // run.SX, box[3] // run.SY
        shots["l1-drive"] = shot
        r.click((bx + 30) * run.SX, (by + bh - 2 - (rowh + 2) // 2) * run.SY)
        r.still(most=20)
        prev = shots["l2-top"] = r.shot("l2-top")
        if "FPT list \\\n" not in r.console() + "\n" and "FPT list \\" not in r.console():
            fails.append("the Library's top folder wasn't listed")
        step("l3-manuals", ["Down", "Up", "Return"])	# (the keys' place on Manuals: the folder opened)
        if "FPT list \\Manuals\\" not in r.console():
            fails.append("Return on Manuals didn't open it")
        if how == "result":
            step("r1-found", ["type:internals", "Return"])
            if "FPT find \\Manuals\\ internals 0" not in r.console():
                fails.append("the search wasn't from \\Manuals\\")
            r.key("Down")
            r.key("Up")
            r.key("Return")
            if not wait_for(r, "FPT took"):
                fails.append("result: nothing taken")
            if "FPT took LIB:\\Manuals\\Atari\\Atari ST Internals.pdf" not in r.console():
                fails.append("result took: %s" % [l for l in r.console().splitlines() if "took" in l])
            print("  a result taken on %s" % r.describe())
            return fails, shots
        step("l4-found", ["type:internals", "Return"])
        step("l5-end", ["Down"] * 52)
        if not wait_for(r, "FPT find \\Manuals\\ internals 50", 15):
            fails.append("the list's end didn't fetch the next 50")
        step("l6-emptied", ["Escape"])
        step("l7-folder", ["Escape"])
        if not run.same(shots["l7-folder"], shots["l3-manuals"]):
            fails.append("Esc in the empty field didn't bring the folder back as it was")
        r.key("Down")
        r.key("Return")
        if not wait_for(r, "FPT took"):
            fails.append("open: nothing taken")
        if "FPT took LIB:\\Manuals\\Atari ST Internals.pdf" not in r.console():
            fails.append("open took: %s" % [l for l in r.console().splitlines() if "took" in l])
        if "recent LIB:\\Manuals\\" not in r.console():
            fails.append("the Library's folder isn't first in recent[]")
        print("  open in the place on %s" % r.describe())
    finally:
        for d, _, fs in os.walk(r.hd):
            if any(f.upper() == "CRASH.LOG" for f in fs):
                fails.append("CRASH.LOG in %s" % d)
        r.stop()
    return fails, shots


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    if len(a) < 2:
        print(__doc__)
        return 2
    work, machine = a[0], a[1]
    prg = os.path.join(HERE, "build", "atari", "FPTEST.PRG")
    fails = []
    for how in [h for h in ("open", "result", "save", "late", "gone", "lone") if h in os.environ.get("FPT_ONLY", h)]:
        f, _ = session(os.path.join(work, how), machine, "--nvdi" in sys.argv, prg, run.DISPLAY, how)
        fails += ["%s: %s" % (how, x) for x in f]
    for f in fails:
        print("FAIL  " + f)
    print("all passed" if not fails else "%d failed" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
