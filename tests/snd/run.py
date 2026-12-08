#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""snd_open_raw on the machine: RAWT.PRG (rawtest.c) from C:\\AUTO on each
machine named (machines.py's; an STE, a TT, a Falcon and the FireBee
stand-in, the XBIOS's sound alone, by default), its
findings from the emulator's console. Passes when every line it writes
is "ok" and it gets to its end.

    make prg && python3 run.py [WORK] [MACHINE ...]
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import machines  # noqa: E402

prg = os.path.join(HERE, "build", "atari", "RAWT.PRG")


def run(work, spec):
    hd = os.path.join(work, spec.replace(":", "-"))
    shutil.rmtree(hd, ignore_errors=True)
    os.makedirs(os.path.join(hd, "AUTO"))
    shutil.copy(prg, os.path.join(hd, "AUTO", "RAWT.PRG"))
    m = machines.Machine(spec, hd)
    args = ["hatari"] + m.args() + ["--natfeats", "yes", "--fast-forward", "no", "--sound", "44100",
                                    "--confirm-quit", "no", "--statusbar", "no", "--log-level", "fatal"]
    env = dict(m.env(), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    h = subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         errors="replace")
    lines = []
    t_end = time.time() + 240
    try:
        for l in h.stdout:
            if l.startswith("RAWT"):
                lines.append(l.rstrip())
                print("   ", l.rstrip(), flush=True)
                if l.startswith("RAWT done"):
                    break
            if time.time() > t_end:
                break
    finally:
        h.kill()
        h.wait()
    return m.describe(), lines


def main():
    a = sys.argv[1:]
    work = os.path.abspath(a.pop(0) if a and not a[0][0].isupper() else os.path.join(HERE, "build", "work"))
    failed = 0
    for spec in a or ["STE", "TT", "Falcon", "FireBee"]:
        what, lines = run(work, spec)
        done = any(l.startswith("RAWT done: 0 failed") for l in lines)
        bad = [l for l in lines if "FAIL" in l]
        ok = done and not bad
        print("%s %s: %d checks%s" % ("ok  " if ok else "FAIL", what, sum(1 for l in lines if " ok " in l),
                                       "" if done else ", no end"), flush=True)
        failed += not ok
    print("%d failed" % failed if failed else "all passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
