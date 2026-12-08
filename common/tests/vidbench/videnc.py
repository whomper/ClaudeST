#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""videnc.py: a clip made into a .VID for VIDBENCH.TTP, as a Pi would send
it: decoded, scaled, reduced to what the Atari's screen holds and coded as
the 16-pixel groups that changed since the frame before. The player then
only copies.

    videnc.py SRC OUT.VID FORMAT [--start S] [--secs N] [--fps F] [--size WxH]
              [--dither ordered|fs] [--thresh T] [--merge B] [--key] [--rates]

FORMAT, each as the screen holds it, in a window at the screen's top left:
  mono  1 plane (ST high, a TT's or Falcon's mono), 320x200 by default: a
        window of the 640x400 screen, not doubled (doubling is the CPU's
        work again and four times the bytes); a set bit is black
  st4   ST low's 4 interleaved planes, 320x200, a 16-colour palette made
        for the clip (STE/TT precision, 4 bits a gun)
  f8    a Falcon's or TT's 8 interleaved planes, 320x200, a 256-colour
        palette made for the clip (the Falcon's 6 bits a gun; a TT takes 4)
  tc16  the Falcon's true colour, 16-bit RGB565 pixels, 320x200
  f6    256 colours with only the family's picture pens 192-255 (EVideo):
        each group its six low planes, 12 bytes, a 64-colour palette for
        pens 192 on (the player sets planes 6 and 7: vid_frame6)

--dither: ordered (a 4x4 Bayer matrix: still areas keep the same dots from
frame to frame, so the deltas stay small; the default) or fs (Floyd-
Steinberg: finer, but its dots crawl and every frame changes).
--thresh T: a group is sent only when its pixels differ from what the
screen shows by more than T on average (0-255 a gun; a lossy delta, as
any video codec's): 0, mono's default, sends every group that changed;
st4, f8 and tc16 default to 8 (their dots flip between near colours from
frame to frame, which exact deltas send whole).
--merge B: two runs of a row with a gap of B bytes or fewer between them
are sent as one, the gap's unchanged groups copied again (4, the default,
is a run's head: never more bytes; more trades bytes for the 68000's time
a run, some 150 cycles, about 30 bytes' copying).
--key: every frame whole (one run a row), to compare with the deltas.
--rates: no file; the clip coded at 10, 12.5, 15 and 25 frames a second,
the bytes a frame and the KB/s each needs.

The file (big-endian, as the 68000 reads it):
  64-byte header: "AVID", u16 version 1, u16 format (1, 4, 8, 16), u16 W,
  u16 H, u16 fps*100, u16 frames, u16 key (1) or delta (0), u16 palette
  entries (0, 16, 256), u32 the last frame's screen sum (the window's
  words added, as the player adds them), zeros
  palette: entries x (R, G, B), 8 bits each
  frames: u32 bytes that follow, u16 runs, then each run: u16 skip (groups
  from the last run's end, in the window's row order; never crossing a
  row's end at its start), u16 count (groups), count x group bytes
  (mono 2, st4 8, f6 12, f8 16, tc16 32)
"""
import argparse
import os
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

FORMATS = {"mono": 1, "st4": 4, "f6": 6, "f8": 8, "tc16": 16}
BAYER4 = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], dtype=np.float32) + 0.5) / 16 - 0.5


def frames(src, start, secs, fps, w, h):
    cmd = ["ffmpeg", "-v", "error", "-ss", str(start), "-t", str(secs), "-i", src, "-an",
           "-vf", "fps=%s,scale=%d:%d:force_original_aspect_ratio=increase,crop=%d:%d" % (fps, w, h, w, h),
           "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    raw = subprocess.run(cmd, stdout=subprocess.PIPE, check=True).stdout
    n = len(raw) // (w * h * 3)
    return np.frombuffer(raw[:n * w * h * 3], dtype=np.uint8).reshape(n, h, w, 3)


def bayer(h, w):
    return np.tile(BAYER4, (h // 4 + 1, w // 4 + 1))[:h, :w]


def make_palette(clip, n, bits):
    """a palette of n colours for the whole clip (Pillow's median cut over
    a montage of frames), at the hardware's bits a gun"""
    pick = clip[:: max(1, len(clip) // 16)][:16]
    mont = Image.fromarray(np.concatenate(list(pick), axis=0))
    q = mont.quantize(colors=n, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = np.array(q.getpalette()[:n * 3], dtype=np.int32).reshape(-1, 3)
    if len(pal) < n:
        pal = np.concatenate([pal, np.zeros((n - len(pal), 3), np.int32)])
    lv = (1 << bits) - 1
    pal = np.round(pal * lv / 255) * 255 // lv
    return pal.astype(np.uint8)


def nearest_lut(pal):
    """5-bit RGB cube -> the nearest palette index"""
    c = (np.arange(32) * 255 // 31).astype(np.int32)
    cube = np.stack(np.meshgrid(c, c, c, indexing="ij"), -1).reshape(-1, 1, 3)
    p = pal.astype(np.int32)[None]
    best = np.empty(len(cube), np.uint8)
    for i in range(0, len(cube), 4096):
        d = ((cube[i:i + 4096] - p) ** 2).sum(-1)
        best[i:i + 4096] = d.argmin(1)
    return best.reshape(32, 32, 32)


def reduce(fr, fmt, pal, lut, dither):
    """a frame (H, W, 3) -> pixels: palette indices, or RGB565 for tc16"""
    h, w, _ = fr.shape
    f = fr.astype(np.float32)
    if fmt == "mono":
        g = f @ np.array([0.299, 0.587, 0.114], np.float32)
        if dither == "fs":
            return (np.array(Image.fromarray(g.clip(0, 255).astype(np.uint8)).convert("1")) == 0).astype(np.uint8)
        return (g + bayer(h, w) * 255 < 128).astype(np.uint8)       # 1 = black
    if fmt == "tc16":
        if dither == "ordered":
            b = bayer(h, w)[..., None] * np.array([8, 4, 8], np.float32)
            f = f + b
        f = f.clip(0, 255).astype(np.int32)
        return ((f[..., 0] >> 3) << 11 | (f[..., 1] >> 2) << 5 | (f[..., 2] >> 3)).astype(np.uint16)
    if dither == "fs":
        pimg = Image.new("P", (1, 1))
        pimg.putpalette(np.tile(pal, (256 // len(pal), 1)).reshape(-1).tolist())   # the rest Pillow's zeros would use
        q = np.array(Image.fromarray(fr).quantize(palette=pimg, dither=Image.Dither.FLOYDSTEINBERG))
        return (q % len(pal)).astype(np.uint8)
    spread = 48.0 if len(pal) <= 16 else 20.0
    f = (f + bayer(h, w)[..., None] * spread).clip(0, 255).astype(np.int32) >> 3
    return lut[f[..., 0], f[..., 1], f[..., 2]]


def rgb_of(px, fmt, pal):
    if fmt == "mono":
        return np.repeat(((1 - px) * 255)[..., None], 3, -1).astype(np.int16)
    if fmt == "tc16":
        p = px.astype(np.int32)
        return np.stack([(p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31], -1).astype(np.int16)
    return pal[px].astype(np.int16)


def to_groups(px, fmt):
    """pixels (H, W) -> the screen's bytes, (H, W/16, group bytes)"""
    h, w = px.shape
    g = px.reshape(h, w // 16, 16)
    if fmt == "tc16":
        return g.astype(">u2").view(np.uint8).reshape(h, w // 16, 32)
    planes = FORMATS[fmt]
    bits = 1 << np.arange(15, -1, -1, dtype=np.uint32)
    words = [((g.astype(np.uint32) >> p & 1) * bits).sum(-1).astype(">u2") for p in range(planes)]
    # (np.stack gives the native byte order, little-endian on a PC, whatever its inputs'
    # was: back to big-endian, as the 68000 reads a word)
    return np.stack(words, -1).astype(">u2").view(np.uint8).reshape(h, w // 16, planes * 2)


def encode(clip, fmt, pal, lut, dither, thresh, key, merge=4):
    """-> (the frames' records, the last frame's screen sum)"""
    n, h, w, _ = clip.shape
    upr = w // 16
    ub = FORMATS[fmt] * 2
    shown_rgb = None
    shown = np.zeros((h, upr, ub), np.uint8)      # the window as the player clears it, then shows it
    recs = []
    for fr in clip:
        px = reduce(fr, fmt, pal, lut, dither)
        gr = to_groups(px, fmt)
        rgb = rgb_of(px, fmt, pal)
        if key or shown_rgb is None:
            ch = np.ones((h, upr), bool)
            if not key:
                ch = (gr != shown).any(-1)
        elif thresh <= 0:
            ch = (gr != shown).any(-1)
        else:
            err = np.abs(rgb - shown_rgb).reshape(h, upr, 16, 3).mean((-1, -2))
            ch = err > thresh
        runs = []
        pos = 0
        for y in range(h):
            row = ch[y]
            x = 0
            cur = None
            while x < upr:
                if row[x]:
                    if cur and (x - cur[1]) * ub <= merge:   # a short gap: copied, cheaper than a run's head
                        cur[1] = x + 1
                    else:
                        if cur:
                            runs.append((y, cur[0], cur[1]))
                        cur = [x, x + 1]
                x += 1
            if cur:
                runs.append((y, cur[0], cur[1]))
        body = bytearray()
        for y, x0, x1 in runs:
            lin = y * upr + x0
            body += struct.pack(">HH", lin - pos, x1 - x0)
            body += gr[y, x0:x1].tobytes()
            shown[y, x0:x1] = gr[y, x0:x1]
            pos = y * upr + x1
        if shown_rgb is None:
            shown_rgb = rgb.copy()
        for y, x0, x1 in runs:
            shown_rgb[y, x0 * 16:x1 * 16] = rgb[y, x0 * 16:x1 * 16]
        rec = struct.pack(">H", len(runs)) + bytes(body)
        recs.append(struct.pack(">L", len(rec)) + rec)
    s = int(shown.reshape(-1).view(">u2").astype(np.uint64).sum()) & 0xFFFFFFFF
    return recs, s


def palette_for(clip, fmt):
    if fmt in ("mono", "tc16"):
        return None, None
    pal = make_palette(clip, {"st4": 16, "f6": 64}.get(fmt, 256), 4 if fmt == "st4" else 6)
    return pal, nearest_lut(pal)


def stats(recs):
    sz = [len(r) for r in recs]
    return sum(sz) / len(sz), max(sz[1:] or sz), sz[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src")
    ap.add_argument("out")
    ap.add_argument("format", choices=FORMATS)
    ap.add_argument("--start", type=float, default=0)
    ap.add_argument("--secs", type=float, default=8)
    ap.add_argument("--fps", type=float, default=12.5)
    ap.add_argument("--size", default="320x200")
    ap.add_argument("--dither", choices=("ordered", "fs"), default="ordered")
    ap.add_argument("--thresh", type=float)
    ap.add_argument("--merge", type=int, default=4)
    ap.add_argument("--key", action="store_true")
    ap.add_argument("--rates", action="store_true")
    a = ap.parse_args()
    w, h = (int(v) for v in a.size.split("x"))
    if w % 16:
        sys.exit("videnc: the width must be a multiple of 16")
    thresh = a.thresh if a.thresh is not None else (0 if a.format == "mono" else 8)
    if a.rates:
        print("%s %dx%d, %s dither, threshold %g, %s s from %s s of %s" % (
            a.format, w, h, a.dither, thresh, a.secs, a.start, os.path.basename(a.src)))
        print("  %6s  %10s %10s %10s  %8s %8s" % ("fps", "delta avg", "delta peak", "key", "KB/s d", "KB/s key"))
        for fps in (10, 12.5, 15, 25):
            clip = frames(a.src, a.start, a.secs, fps, w, h)
            pal, lut = palette_for(clip, a.format)
            avg, peak, _ = stats(encode(clip, a.format, pal, lut, a.dither, thresh, False)[0])
            kavg = stats(encode(clip[:4], a.format, pal, lut, a.dither, thresh, True)[0])[0]
            print("  %6g  %10.0f %10d %10.0f  %8.1f %8.1f" % (fps, avg, peak, kavg, avg * fps / 1024, kavg * fps / 1024))
        return
    clip = frames(a.src, a.start, a.secs, a.fps, w, h)
    pal, lut = palette_for(clip, a.format)
    recs, ssum = encode(clip, a.format, pal, lut, a.dither, thresh, a.key, a.merge)
    hdr = b"AVID" + struct.pack(">HHHHHHHHL", 1, FORMATS[a.format], w, h, int(round(a.fps * 100)), len(recs),
                                1 if a.key else 0, 0 if pal is None else len(pal), ssum)
    hdr += bytes(64 - len(hdr))
    pb = b"" if pal is None else pal.tobytes()
    with open(a.out, "wb") as f:
        f.write(hdr + pb + bytes(len(pb) & 1))
        for r in recs:
            f.write(r)
    avg, peak, first = stats(recs)
    print("%s: %s %dx%d, %d frames at %g fps, %s, %s dither, threshold %g: first %d bytes, average %.0f, peak %d; "
          "%.1f KB/s at %g fps" % (a.out, a.format, w, h, len(recs), a.fps, "key" if a.key else "delta", a.dither,
                                   thresh, first, avg, peak, avg * a.fps / 1024, a.fps))


if __name__ == "__main__":
    main()
