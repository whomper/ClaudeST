#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The terminate handler (atari/term.c) on a machine: TERMSND.PRG (make prg) plays sound and its child
ends badly, then the next program must find Timer A, the DMA and the sound free, and play.

    python3 run.py [WORK] [--no-mint]

Plain TOS, from C:\\AUTO (machines.py's): a Falcon (TOS 4.04) whose child crashes (the catcher, then the
handler) and one whose child quits with everything running; an STE (TOS 1.62) whose child crashes. Under
FreeMiNT with XaAES (../xaaes/run.py: make base there first; --no-mint leaves it out): a child killed by
SIGTERM, one by a bus error (SIGBUS), and an illegal instruction (SIGILL)."""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import machines  # noqa: E402

PRG = os.path.join(HERE, "build", "atari", "TERMSND.PRG")
TOS_CASES = [("Falcon", "c", "a crash under TOS 4.04"), ("Falcon", "q", "a Pterm with all of it running, TOS 4.04"),
             ("STE", "c", "a crash under TOS 1.62")]
MINT_CASES = [("t", "SIGTERM under FreeMiNT"), ("b", "a bus error (SIGBUS) under FreeMiNT"),
              ("c", "an illegal instruction (SIGILL) under FreeMiNT")]


def judge(what, lines):
    done = any(l.startswith("TSND done: 0 failed") for l in lines)
    term = any(l.startswith("AERA term") for l in lines)
    bad = [l for l in lines if "FAIL" in l]
    ok = done and term and not bad
    print("%s %s: %d checks%s%s" % ("ok  " if ok else "FAIL", what, sum(1 for l in lines if l.startswith("TSND ok")),
                                     "" if term else ", the handler didn't run", "" if done else ", no end"),
          flush=True)
    for l in bad:
        print("     " + l)
    return ok


def tos_case(work, spec, mode):
    hd = os.path.join(work, "%s-%s" % (spec, mode))
    shutil.rmtree(hd, ignore_errors=True)
    os.makedirs(os.path.join(hd, "AUTO"))
    shutil.copy(PRG, os.path.join(hd, "AUTO", "TERMSND.PRG"))
    with open(os.path.join(hd, "TERMSND.INF"), "w") as f:
        f.write(mode)
    m = machines.Machine(spec, hd)
    args = ["hatari"] + m.args() + ["--natfeats", "yes", "--fast-forward", "no", "--sound", "44100",
                                    "--confirm-quit", "no", "--statusbar", "no", "--log-level", "fatal"]
    env = dict(m.env(), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    h = subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    lines, t_end = [], time.time() + 240
    try:
        for l in h.stdout:
            if l.startswith(("TSND", "AERA term")):
                lines.append(l.rstrip())
                if l.startswith("TSND done"):
                    break
            if time.time() > t_end:
                break
    finally:
        h.kill()
        h.wait()
    return m.describe(), lines


def mint_case(work, mode):
    w = os.path.join(work, "mint-" + mode)
    inf = os.path.join(work, "inf-" + mode)
    os.makedirs(inf, exist_ok=True)
    with open(os.path.join(inf, "TERMSND.INF"), "w") as f:
        f.write(mode)
    subprocess.run([sys.executable, os.path.join(HERE, "..", "xaaes", "run.py"), w, machines.emutos(), PRG,
                    "--copy", os.path.join(inf, "TERMSND.INF"), "--display", ":106",
                    "--steps", "until TSND start 200; until TSND done 120; wait 2"], capture_output=True, text=True)
    log = open(os.path.join(w, "hatari.log"), errors="replace").read() if os.path.exists(os.path.join(w, "hatari.log")) else ""
    return [l.rstrip() for l in log.splitlines() if l.startswith(("TSND", "AERA term"))]


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    work = os.path.abspath(a[0] if a else os.path.join(HERE, "build", "work"))
    os.makedirs(work, exist_ok=True)
    failed = 0
    for spec, mode, what in TOS_CASES:
        desc, lines = tos_case(work, spec, mode)
        failed += not judge("%s (%s)" % (what, desc), lines)
    if "--no-mint" not in sys.argv:
        for mode, what in MINT_CASES:
            failed += not judge(what, mint_case(work, mode))
    print("%d failed" % failed if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
