#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ClaudeST's window with another program's window over it, under FreeMiNT
and XaAES through common's tests/xaaes/run.py (the AERA Orchestrator's audit,
13 Dec 2026, after EUpdate's tester saw a list drawn over a window lying on
top of it): anything ClaudeST draws outside a WM_REDRAW goes through its
window's rectangle list, under the screen update lock.

WINBOX.PRG (winbox.c, as EUpdate's) opens a window of one colour over the
text, the reply box and, at its last place, the sidebar and the status
line, which ClaudeST draws again by itself outside a WM_REDRAW as it tries
the Gateway it can't reach. The window moves 50 pixels left five times, 4 s
apart: each move a redraw for ClaudeST of what it uncovers. Every
screenshot with the window in it: its work area wholly its colour, nothing
of ClaudeST's on it; in the last, ClaudeST's text drawn again right of it.

    overlap_test.py WORK [falcon|ct60] [--nvdi]

What it can't reach: the text's and the list's scrolls by copying
(blit_scroll, list_blit: the check that the window is wholly in view made
inside the lock since 13 Dec 2026) need chats from the AERA Gateway, which
the XaAES rig's Falcon has no line to (FAKESTNG's serial link is the plain
TOS rigs'); keys, which XaAES gives to the program whose window is on top;
the divider's drag (its XOR columns through the rectangle list since 13
Dec 2026), as a press on it makes XaAES top ClaudeST's window.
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
# 45 s after it starts (ClaudeST's window is up), at 420,50, 200x420: over
# Recents' bar, the text and the reply box; then 50 left five times, 4 s
# apart (at 170 at the last, over the sidebar and the status line)
WINBOX = "45 420 50 200 420 50 5 4\r\n"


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


def winbox_prg(out):
    """WINBOX.PRG from winbox.c, on the objects of common's xaaes rig (make)"""
    b = os.path.join(XA, "build")
    subprocess.run(["make", "-s", "-C", XA], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    cc = "m68k-linux-gnu-gcc"
    inc = subprocess.run([cc, "-print-file-name=include"], capture_output=True, text=True).stdout.strip()
    a = os.path.join(TOP, "common", "atari")
    obj, elf = os.path.join(work, "winbox.o"), os.path.join(work, "winbox.elf")
    subprocess.run([cc, "-m68000", "-Os", "-fomit-frame-pointer", "-ffreestanding", "-fno-builtin", "-fno-pic",
                    "-fno-pie", "-fno-tree-loop-distribute-patterns", "-fno-asynchronous-unwind-tables", "-Wall",
                    "-Werror", "-nostdinc", "-isystem", inc, "-I" + os.path.join(a, "include"), "-I" + a,
                    "-c", "-o", obj, os.path.join(HERE, "winbox.c")], check=True)
    subprocess.run([cc, "-m68000", "-nostdlib", "-static", "-no-pie", "-Wl,--emit-relocs",
                    "-Wl,-T," + os.path.join(a, "link.ld"), "-Wl,--build-id=none", "-Wl,-z,noexecstack",
                    "-Wl,--no-warn-rwx-segments", "-o", elf, os.path.join(b, "crt0.o"), obj,
                    os.path.join(b, "gem.o"), os.path.join(b, "tos.o"), os.path.join(b, "libc.o"),
                    os.path.join(b, "nf.o"), "-lgcc"], check=True)
    subprocess.run([sys.executable, os.path.join(TOP, "common", "tools", "elf2tos.py"), elf, out],
                   check=True, capture_output=True)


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


def main():
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    rel = os.path.join(work, "release")
    os.makedirs(rel)
    shutil.copy(os.path.join(TOP, "binary", "CLAUDEST.PRG"), rel)
    with open(os.path.join(rel, "CLAUDEST.INF"), "w", newline="") as f:
        f.write(INF)
    winbox_prg(os.path.join(rel, "WINBOX.PRG"))
    with open(os.path.join(rel, "WINBOX.TXT"), "w", newline="") as f:
        f.write(WINBOX)
    args = [sys.executable, os.path.join(XA, "run.py"), os.path.join(work, "w"), machines.emutos(),
            os.path.join(rel, "CLAUDEST.PRG"),
            "--copy"] + [os.path.join(rel, f) for f in ("CLAUDEST.INF", "WINBOX.PRG", "WINBOX.TXT")]
    args += ["--cnf", "run c:\\WINBOX.PRG"]
    if nvdi:
        args += ["--nvdi"]
    if how == "ct60":
        args += ["--machine", "ct60"]
    moves = "; ".join(["wait 4; shot"] * 5)
    args += ["--wait", "30", "--steps",
             "move 5 470; until WINBOX opened; wait 3; shot; %s; until WINBOX moved, the last; wait 3; shot"
             % moves]
    print("on", "FreeMiNT 1.17.0 + XaAES,", "the reference NVDI," if nvdi else "EmuTOS's own VDI,",
          "EmuTOS 1.4,", {"falcon": "a Falcon's 68030, VGA", "ct60": "a 68040, _CPU 60 (a CT60's stand-in)"}[how],
          "; WINBOX.PRG's window over ClaudeST's", flush=True)
    r = subprocess.run(args, capture_output=True, text=True, timeout=1500)
    print(r.stdout[-600:], r.stderr[-800:], flush=True)
    check(r.returncode == 0, "the rig's steps ran")
    hl = os.path.join(work, "w", "hatari.log")
    htext = open(hl, errors="replace").read() if os.path.exists(hl) else ""
    check(htext.count("WINBOX moved") == 5, "WINBOX.PRG's window opened and moved five times")
    shots = os.path.join(work, "w", "shots")
    g = sorted(os.listdir(shots)) if os.path.isdir(shots) else []
    seen = 0
    for name in g:
        b = box_in(os.path.join(shots, name))
        if b is None:
            continue
        seen += 1
        check(b[1] == 0, "%s: the window's work area %s wholly its own (%d pixels of another colour)"
              % (name, b[0], b[1]))
        if name == g[-1]:
            # the welcome text it lay over, drawn again right of it
            from PIL import Image
            im = Image.open(os.path.join(shots, name)).convert("RGB")
            dark = sum(1 for x in range(b[0][2] + 8, im.size[0] - 40) for y in range(85, 115)
                       if sum(im.getpixel((x, y))) < 200)
            check(dark > 150, "%s: ClaudeST's text drawn again right of the window (%d dark pixels)"
                  % (name, dark))
    check(seen == 7, "the window in every screenshot after it opened (%d of %d)" % (seen, len(g)))
    out = os.path.join(work, "w", "out")
    check(find(out, "crash.log") is None, "no CRASH.LOG")
    check("Panic" not in htext and "Exception number" not in htext, "no unhandled exception or panic")
    print("%d failed" % fails)
    sys.exit(fails != 0)


if __name__ == "__main__":
    main()
