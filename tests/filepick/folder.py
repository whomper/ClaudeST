#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""FPTEST.PRG (make) in folder mode, filepick_folder (C:\\FPFOLDER.TXT there; decided 3 Dec 2026): the dialog
opened on C:\\MUSIC\\, the folders first and the files greyed, the default button "Choose".

The keys' place starts on BONUS, nothing chosen; Down selects LIVE, Down the first file (nothing chosen: a file
can't be), Up LIVE again; Return
opens LIVE (it doesn't take it); Return again takes the folder shown: "FPT folder 1 C:\\MUSIC\\LIVE\\", and
recent[] has it first. Then, with --place, the stand-in Library (FPPLACE.TXT "now"): opened on LIB:\\Manuals\\,
Return takes it with its prefix. Checks: each step changed the screen, the folder taken, idle() called, no CRASH.LOG. The opening's time ("FPT picture
add N ms"), against filepick_run's from run.py, in WORK/times.txt. A screenshot each step in WORK/shots.

    folder.py WORK MACHINE [--nvdi] [--place] [--against]     (--against: filepick_run's opening too)
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run  # noqa: E402  (its files, dates and the rig)


def files(r):
    music = os.path.join(r.hd, "MUSIC")
    for name, size in run.FILES:
        p = os.path.join(music, *name.rstrip("\\").split("\\"))
        if name.endswith("\\"):
            os.makedirs(p, exist_ok=True)
        else:
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.truncate(size)
    for d, ds, fs in os.walk(music):
        for n in ds + fs:
            os.utime(os.path.join(d, n), (run.WHEN, run.WHEN))


def opened(r):
    t = [ln for ln in r.console().splitlines() if ln.startswith("FPT picture add")]
    return t[0] if t else "-"


def opening(work, machine, nvdi, prg, display):
    """filepick_run's opening on the same folder, for the speed row: its "picture add" line"""
    run.scale_for(machine)
    r = run.speed.Rig(work, machine, nvdi=nvdi, display=display)
    try:
        files(r)
        run.shutil.copy(prg, os.path.join(r.hd, "FPTEST.PRG"))
        r.start("C:\\FPTEST.PRG", ready="picture add", boot=900)
        return opened(r)
    finally:
        r.stop()


def session(work, machine, nvdi, prg, display, place=False):
    run.scale_for(machine)
    r = run.speed.Rig(work, machine, nvdi=nvdi, display=display)
    fails, shots = [], {}
    try:
        files(r)
        open(os.path.join(r.hd, "FPFOLDER.TXT"), "w").write("folder\n")
        if place:
            open(os.path.join(r.hd, "FPPLACE.TXT"), "w").write("now\n")
        run.shutil.copy(prg, os.path.join(r.hd, "FPTEST.PRG"))
        r.start("C:\\FPTEST.PRG", ready="picture add", boot=900)
        if "picture add" not in r.console():
            fails.append("the dialog never came")
            return fails, shots, "-"
        run.move(r, 5, 5)
        r.still(most=5)
        prev = shots["1-folder-open"] = r.shot("1-folder-open")
        if place:
            steps = []
            want = "FPT folder 1 LIB:\\Manuals\\"
        else:
            # (name, keys, the screen changes)
            steps = [("2-live", ["Down"], True), ("3-file", ["Down"], True),
                     ("4-live-again", ["Up"], True), ("5-opened", ["Return"], True)]
            want = "FPT folder 1 C:\\MUSIC\\LIVE\\; recent C:\\MUSIC\\LIVE\\"
        for name, keys, changes in steps:
            for k in keys:
                r.key(k)
            r.still(most=20)
            shots[name] = r.shot(name)
            if changes and run.same(prev, shots[name]):
                fails.append("%s: the screen didn't change" % name)
            prev = shots[name]
        if not place and "FPT folder" in r.console():
            fails.append("Return on a chosen folder took it instead of opening it")
        r.key("Return")
        t_end = time.time() + 60
        while time.time() < t_end and "FPT folder" not in r.console():
            time.sleep(1)
        con = r.console()
        got = [ln for ln in con.splitlines() if ln.startswith("FPT folder")]
        if not got or not got[0].startswith(want):
            fails.append("taken: %s, not %s" % (got, want))
        if "idle called" not in con and "FPT done" in con:
            fails.append("idle() never called")
        for d, _, fs in os.walk(r.hd):
            if any(f.upper() == "CRASH.LOG" for f in fs):
                fails.append("CRASH.LOG in %s" % d)
        print("  folder mode%s on %s: %s" % (" in the place" if place else "", r.describe(), opened(r)))
        return fails, shots, opened(r)
    finally:
        r.stop()


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    if len(a) < 2:
        print(__doc__)
        return 2
    work, machine = a[0], a[1]
    prg = os.path.join(HERE, "build", "atari", "FPTEST.PRG")
    fails, _, t = session(os.path.join(work, "folder"), machine, "--nvdi" in sys.argv, prg, run.DISPLAY)
    times = ["%s folder %s" % (machine, t)]
    if "--place" in sys.argv:
        f2, _, t2 = session(os.path.join(work, "place"), machine, "--nvdi" in sys.argv, prg, run.DISPLAY, place=True)
        fails += f2
        times.append("%s place %s" % (machine, t2))
    if "--against" in sys.argv:
        times.append("%s filepick_run %s" % (machine, opening(os.path.join(work, "run"), machine, "--nvdi" in sys.argv,
                                                               prg, run.DISPLAY)))
    os.makedirs(work, exist_ok=True)
    with open(os.path.join(work, "times.txt"), "a") as f:
        f.write("\n".join(times) + "\n")
    for f in fails:
        print("FAIL  " + f)
    print("all passed" if not fails else "%d failed" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
