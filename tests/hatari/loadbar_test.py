#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The progress bar of a chat being opened (decided 16 Dec 2026): the
demo's long conversation opened over a slow link (FAKESTNG's tunnel at 500
bytes a second), screenshots every 3 s while it comes in. The bridge's l
lines (AERA Gateway 2.2 on) say how far it has come; ClaudeST draws a bar
under "Loading..." with its caption and per cent, and the chat, once in,
is drawn over it whole.

    loadbar_test.py WORK [MACHINE] [--nvdi]     (default ST:mono)

Checks: the bar in at least two screenshots, its per cent growing (the
filled part longer each time), and none of it left once the chat is in (the
bar's box holds the chat's own text only: no row of it is the bar's frame).
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "common", "tests", "speed"))
sys.path.insert(0, os.path.join(ROOT, "gateway", "claude-st", "bridge"))
import speed  # noqa: E402
import claude_bridge  # noqa: E402

work = os.path.abspath(sys.argv[1])
machine = sys.argv[2] if len(sys.argv) > 2 and not sys.argv[2].startswith("--") else "ST:mono"
nvdi = "--nvdi" in sys.argv
fails = 0


def check(cond, what):
    global fails
    print(("ok    " if cond else "FAIL  ") + what, flush=True)
    fails += not cond


def bar_fill(path):
    """whether the bar is there, and its filled part in pixels: its frame,
    two rows of one dark colour as long as each other (250 pixels or more)
    and 5 to 10 apart, the same left end; the filled part the run of one
    colour two pixels in, on the row between them"""
    from PIL import Image
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()
    runs = {}
    for y in range(60, h - 40):
        x = 180
        while x < w - 30:
            p = px[x, y]
            if sum(p) < 400:
                x0 = x
                while x < w - 30 and px[x, y] == p:
                    x += 1
                if x - x0 >= 250:
                    runs[y] = (x0, x - x0)
            x += 1
    for y, (x0, n) in runs.items():
        for d in range(5, 11):
            if runs.get(y + d) == (x0, n):
                mid = y + d // 2
                p, f = px[x0 + 2, mid], 0
                if sum(p) < 600:
                    while x0 + 2 + f < x0 + n and px[x0 + 2 + f, mid] == p:
                        f += 1
                return True, f
    return False, 0


def main():
    if not hasattr(claude_bridge.Session, "loading"):
        print("needs the AERA Gateway 2.2's bridge in gateway/ (tools/sync-gateway.sh): not run")
        sys.exit(0)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    prg = os.path.join(ROOT, "binary", "prof", "CLAUDEST.PRG")
    r = speed.Rig(work, machine, nvdi=nvdi, extra=["--drive-led", "no"])
    named = os.path.join(work + "-build", "CLAUDEST.PRG")
    os.makedirs(os.path.dirname(named), exist_ok=True)
    shutil.copy(prg, named)
    r.put(named)
    r.extra += r.m.network(rate=500)
    r.write("claudest.inf", "[OPTIONS]\nHOST=127.0.0.1\nPORT=2323\nNATFEATS=1\n")
    bridge = subprocess.Popen([sys.executable, os.path.join(HERE, "speed_bridge.py"),
                               "--backend", "demo", "--tcp", "127.0.0.1:2323"],
                              stdout=open(os.path.join(work, "bridge.log"), "w"), stderr=subprocess.STDOUT)
    shots = []
    try:
        r.start("C:\\CLAUDEST.PRG")
        r.key("F2")
        r.still()
        r.key("Tab")             # the long conversation
        r.still()
        r.key("Return")
        for i in range(8):
            time.sleep(3)
            shots.append(shutil.copy(r.shot("load%d" % i), os.path.join(work, "load%d.png" % i)))
        time.sleep(20)
        r.still()
        done = shutil.copy(r.shot("done"), os.path.join(work, "done.png"))
    finally:
        r.stop()
        bridge.kill()
    seen = [bar_fill(s) for s in shots]
    bars = [f for frame, f in seen if frame]
    print("the bar's filled part, each 3 s:", [f if frame else "-" for frame, f in seen], flush=True)
    check(len(bars) >= 2, "the bar shown while the chat comes in (%d screenshots of %d)" % (len(bars), len(shots)))
    check(bars == sorted(bars) and len(bars) >= 2 and bars[-1] > bars[0], "its filled part growing")
    check(not bar_fill(done)[0], "none of it left once the chat is in")
    print("%d failed" % fails)
    sys.exit(fails != 0)


if __name__ == "__main__":
    main()
