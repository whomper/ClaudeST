#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The list's cell (filepick_cell): FPTEST.PRG (make) as an app with a font of its own gives it.

  cell     C:\\FPCELL.TXT: a cell of 10 x 20. run.py's steps (open, select, a mask, Esc, all); each changes the
           screen as in run.py, and no two texts drawn on a row overlap at that cell (stub/draw.c's check:
           "FPT cell-overlap X Y" on the console)
  --against OLD.PRG   the default cell (no FPCELL.TXT) against FPTEST.PRG built before filepick_cell: run.py's
           steps' shots the same, pixel for pixel

    cell.py WORK MACHINE [--nvdi] [--against OLD.PRG]
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run  # noqa: E402  (its files, steps and the rig)

PRG = os.path.join(HERE, "build", "atari", "FPTEST.PRG")


def cell_session(work, machine, nvdi):
    """run.py's session with FPCELL.TXT on the drive"""
    real = run.speed.Rig.start
    con = {}

    def start(self, *a, **k):
        open(os.path.join(self.hd, "FPCELL.TXT"), "w").write("10x20\n")
        res = real(self, *a, **k)
        con["r"] = self
        return res
    run.speed.Rig.start = start
    try:
        fails, shots = run.session(work, machine, nvdi, PRG, run.DISPLAY)
    finally:
        run.speed.Rig.start = real
    log = con["r"].console() if "r" in con else ""
    over = [l for l in log.splitlines() if "FPT cell-overlap" in l]
    if over:
        fails.append("texts overlap at a 10 x 20 cell: %s" % over[:4])
    return fails, shots


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    if len(a) < 2:
        sys.exit(__doc__)
    work, machine, nvdi = os.path.abspath(a[0]), a[1], "--nvdi" in sys.argv
    against = sys.argv[sys.argv.index("--against") + 1] if "--against" in sys.argv else None
    run.scale_for(machine)
    print("the file dialog's cell on %s%s" % (machine, " with NVDI" if nvdi else ""))
    fails, shots = cell_session(os.path.join(work, "cell"), machine, nvdi)
    if against:
        f_new, new = run.session(os.path.join(work, "default"), machine, nvdi, PRG, run.DISPLAY)
        f_old, old = run.session(os.path.join(work, "before"), machine, nvdi, os.path.abspath(against),
                                 run.DISPLAY)
        fails += ["default: " + f for f in f_new] + ["before: " + f for f in f_old]
        for name in new:
            if name in old and run.same(new[name], old[name]):
                print("ok    %s the same as before filepick_cell, pixel for pixel" % name)
            else:
                fails.append("%s differs from before filepick_cell (%s)" %
                             (name, run.diff_box(new[name], old[name]) if name in old else "not shot"))
    for f in fails:
        print("FAIL  " + f)
    print("all passed" if not fails else "%d failed" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
