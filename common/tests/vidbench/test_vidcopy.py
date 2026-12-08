#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""vid_frame and vid_frame6 (common/atari/vidcopy.S) against videnc.py's
frames: each format's .VID played by the 68000 code under qemu-m68k -cpu
m68000 into a window of a wider screen; the screen compared with the
frames decoded here, byte for byte, the window's surroundings untouched
(f6: each group's six planes, planes 6 and 7 all ones).

    python3 test_vidcopy.py BUILD/test_vidcopy      (make test)
    VIDCOPY_CPU=cfv4e python3 test_vidcopy.py BUILD/test_vidcopy_cf     (the ColdFire's, vidcopy_cf.c)
"""
import os
import struct
import subprocess
import sys
import tempfile


HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import videnc  # noqa: E402

PROG = sys.argv[1]
CPU = os.environ.get("VIDCOPY_CPU", "m68000")     # cfv4e: the ColdFire build (vidcopy_cf.c)
failed = 0


def expect(vid, fmt):
    """the screen after every frame, decoded here: (stride, bytes)"""
    w, h, frames, npal = struct.unpack(">HH", vid[8:12]) + struct.unpack(">H", vid[14:16]) + struct.unpack(">H", vid[18:20])
    upr = w // 16
    gin = videnc.FORMATS[fmt] * 2
    gout = 16 if fmt == "f6" else gin
    stride = (upr + 32) * gout
    scr = bytearray(stride * h)
    at = 64 + npal * 3
    at += at & 1
    for _ in range(frames):
        ln = struct.unpack(">L", vid[at:at + 4])[0]
        rec = vid[at + 4:at + 4 + ln]
        runs = struct.unpack(">H", rec[:2])[0]
        i, pos = 2, 0
        for _ in range(runs):
            skip, cnt = struct.unpack(">HH", rec[i:i + 4])
            i += 4
            pos += skip
            y, x = divmod(pos, upr)
            for k in range(cnt):
                g = rec[i + k * gin:i + (k + 1) * gin]
                if fmt == "f6":
                    g += b"\xff\xff\xff\xff"
                o = y * stride + (x + k) * gout
                scr[o:o + gout] = g
            i += cnt * gin
            pos += cnt
        at += 4 + ln
    return bytes(scr)


def main():
    global failed
    work = tempfile.mkdtemp()
    src = os.path.join(work, "clip.mkv")
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x200:rate=25:duration=2",
                    "-c:v", "ffv1", src], check=True)
    for fmt in ("mono", "st4", "f6", "f8", "tc16"):
        for size in ("160x96", "320x200"):
            out = os.path.join(work, "%s_%s" % (fmt, size))
            subprocess.run([sys.executable, os.path.join(HERE, "videnc.py"), src, out + ".vid", fmt, "--secs", "2",
                            "--size", size], check=True, stdout=subprocess.DEVNULL)
            r = subprocess.run(["qemu-m68k", "-cpu", CPU, PROG, out + ".vid", out + ".scr"],
                               capture_output=True, text=True)
            vid = open(out + ".vid", "rb").read()
            got = open(out + ".scr", "rb").read() if r.returncode == 0 else b""
            ok = r.returncode == 0 and got == expect(vid, fmt)
            print(("ok   " if ok else "FAIL ") + "%s %s: %s, the screen as decoded here" % (fmt, size, r.stdout.strip() or r.stderr.strip()))
            failed += not ok
    print("vidcopy: %s" % ("all passed" if not failed else "%d FAILED" % failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
