#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The Performance window (ui/loadwin.c) on the Atari against EPlay's own:
LWTEST.PRG (make prg) with EPlay's rows and fixed figures, on each machine
in the regular and the small view; the window, cut from the screen by the
place it says it opened at, compared pixel for pixel with ref/MACHINE-VIEW.png,
EPlay 1.70's own loadwin.c shot with the same figures (the references are
EPlay's shots, made once; nothing of EPlay runs here). Exit 1 when one
differs by a pixel.

    run.py WORK [MACHINE...]       (Falcon-4:256 STE:mono unless given)
"""
import os
import re
import sys
import time

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "speed"))
import speed  # noqa: E402

work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "build", "work"))
machines = sys.argv[2:] or ["Falcon-4:256", "STE:mono"]
failed = 0


def shoot(machine, view):
    w = os.path.join(work, "%s-%s" % (machine.replace(":", "-"), view))
    r = speed.Rig(w, machine, display=os.environ.get("RIG_DISPLAY", ":94"))
    r.put(os.path.join(HERE, "build", "LWTEST.PRG"))
    if view == "small":
        r.write("SMALL", "small view\n")
    try:
        r.start("C:\\LWTEST.PRG", ready="LWTEST ready", boot=120)
        g = dict(l.split("=") for l in r.xdo("getwindowgeometry", "--shell", r.win()).split())
        r.xdo("mousemove", str(int(g["X"]) + int(g["WIDTH"]) - 3), str(int(g["Y"]) + int(g["HEIGHT"]) - 3))
        time.sleep(4)
        shot = r.shot("window")
        m = re.findall(r"LWTEST window (\d+) (\d+) (\d+) (\d+)", r.console())
    finally:
        r.stop()
    x, y, ww, hh = (int(v) for v in m[-1])
    return Image.open(shot).convert("RGB").crop((x, y, x + ww, y + hh))


for machine in machines:
    for view in ("regular", "small"):
        got = shoot(machine, view)
        ref = os.path.join(HERE, "ref", "%s-%s.png" % (machine.replace(":", "-"), view))
        want = Image.open(ref).convert("RGB")
        same = got.size == want.size and ImageChops.difference(got, want).getbbox() is None
        print(("ok   " if same else "FAIL ") + "%s, the %s view: EPlay's window, pixel for pixel %s" % (
            machine, view, "" if same else "(%s against %s)" % (got.size, want.size)), flush=True)
        failed += not same
        if not same:
            got.save(os.path.join(work, "%s-%s-got.png" % (machine.replace(":", "-"), view)))
print("loadwin on the Atari: %s" % ("all passed" if not failed else "%d FAILED" % failed))
sys.exit(1 if failed else 0)
