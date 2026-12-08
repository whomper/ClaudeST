#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""snd_scale's time on an 8 MHz ST (machines.py's ST, TOS 1.04): VOLT.PRG (make prg) from C:\\AUTO, its
NatFeats lines printed.

    python3 run.py [WORK]"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import machines  # noqa: E402

work = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "build", "work"))
hd = os.path.join(work, "ST")
shutil.rmtree(hd, ignore_errors=True)
os.makedirs(os.path.join(hd, "AUTO"))
shutil.copy(os.path.join(HERE, "build", "atari", "VOLT.PRG"), os.path.join(hd, "AUTO", "VOLT.PRG"))
m = machines.Machine("ST", hd)
args = ["hatari"] + m.args() + ["--natfeats", "yes", "--fast-forward", "no", "--confirm-quit", "no",
                                "--statusbar", "no", "--log-level", "fatal"]
env = dict(m.env(), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
h = subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
done, t_end = False, time.time() + 300
try:
    for l in h.stdout:
        if l.startswith("VOLT"):
            print(l.rstrip(), flush=True)
            if l.startswith("VOLT done"):
                done = True
                break
        if time.time() > t_end:
            break
finally:
    h.kill()
    h.wait()
print("%s (%s)" % ("done" if done else "FAIL: no end", m.describe()))
sys.exit(0 if done else 1)
