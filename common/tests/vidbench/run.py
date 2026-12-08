#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""VIDBENCH.TTP (make) on one of the family's machines, with the clip made
by videnc.py into each FORMAT the machine's screen holds, as deltas and as
key frames (every frame whole), in one boot: the player shows each file
from memory, copied first (as a network stack would hand it over), and
read from the disk as it goes. Prints a table; exit 1 when a run didn't
end or a frame was shown wrong (the window's sum).

    run.py WORK MACHINE [FORMAT[@WxH]...] [--clip NAME] [--start S] [--secs N] [--fps F]

MACHINE as machines.py names it, with its screen (ST:mono, STE:low,
Falcon-4:256, TT:ttlow, FireBee:65536...). FORMAT: mono, st4, f8, tc16;
by default the one the screen holds. The clips are build/src/NAME.mp4
(tos: Tears of Steel, the talking heads at 3:42, the default; bbb: Big
Buck Bunny at 6:00), both CC-BY, the Blender Foundation (mango.blender.org,
peach.blender.org), fetched by hand into build/, never into git.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "speed"))
import speed  # noqa: E402

CLIPS = {"tos": 222, "bbb": 360}
BY_SCREEN = {"mono": "mono", "low": "st4", "med": None, "16": "st4", "ttmed": "st4",
             "256": "f8", "ttlow": "f8", "65536": "tc16"}
CODE = {"mono": "MO", "st4": "S4", "f8": "F8", "tc16": "TC"}

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("work")
ap.add_argument("machine")
ap.add_argument("formats", nargs="*")
ap.add_argument("--clip", default="tos", choices=CLIPS)
ap.add_argument("--start", type=float)
ap.add_argument("--secs", type=float, default=8)
ap.add_argument("--fps", type=float, default=12.5)
a = ap.parse_args()
screen = a.machine.partition(":")[2]
fmts = a.formats or [BY_SCREEN.get(screen)]
if not fmts[0]:
    sys.exit("run.py: name a FORMAT for the screen %r" % screen)
src = os.path.join(HERE, "build", "src", a.clip + ".mp4")
if not os.path.exists(src):
    sys.exit("run.py: no %s (fetch the clip first; see the doc)" % src)
start = a.start if a.start is not None else CLIPS[a.clip]

r = speed.Rig(a.work, a.machine, display=os.environ.get("RIG_DISPLAY", ":95"))
vids = {}
for i, f in enumerate(fmts):
    fmt, _, size = f.partition("@")
    size = size or "320x200"
    for mode in ("d", "k"):
        cache = os.path.join(HERE, "build", "vid", "%s_%s_%s_%s_%g_%g_%s.vid" % (a.clip, fmt, size, start, a.secs,
                                                                                  a.fps, mode))
        os.makedirs(os.path.dirname(cache), exist_ok=True)
        if not os.path.exists(cache):
            subprocess.run([sys.executable, os.path.join(HERE, "videnc.py"), src, cache, fmt, "--start", str(start),
                            "--secs", str(a.secs), "--fps", str(a.fps), "--size", size] + (["--key"] if mode == "k" else []),
                           check=True)
        name = "%d%s%s.VID" % (i, CODE[fmt], mode.upper())
        vids[name] = (fmt, size, "delta" if mode == "d" else "key", os.path.getsize(cache))
        d = os.path.join(r.hd, "VID")
        os.makedirs(d, exist_ok=True)
        shutil.copy(cache, os.path.join(d, name))
try:
    r.put(os.path.join(HERE, "build", "VIDBENCH.TTP"))
    r.start("C:\\VIDBENCH.TTP", ready="VID done", boot=1800)
    desc = r.describe()
    lines = [l[4:] for l in r.console().splitlines() if l.startswith("VID ")]
finally:
    r.stop()

print("VIDBENCH on", desc, "- clip %s from %g s, %g s at %g fps" % (a.clip, start, a.secs, a.fps))
bad = 0 if "done" in lines else 1
cur = None
rows = []
for l in lines:
    m = re.match(r"C:\\VID\\(\S+): .*?(\d+) frames at", l)
    if m:
        cur = m.group(1)
        continue
    m = re.match(r"in memory: (\d+) of (\d+)", l)
    if m and cur:
        vids[cur] = vids[cur] + (int(m.group(1)), int(m.group(2)))
        continue
    m = re.match(r"(mem|copy|disk): (\d+) frames, (\d+) ms, ([\d.]+) fps, average (\d+) ms, worst (\d+) ms, (\d+) bytes, (.*)",
                 l)
    if m and cur:
        rows.append((cur, m.group(1), int(m.group(2)), int(m.group(3)), float(m.group(4)), int(m.group(6)),
                     int(m.group(7)), m.group(8)))
        bad |= "WRONG" in m.group(8)
        continue
    if cur and l not in ("done",):
        print("  " + l)
        bad |= "doesn't" in l or "not enough" in l
print("  %-9s %-5s %-9s %-5s %7s %7s %8s %6s %9s  %s" % ("file", "fmt", "size", "kind", "run", "frames", "fps",
                                                       "worst", "B/frame", "KB/s at that fps"))
for name, how, n, ms, fps, worst, nb, note in rows:
    fmt, size, kind = vids[name][:3]
    bpf = nb / n if n else 0
    print("  %-9s %-5s %-9s %-5s %7s %7d %8.2f %6d %9.0f  %7.1f  %s" % (
        name, fmt, size, kind, how, n, fps, worst, bpf, bpf * fps / 1024, note))
if not rows:
    print("  no results")
    bad = 1
sys.exit(bad)
