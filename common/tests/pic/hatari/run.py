#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""PICSLICE's builds (make BEFORE=...), the one before and this tree's,
each on a boot of its own of one of the family's machines: SLB and SLA
(68030, libjpeg-turbo and the DSP) on a Falcon or TT, SL0B and SL0A (68000,
TJpgDec and jpegdc) on an ST; with --tjdsp SLDB and SLDA (68000, TJpgDec
and jpegdc with the DSP's baseline JPEGs: a 68000 program's way on a
Falcon). C:\\P.JPG is a 572 x 429 progressive photo,
C:\\B.JPG the same as a baseline one, made here with Pillow (a photo's
detail: testorig.jpg enlarged, with grain).

Prints each decode's time, turns and longest stretch between pic_poll's
turns, before and after; with the DSP, the stops (a decode stopped in the
DSP's check and half way, then decoded whole: still on the DSP). Exit 1
when this tree's build lost the DSP to a stop, or a program didn't end.
Hatari's Falcon isn't the real one: its DSP's timing and the 68030's
differ from the hardware's.

    run.py WORK MACHINE [--tjdsp]
"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "speed"))
import speed  # noqa: E402


def pictures(hd):
    src = Image.open(os.path.join(HERE, "..", "build", "images", "testorig.jpg")).convert("RGB")
    a = np.array(src.resize((572, 429), Image.BICUBIC), dtype=np.int16)
    a += np.random.default_rng(1).integers(-12, 13, a.shape, dtype=np.int16)
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")
    im.save(os.path.join(hd, "P.JPG"), "JPEG", quality=85, progressive=True)
    im.save(os.path.join(hd, "B.JPG"), "JPEG", quality=85)


pos = [x for x in sys.argv[1:] if not x.startswith("--")]
if len(pos) < 2:
    sys.exit(__doc__)
cpu030 = not pos[1].startswith("ST")
names = ("SLDB", "SLDA") if "--tjdsp" in sys.argv else ("SLB", "SLA") if cpu030 else ("SL0B", "SL0A")
got = {}
desc = ""
for name in names:
    r = speed.Rig(os.path.join(pos[0], name), pos[1], display=os.environ.get("RIG_DISPLAY", ":95"))
    try:
        pictures(r.hd)
        r.put(os.path.join(HERE, "build", name + ".PRG"))
        r.start("C:\\%s.PRG" % name, ready="PSL done", boot=900)
        desc = r.describe()
        got[name] = [l[4:] for l in r.console().splitlines() if l.startswith("PSL ")]
    finally:
        r.stop()
print("pic.c's JPEG slices, on", desc)
bad = 0
for name in names:
    lines = got.get(name, [])
    print("  %s:" % name)
    for l in lines:
        print("    " + l)
    if "done" not in lines:
        print("  %s didn't end" % name)
        bad = 1
    if name == names[1]:
        for l in lines:
            if l.startswith("stop ") and ("on the 68030" in l or "pic_dsp_failed 1" in l):
                print("  FAIL %s: the DSP lost to a stop" % name)
                bad = 1
sys.exit(bad)
