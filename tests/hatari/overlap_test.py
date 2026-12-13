#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ClaudeST's window with another program's window over it, under FreeMiNT
and XaAES through common's tests/xaaes/run.py (the AERA Orchestrator's audit,
13 Dec 2026, after EUpdate's tester saw a list drawn over a window lying on
top of it): anything ClaudeST draws outside a WM_REDRAW goes through its
window's rectangle list, under the screen update lock.

WINBOX.PRG (common's tests/xaaes/winbox.c) is another program's window of
one colour. Two runs:

moves   it opens over the text and the reply box, then moves 50 pixels left
        five times, 4 s apart, to lie over the sidebar and the status line,
        which ClaudeST draws again by itself outside a WM_REDRAW as it tries
        the Gateway it can't reach. Each move is a redraw for ClaudeST of
        what it uncovers. In the last screenshot, ClaudeST's text is drawn
        again right of it.
divider it opens over the divider's middle; ClaudeST's window is clicked (to
        the top: XaAES gives a press only to the top window), its divider
        pressed above WINBOX's window and dragged right slowly, and WINBOX
        asks to be topped again while the press is held (its TOP mode).
        XaAES keeps that back until the drag lets go of the screen update
        lock (seen 13 Dec 2026), so the held screenshot shows ClaudeST's
        window on top with the divider's line, and the next WINBOX's,
        clean. The divider's XOR columns go through the rectangle list,
        read at each step of the drag, for an AES that would top another
        window during the lock.

Every screenshot with the window in it: its work area wholly its colour,
nothing of ClaudeST's on it.

    overlap_test.py WORK [falcon|ct60] [--nvdi]

What it can't reach: the text's and the list's scrolls by copying
(blit_scroll, list_blit: the check that the window is wholly in view made
inside the lock since 13 Dec 2026) need chats from the AERA Gateway, which
the XaAES rig's Falcon has no line to (FAKESTNG's serial link is the plain
TOS rigs'); keys, which XaAES gives to the program whose window is on top.
Needs make base in common/tests/xaaes.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.normpath(os.path.join(HERE, "..", ".."))
XA = os.path.join(TOP, "common", "tests", "xaaes")
sys.path.insert(0, os.path.join(TOP, "common", "tools"))
import machines  # noqa: E402

work = os.path.abspath(sys.argv[1])
how = sys.argv[2] if len(sys.argv) > 2 and not sys.argv[2].startswith("--") else "falcon"
nvdi = "--nvdi" in sys.argv
fails = 0
INF = "[OPTIONS]\r\nHOST=127.0.0.1\r\nPORT=2323\r\nNATFEATS=1\r\nLOG=1\r\n"
# moves: 45 s after it starts (ClaudeST's window is up), at 420,50, 200x420:
# over Recents' bar, the text and the reply box; then 50 left five times, 4 s
# apart (at 170 at the last, over the sidebar and the status line)
MOVES = "45 420 50 200 420 50 5 4\r\n"
# divider: at 120,170, 200x220, over the divider (x 185 or so) from y 190
# down; no moves; topped again 5 s after it opened, while the press is held
DIVIDER = "45 120 170 200 220 0 0 5 1\r\n"
# the divider pressed above WINBOX's window and dragged 140 right in 40
# steps 250 ms apart (10 s, held over WINBOX's topping), the shot still held
HOLD = "hold 186 120 326 120 40 250"
WORK_W = 193        # its work area's width, 200 less XaAES's frame


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    fails += not cond


def find(top, name):
    """a file under top, its name in any case"""
    for d, _, fs in os.walk(top):
        for f in fs:
            if f.lower() == name:
                return os.path.join(d, f)
    return None


def is_green(p):
    return p[1] > 200 and p[0] < 80 and p[2] < 80


def box_in(path):
    """the window's work area in a screenshot (the bounding box of its
    colour, pen 3's green), and how many pixels in it are another colour;
    None when the window isn't there"""
    from PIL import Image
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()
    green = [[1 if is_green(px[x, y]) else 0 for x in range(w)] for y in range(h)]
    # its rows and columns: those with more than 40 of its pixels (XaAES's
    # own green, the size box, is smaller)
    cols = [x for x in range(w) if sum(green[y][x] for y in range(h)) > 40]
    rows = [y for y in range(h) if sum(green[y]) > 40]
    if not cols or not rows:
        return None
    box = (min(cols), min(rows), max(cols) + 1, max(rows) + 1)
    if (box[2] - box[0]) * (box[3] - box[1]) < 5000:
        return None
    other = sum(1 for y in range(box[1], box[3]) for x in range(box[0], box[2]) if not green[y][x])
    return box, other


def run(name, winbox, steps):
    """ClaudeST and WINBOX.PRG under XaAES; the screenshots' paths and
    hatari.log's text"""
    w = os.path.join(work, name)
    rel = os.path.join(w, "release")
    os.makedirs(rel)
    shutil.copy(os.path.join(TOP, "binary", "CLAUDEST.PRG"), rel)
    shutil.copy(os.path.join(XA, "build", "WINBOX.PRG"), rel)
    for f, text in (("CLAUDEST.INF", INF), ("WINBOX.TXT", winbox)):
        with open(os.path.join(rel, f), "w", newline="") as fh:
            fh.write(text)
    args = [sys.executable, os.path.join(XA, "run.py"), os.path.join(w, "w"), machines.emutos(),
            os.path.join(rel, "CLAUDEST.PRG"),
            "--copy"] + [os.path.join(rel, f) for f in ("CLAUDEST.INF", "WINBOX.PRG", "WINBOX.TXT")]
    args += ["--cnf", "run c:\\WINBOX.PRG", "--wait", "30", "--steps", steps]
    if nvdi:
        args += ["--nvdi"]
    if how == "ct60":
        args += ["--machine", "ct60"]
    r = subprocess.run(args, capture_output=True, text=True, timeout=1500)
    print(r.stdout[-400:], r.stderr[-800:], flush=True)
    check(r.returncode == 0, "%s: the rig's steps ran" % name)
    hl = os.path.join(w, "w", "hatari.log")
    htext = open(hl, errors="replace").read() if os.path.exists(hl) else ""
    check(find(os.path.join(w, "w", "out"), "crash.log") is None, "%s: no CRASH.LOG" % name)
    check("Panic" not in htext and "Exception number" not in htext, "%s: no unhandled exception or panic" % name)
    shots = os.path.join(w, "w", "shots")
    return [os.path.join(shots, s) for s in sorted(os.listdir(shots))] if os.path.isdir(shots) else [], htext


def covered(name, shots):
    """each screenshot with the window in it: its work area its own; the
    boxes found"""
    found = []
    for s in shots:
        b = box_in(s)
        if b is None:
            continue
        if b[0][2] - b[0][0] > WORK_W + 4:
            # wider than its work area: taken while XaAES was drawing a
            # move, the window at both places, its frame between
            print("--   %s, %s: taken during a move (green over %d pixels across), not judged"
                  % (name, os.path.basename(s), b[0][2] - b[0][0]), flush=True)
            continue
        found.append((s, b[0]))
        check(b[1] == 0, "%s, %s: the window's work area %s wholly its own (%d pixels of another colour)"
              % (name, os.path.basename(s), b[0], b[1]))
    return found


def main():
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    subprocess.run(["make", "-s", "-C", XA], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("on", "FreeMiNT 1.17.0 + XaAES,", "the reference NVDI," if nvdi else "EmuTOS's own VDI,",
          "EmuTOS 1.4,", {"falcon": "a Falcon's 68030, VGA", "ct60": "a 68040, _CPU 60 (a CT60's stand-in)"}[how],
          "; WINBOX.PRG's window over ClaudeST's", flush=True)

    moves = "; ".join(["wait 4; shot"] * 5)
    shots, htext = run("moves", MOVES, "move 5 470; until WINBOX opened; wait 3; shot; %s; "
                       "until WINBOX moved, the last; wait 3; shot" % moves)
    check(htext.count("WINBOX moved") == 5, "moves: WINBOX.PRG's window opened and moved five times")
    found = covered("moves", shots)
    check(len(found) >= 6 and len(shots) == 7, "moves: the window judged in %d of %d screenshots after it "
          "opened (one may catch a move)" % (len(found), len(shots)))
    if found and found[-1][0] == shots[-1]:
        # the welcome text it lay over, drawn again right of it
        from PIL import Image
        im = Image.open(shots[-1]).convert("RGB")
        dark = sum(1 for x in range(found[-1][1][2] + 8, im.size[0] - 40) for y in range(85, 115)
                   if sum(im.getpixel((x, y))) < 200)
        check(dark > 150, "moves: ClaudeST's text drawn again right of the window (%d dark pixels)" % dark)

    shots, htext = run("divider", DIVIDER, "move 5 470; until WINBOX opened; click 500 300; wait 1; shot; %s; wait 3; shot" % HOLD)
    check("WINBOX topped" in htext, "divider: WINBOX.PRG's window topped itself while the press was held")
    found = covered("divider", shots)
    # the first, ClaudeST's window topped by the click, hides it; held,
    # XaAES keeps WINBOX's topping back while ClaudeST's drag holds the
    # screen update lock; let go, WINBOX's window is on top again, clean
    check(len(shots) == 3 and [f[0] for f in found] == shots[2:],
          "divider: WINBOX's window kept back while the drag held the lock, on top once let go "
          "(in %s)" % ", ".join(os.path.basename(f[0]) for f in found))
    if len(shots) == 3:
        # the drag happened: above WINBOX's window, what was held (the
        # divider's line) and what came after (the sidebar at its new
        # width) differ
        from PIL import Image
        held, after = (Image.open(s).convert("RGB") for s in shots[1:])
        diff = sum(1 for x in range(180, 360) for y in range(70, 165)
                   if held.getpixel((x, y)) != after.getpixel((x, y)))
        check(diff > 100, "divider: the divider dragged (%d pixels differ above the window, held and after)" % diff)
    print("%d failed" % fails)
    sys.exit(fails != 0)


if __name__ == "__main__":
    main()
