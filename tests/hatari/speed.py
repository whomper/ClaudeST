#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ClaudeST's speed rig (the guidelines' Speed: the stock machines set it),
on the family's common/tests/speed: ClaudeST built with
make prof (the timed build at the shipped layout) into WORK-build, the bridge speed_bridge.py's (a long
conversation, a long streamed reply, over STinG through FAKESTNG), and each
action's longest stretch between event calls against its time.

    python3 tests/hatari/speed.py WORK [--machine ST:mono] [--nvdi]

The machines are ST:mono, ST:med and Falcon-4:16 (and Falcon-4:16 with
--nvdi). Exits 1 when an action is over its time.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "common", "tests", "speed"))
import speed  # noqa: E402

STREAM = 50     # a piece of a reply drawn, as a key's answer
SLICE = 100     # a long job's slice: a key answered within 100 ms


def build(work):
    """ClaudeST's timed build (-DAES_PROFILE=20) at the shipped build's
    layout (make prof: common/tools/profpad.py), built apart from binary/"""
    b = os.path.abspath(work)
    shutil.rmtree(b, ignore_errors=True)
    shutil.copytree(os.path.join(ROOT, "st"), os.path.join(b, "st"),
                    ignore=shutil.ignore_patterns("*.o", "*.elf", "*.map", "build.h", "prof"))
    os.symlink(os.path.join(ROOT, "common"), os.path.join(b, "common"))
    subprocess.run(["make", "-s", "-C", os.path.join(b, "st"), "-j8", "prof"], check=True)
    return os.path.join(b, "binary", "prof", "CLAUDEST.PRG")


def shot(r, n):
    """the picture r.act took after its Nth action"""
    return os.path.join(r.shots, next(f for f in sorted(os.listdir(r.shots)) if f.startswith("%02d-" % n)))


def same(a, b, what):
    """pictures a and b alike to the pixel (ImageMagick's compare)"""
    diff = subprocess.run(["compare", "-metric", "AE", a, b, "null:"], capture_output=True, text=True).stderr.split()
    ok = bool(diff) and diff[0] == "0"
    print(("ok    " if ok else "FAIL  ") + "%s (%s pixels differ)" % (what, diff[0] if diff else "?"), flush=True)
    return ok


def left_nothing(before, after, what):
    """a Settings page switch: BEFORE the fuller page, AFTER the next one.
    The pages' area is where they differ right of the list (whose bar moved),
    from its first row to BEFORE's last; its lower half, below General's one
    row and over Gateway's Port, shows one colour in AFTER, the ground"""
    from PIL import Image, ImageChops
    a, b = Image.open(before).convert("RGB"), Image.open(after).convert("RGB")
    box = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v else 0)
    cols = [x for x in range(box.width) if box.crop((x, 0, x + 1, box.height)).getbbox()]
    runs, start = [], None                  # the runs of changed columns: the list's bar, the page
    for i, x in enumerate(cols):
        if start is None:
            start = x
        if i + 1 == len(cols) or cols[i + 1] > x + 8:
            runs.append((start, x))
            start = None
    if len(runs) < 2:
        print("FAIL  %s (no page switch seen)" % what, flush=True)
        return False
    x0, x1 = runs[-1]
    _, y0, _, y1 = box.crop((x0, 0, x1 + 1, box.height)).getbbox()
    low = b.crop((x0, y0 + (y1 - y0) // 2, x1 + 1, y1))
    colours = low.getcolors(1 << 16)
    ok = len(colours) == 1
    print(("ok    " if ok else "FAIL  ") + "%s (%d colours below its rows)" % (what, len(colours)), flush=True)
    return ok


def differ(a, b, what):
    """pictures a and b not alike: something was drawn"""
    diff = subprocess.run(["compare", "-metric", "AE", a, b, "null:"], capture_output=True, text=True).stderr.split()
    ok = bool(diff) and diff[0] not in ("0", "?")
    print(("ok    " if ok else "FAIL  ") + "%s (%s pixels differ)" % (what, diff[0] if diff else "?"), flush=True)
    return ok


def same_area(a, b, box, what):
    """the part x, y, w, h of pictures a and b alike to the pixel"""
    x, y, w, h = box
    cut = []
    for p in (a, b):
        c = os.path.join(os.path.dirname(os.path.dirname(p)), os.path.basename(p)[:-4] + "-cut.png")
        subprocess.run(["convert", p, "-crop", "%dx%d+%d+%d" % (w, h, x, y), "+repage", c], check=True)
        cut.append(c)
    return same(cut[0], cut[1], what)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("work")
    ap.add_argument("--machine", default="ST:mono")
    ap.add_argument("--nvdi", action="store_true")
    ap.add_argument("--prg", help="a profiling build to use instead of building one")
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    prg = a.prg or build(work + "-build")
    r = speed.Rig(work, a.machine, nvdi=a.nvdi, extra=["--drive-led", "no"])
    lock = "/tmp/.X%s-lock" % r.display.lstrip(":")
    for _ in range(100):        # the last run's X server, still going
        if not os.path.exists(lock):
            break
        time.sleep(0.2)
    named = os.path.join(work + "-build", "CLAUDEST.PRG")    # C:\\CLAUDEST.PRG, whatever the build's name
    if os.path.abspath(prg) != named:
        os.makedirs(os.path.dirname(named), exist_ok=True)
        shutil.copy(prg, named)
    r.put(named)
    # over STinG, as on a real Atari: Hatari has no network card, so
    # common's FAKESTNG.PRG stands in for STinG and tunnels the TCP
    # connection over the emulated serial port (machines.py's network())
    r.extra += r.m.network()
    r.write("claudest.inf", "[OPTIONS]\nHOST=127.0.0.1\nPORT=2323\nNATFEATS=1\n")
    bridge = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "hatari", "speed_bridge.py"),
                               "--backend", "demo", "--tcp", "127.0.0.1:2323"],
                              stdout=open(os.path.join(work, "bridge.log"), "w"), stderr=subprocess.STDOUT)
    try:
        r.start("C:\\CLAUDEST.PRG")
        r.act("Recents shown (F2)", speed.WINDOW, lambda: r.key("F2"))
        r.act("list cursor moved (Tab)", speed.KEY, lambda: r.key("Tab"))
        # 40 KB through the emulated network: still() would take a pause for the end
        r.act("a long chat arriving (each slice)", SLICE, lambda: (r.key("Return"), time.sleep(40)))
        r.act("a line up (5 times)", speed.LINE, lambda: r.key(*["Up"] * 5))
        r.act("a line down (5 times)", speed.LINE, lambda: r.key(*["Down"] * 5))
        r.act("a page up (Shift+Up)", speed.PAGE, lambda: r.key("shift+Up"))
        r.act("a page down (Shift+Down)", speed.PAGE, lambda: r.key("shift+Down"))
        r.act("the top (Clr/Home)", speed.WINDOW, lambda: r.key("Home"))
        r.act("the end (Shift+Clr/Home)", speed.WINDOW, lambda: r.key("shift+Home"))
        r.act("letters typed", speed.KEY, lambda: r.type("abcdefgh"))
        r.act("Settings opened (^,)", speed.DIALOG, lambda: r.key("ctrl+comma"))
        # Undo: Esc empties the field with the cursor (the guidelines, 3.5)
        # the fullest page (Gateway) to General: nothing of Gateway's rows
        # below General's may show (the guidelines, 2 and 3 Dec 2026), and no
        # page reaches into the row of air above Cancel and OK
        fails = 0
        g = dict(l.split("=") for l in r.xdo("getwindowgeometry", "--shell", r.win()).split())
        r.xdo("mousemove", str(int(g["X"]) + 4), str(int(g["Y"]) + 4))     # the pointer off the page
        time.sleep(0.4)
        r.still()
        gateway = shutil.copy(r.shot("settings-gateway"), os.path.join(work, "settings-gateway.png"))
        r.key("Tab", "Tab", "Up")               # Address, Port, the list: the page above
        r.still()
        general = shutil.copy(r.shot("settings-general"), os.path.join(work, "settings-general.png"))
        fails += not left_nothing(gateway, general, "Settings, Gateway to General: nothing of Gateway left")
        r.act("Settings closed (Undo), uncovered", speed.WINDOW, lambda: r.key("Undo"))
        crowded = [l for l in r.console().splitlines() if l.startswith("SETCROWDED ")]
        ok = bool(crowded) and crowded[-1] == "SETCROWDED 0"
        fails += not ok
        print(("ok    " if ok else "FAIL  ") + "Settings: no setting in the row above Cancel and OK (%s)"
              % (crowded[-1] if crowded else "not reported"), flush=True)
        r.act("About opened", speed.DIALOG, lambda: r.menu(40, 27))
        r.act("About closed, uncovered", speed.WINDOW, lambda: r.key("Return"))
        r.act("a reply streamed (each piece)", STREAM, lambda: (r.key("BackSpace", "Return"), time.sleep(12)))
        # the reply as it was drawn, piece by piece, is the reply drawn whole
        # (a page up and back: the pane drawn again where the reply stopped
        # it, its "Claude" line at the top; 1 Dec 2026)
        drawn = shutil.copy(r.shot("streamed"), os.path.join(work, "streamed.png"))
        r.key("shift+Up")
        r.still()
        r.key("shift+Down")
        r.still()
        fails += not same(drawn, r.shot("streamed-whole"), "the reply as it streamed is the reply drawn whole")
        fails += not same(shot(r, 3), shot(r, 5), "five lines up and down again: the pane as it arrived")
        # the list scrolled a row at a time: the rows that stay moved on the
        # screen, those that come in drawn (26 Oct 2026: each arrow had
        # blanked the list and its bar, then drawn it all again)
        bx, by, bw, bh = [int(v) for v in
                          [l for l in r.console().splitlines() if l.startswith("LISTBAR ")][-1].split()[1:]]
        # LISTBAR is in the screen's pixels, the clicks and pictures in the
        # window's: Hatari shows each of medium resolution's 200 lines twice
        if a.machine.endswith(":med"):
            by, bh = by * 2, bh * 2
        r.act("the list a row down (Tab, 15 times)", speed.LINE, lambda: r.key(*["Tab"] * 15))
        r.act("the list a row up (Shift+Tab, 15 times)", speed.LINE, lambda: r.key(*["shift+Tab"] * 15))
        r.act("the list a row down (its bar's arrow, 5 clicks)", speed.LINE,
              lambda: [r.click(bx + bw // 2, by + bh - 6) for _ in range(5)])
        r.act("the list a row up (its bar's arrow, 5 clicks)", speed.LINE,
              lambda: [r.click(bx + bw // 2, by + 6) for _ in range(5)])
        fails += not same_area(shot(r, 17), shot(r, 19), (0, by, bx, bh),
                               "five rows down and up again by the bar: the list as it was")
        # a list row the 5.8 way (decided 1 Nov 2026): shown selected on the
        # press, at once; let go elsewhere, nothing more; its chat opened
        # only on a release over it
        def at(x, y):
            g = dict(l.split("=") for l in r.xdo("getwindowgeometry", "--shell", r.win()).split())
            r.xdo("mousemove", str(int(g["X"]) + x), str(int(g["Y"]) + y))
            time.sleep(0.4)
        row_x, row_y = bx - 40, by + 52       # the demo's second chat, not a date heading
        # its tip (the title cut short) shown, then put away: what was under it as it was
        at(bx + 200, row_y)
        r.still()
        bare = shutil.copy(r.shot("tip-before"), os.path.join(work, "tip-before.png"))
        at(row_x, row_y)
        r.still()
        tipped = r.shot("tip-shown")
        r.act("a tip put away (the pointer moved off)", speed.KEY, lambda: at(bx + 200, row_y))
        fails += not differ(bare, tipped, "a list row's tip shown")
        fails += not same(bare, r.shot("tip-gone"), "the tip put away: what was under it as it was")
        at(row_x, row_y)
        r.still()
        before = shutil.copy(r.shot("press-before"), os.path.join(work, "press-before.png"))
        r.act("a list row pressed (shown selected, held)", speed.KEY, lambda: r.xdo("mousedown", "1"))
        held = shutil.copy(r.shot("press-held"), os.path.join(work, "press-held.png"))
        at(bx + 200, row_y)
        r.xdo("mouseup", "1")
        r.still()
        at(row_x, row_y)                        # the pointer where it was: it is in the shot
        r.still()
        fails += not differ(before, held, "a list row pressed: shown selected while the button is held")
        fails += not same(before, r.shot("press-let-go"), "a list row pressed and let go elsewhere: nothing more")
        r.act("a list row clicked (its chat opened on the release)", speed.WINDOW, lambda: r.click(row_x, row_y))
        fails += not differ(before, r.shot("press-clicked"), "a list row clicked: its chat opened")
        # the corpus's other cases (docs/CORPUS.md, the guidelines 1.7): a
        # chat with code and the files you attached and Claude made, and a
        # Hebrew chat, each opened from Recents (F2, then Tab to it)
        for what, tabs, pic in (("a chat with files opened (Fix my GFA BASIC loop)", 3, "corpus-files"),
                                ("a Hebrew chat opened (שאלה על Atari Falcon)", 5, "corpus-hebrew")):
            r.key("F2")
            r.still()
            r.key(*["Tab"] * tabs)
            r.still()
            r.act(what, speed.WINDOW, lambda: r.key("Return"))
            shutil.copy(r.shot(pic), os.path.join(work, pic + ".png"))   # what was timed
        return r.report() or (1 if fails else 0)
    finally:
        r.stop()
        bridge.kill()


if __name__ == "__main__":
    sys.exit(main())
