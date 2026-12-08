#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""VDEC.OVL's tests (Makefile: make test): clips made here by the ffmpeg
program, then

1. test_host (vdec.c on the host, ASan and UBSan) against the ffmpeg
   program's own decoding of each: the pictures byte for byte, the sound
   at most 1 apart (its float made 16-bit: the same rounding, another
   order of sums);
2. a seek: test_host from 2 s gives the pictures the whole clip has from
   the key picture before it;
3. test_host checks: a source that isn't an MP4, one that fails, the tx cap
   (a transform past 2048 points made by FFmpeg's slower kinds, and right);
4. a clip cut short: no crash, the pictures before the cut;
5. each overlay, vdec.ovl under qemu-m68k -cpu m68060 and m68040 (the CT63's
   and, for its code, the V4SA's), vdecfb.ovl under cfv4e, loaded by
   src/ovl.c with its imports, gives
   the host's pictures byte for byte and its sound at most 1 apart, a seek
   too.

run.py BUILDDIR"""
import array
import os
import shutil
import subprocess
import sys

B = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build")
OVL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "vdecovl", "build")
CLIPS = os.path.join(B, "clips")
failed = 0


def check(ok, what):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    failed += not ok


def ff(*args):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y"] + list(args), check=True)


def clips():
    """name: (file, what it is)"""
    os.makedirs(CLIPS, exist_ok=True)
    c = {}
    def p(n):
        return os.path.join(CLIPS, n)
    tone = "sine=f=440:r=%d,aformat=channel_layouts=%s"
    ff("-f", "lavfi", "-i", "testsrc2=s=256x144:r=25", "-f", "lavfi", "-i", tone % (44100, "stereo"), "-t", "4",
       "-c:v", "libx264", "-profile:v", "main", "-g", "25", "-b:v", "300k", "-c:a", "aac", "-b:a", "96k",
       "-movflags", "+faststart", p("av.mp4"))
    c["av"] = (p("av.mp4"), "256x144, 25 a second, H.264 main, AAC stereo 44.1 kHz")
    ff("-f", "lavfi", "-i", "testsrc2=s=320x180:r=30", "-f", "lavfi", "-i", tone % (48000, "mono"), "-t", "3",
       "-c:v", "libx264", "-profile:v", "high", "-bf", "3", "-g", "30", "-b:v", "400k", "-c:a", "aac", "-b:a", "64k",
       "-movflags", "+faststart", p("crop.mp4"))
    c["crop"] = (p("crop.mp4"), "320x180 (coded 320x192, cropped), 30 a second, High with B-pictures, AAC mono 48 kHz")
    ff("-f", "lavfi", "-i", "testsrc2=s=192x108:r=12.5", "-t", "3", "-c:v", "libx264", "-g", "12", "-b:v", "150k",
       p("vonly.mp4"))
    c["vonly"] = (p("vonly.mp4"), "pictures only, 12.5 a second")
    ff("-f", "lavfi", "-i", tone % (22050, "mono"), "-t", "3", "-c:a", "aac", "-b:a", "48k", p("aonly.m4a"))
    c["aonly"] = (p("aonly.m4a"), "sound only (EPlay's case), AAC mono 22.05 kHz")
    ff("-i", p("av.mp4"), "-c", "copy", p("tail.mp4"))
    c["tail"] = (p("tail.mp4"), "its index at the end (no faststart): read from the end first")
    return c


def run(cmd, out):
    with open(out, "w") as f:
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, timeout=900).returncode


def lines(path, kind):
    return [l.split() for l in open(path) if l.startswith(kind + " ")]


def pcm(path, swap=False):
    a = array.array("h")
    a.frombytes(open(path, "rb").read())
    if swap:
        a.byteswap()
    return a


def sound_apart(a, b):
    if len(a) != len(b):
        return None
    return max((abs(x - y) for x, y in zip(a, b)), default=0)


def host_dump(name, clip, extra=()):
    d = os.path.join(B, "host", name)
    os.makedirs(d, exist_ok=True)
    rc = run([os.path.join(B, "test_host")] + list(extra[:1]) + [clip] + list(extra[1:]) + [d], os.path.join(d, "out.txt")) \
        if extra else run([os.path.join(B, "test_host"), "dump", clip, d], os.path.join(d, "out.txt"))
    return d, rc


def main():
    c = clips()
    # 1. the host's against the ffmpeg program's
    for name, (clip, what) in c.items():
        d, rc = host_dump(name, clip)
        head = open(os.path.join(d, "out.txt")).readline().strip()
        ok = rc == 0
        has_v = not name.startswith("aonly")
        has_a = name != "vonly"
        if has_v:
            ff("-i", clip, "-map", "0:v", "-f", "rawvideo", "-pix_fmt", "yuv420p", os.path.join(d, "ff.yuv"))
            same = open(os.path.join(d, "pic.yuv"), "rb").read() == open(os.path.join(d, "ff.yuv"), "rb").read()
            ok = ok and same
        if has_a:
            ff("-i", clip, "-map", "0:a", "-f", "s16le", os.path.join(d, "ff.raw"))
            apart = sound_apart(pcm(os.path.join(d, "snd.raw")), pcm(os.path.join(d, "ff.raw")))
            ok = ok and apart is not None and apart <= 1
        else:
            ok = ok and os.path.getsize(os.path.join(d, "snd.raw")) == 0
        check(ok, "%s, %s: the host's as the ffmpeg program decodes it (%s; %d pictures, %d pieces)" % (
            name, what, head, len(lines(os.path.join(d, "out.txt"), "P")), len(lines(os.path.join(d, "out.txt"), "S"))))
    # 2. a seek: from the key picture at or before 2 s, the same pictures as the whole clip's from there
    whole = lines(os.path.join(B, "host", "av", "out.txt"), "P")
    d, rc = host_dump("av-seek", c["av"][0], ("seek", "2000"))
    got = lines(os.path.join(d, "out.txt"), "P")
    k = [i for i, p in enumerate(whole) if p[1:] == (got[0][1:] if got else None)]
    check(rc == 0 and got and int(got[0][1]) <= 2000 and k and whole[k[0]:] == got,
          "a seek to 2 s: from %s ms (a key picture), %d pictures, the whole clip's from there" % (
              got[0][1] if got else "-", len(got)))
    # 3. the cases with no clip of their own
    out = os.path.join(B, "host", "checks.txt")
    rc = run([os.path.join(B, "test_host"), "checks"], out)
    print(open(out).read().rstrip())
    check(rc == 0, "test_host checks")
    # 4. cut short: the first 60 % of the bytes (its index first: faststart)
    cut = os.path.join(CLIPS, "cut.mp4")
    data = open(c["av"][0], "rb").read()
    open(cut, "wb").write(data[: len(data) * 6 // 10])
    d, rc = host_dump("cut", cut)
    n = len(lines(os.path.join(d, "out.txt"), "P"))
    check(rc in (0, 1) and 0 < n < len(whole) and
          open(os.path.join(d, "pic.yuv"), "rb").read() == open(os.path.join(B, "host", "av", "pic.yuv"), "rb").read()[
              : os.path.getsize(os.path.join(d, "pic.yuv"))],
          "a clip cut short at 60 %%: no crash, its %d pictures the whole clip's first" % n)
    # 5. the overlays under QEMU against the host's
    for cpu, qemu, ovl, out in (("060", "m68060", "vdec.ovl", "060"), ("fb", "cfv4e", "vdecfb.ovl", "fb"),
                                ("060", "m68040", "vdec.ovl", "040")):
        for name, (clip, what) in list(c.items()) + [("av-seek", (c["av"][0], "a seek to 2 s"))]:
            d = os.path.join(B, "run" + out, name)
            os.makedirs(d, exist_ok=True)
            cmd = ["qemu-m68k", "-cpu", qemu, os.path.join(B, cpu, "test_ovl"), os.path.join(OVL, ovl), clip, d]
            if name == "av-seek":
                cmd.append("2000")
            rc = run(cmd, os.path.join(d, "out.txt"))
            h = os.path.join(B, "host", name)
            same = open(os.path.join(d, "pic.yuv"), "rb").read() == open(os.path.join(h, "pic.yuv"), "rb").read()
            apart = sound_apart(pcm(os.path.join(d, "snd.raw"), True), pcm(os.path.join(h, "snd.raw")))
            mem = [l for l in open(os.path.join(d, "out.txt")) if l.startswith("memory")]
            check(rc == 0 and same and apart is not None and apart <= 1 and
                  lines(os.path.join(d, "out.txt"), "P") == lines(os.path.join(h, "out.txt"), "P"),
                  "%s on qemu -cpu %s, %s: the host's pictures, the sound %s apart%s" % (
                      ovl, qemu, name, apart, "; " + mem[0].strip() if mem and name == "av" else ""))
    print("vdec: %s" % ("all passed" if not failed else "%d FAILED" % failed))
    return 1 if failed else 0


if __name__ == "__main__":
    if not shutil.which("ffmpeg") or not shutil.which("qemu-m68k"):
        sys.exit("vdec: needs ffmpeg (with libx264) and qemu-m68k")
    sys.exit(main())
