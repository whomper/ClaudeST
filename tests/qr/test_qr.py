#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""src/qr.c's codes (qrdump's output) against the oracles there are:

- python's qrcode (pip install qrcode): the same bytes at level M, byte mode,
  in the smallest version qrcode itself picks, made with each of the 8 masks;
  ours must be the one of them with the lowest penalty as Nayuki's library
  scores it (worked out here; qrcode's own score is not the same, so its own
  choice of mask can differ);
- Nayuki's own python version, qrcodegen (pip install qrcodegen), where it
  is: the whole code, mask and all;
- zbarimg (zbar-tools), where it is: every 7th code drawn into a picture and
  read back, the bytes the same.

    python3 test_qr.py OUTPUT
"""
import os
import shutil
import subprocess
import sys
import tempfile

CAP = [14, 26, 42, 62, 84, 106, 122, 152, 180, 213]


def parse(path):
    codes, refused, fails = [], [], []
    lines = open(path).read().split("\n")
    i = 0
    while i < len(lines):
        f = lines[i].split()
        if f and f[0] == "code":
            n, size = int(f[1]), int(f[2])
            data = bytes.fromhex(lines[i + 1])
            rows = lines[i + 2:i + 2 + size]
            assert len(data) == n
            codes.append((data, size, [[c == "1" for c in r] for r in rows]))
            i += 2 + size
            continue
        if f and f[0] == "refused":
            refused.append(int(f[1]))
        elif f and f[0] == "FAIL":
            fails.append(lines[i])
        i += 1
    return codes, refused, fails


# Nayuki's getPenaltyScore, as qr.c ports it
def penalty(m):
    size = len(m)
    r = 0

    def add(h, run):
        if h[0] == 0:
            run += size
        h.insert(0, run)
        h.pop()

    def count(h):
        n = h[1]
        core = n > 0 and h[2] == n and h[3] == n * 3 and h[4] == n and h[5] == n
        return ((core and h[0] >= n * 4 and h[6] >= n) + (core and h[6] >= n * 4 and h[0] >= n))

    def line(cells):
        nonlocal r
        color, run, h = False, 0, [0] * 7
        for c in cells:
            if c == color:
                run += 1
                if run == 5:
                    r += 3
                elif run > 5:
                    r += 1
            else:
                add(h, run)
                if not color:
                    r += count(h) * 40
                color, run = c, 1
        if color:
            add(h, run)
            run = 0
        add(h, run + size)
        r += count(h) * 40

    for y in range(size):
        line(m[y])
    for x in range(size):
        line([m[y][x] for y in range(size)])
    for y in range(size - 1):
        for x in range(size - 1):
            c = m[y][x]
            if c == m[y][x + 1] == m[y + 1][x] == m[y + 1][x + 1]:
                r += 3
    dark = sum(map(sum, m))
    total = size * size
    k = (abs(dark * 20 - total * 10) + total - 1) // total - 1
    return r + k * 10


def by_qrcode(qrcode, data):
    """the 8 masked codes and the version qrcode picks"""
    from qrcode.util import QRData, MODE_8BIT_BYTE
    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, border=0)
    q.add_data(QRData(data, mode=MODE_8BIT_BYTE, check_data=False))
    q.make(fit=True)
    version = q.version
    out = []
    for mask in range(8):
        q = qrcode.QRCode(version=version, error_correction=qrcode.constants.ERROR_CORRECT_M,
                          border=0, mask_pattern=mask)
        q.add_data(QRData(data, mode=MODE_8BIT_BYTE, check_data=False))
        q.make(fit=False)
        out.append([list(map(bool, row)) for row in q.modules])
    return version, out


def zbar_read(code, tmp):
    """the code as a PGM, 4 pixels a module and the 4-module quiet zone, read by zbarimg"""
    size, scale = len(code), 4
    side = (size + 8) * scale
    pix = bytearray(b"\xff" * side * side)
    for y in range(size):
        for x in range(size):
            if code[y][x]:
                for dy in range(scale):
                    o = ((y + 4) * scale + dy) * side + (x + 4) * scale
                    pix[o:o + scale] = b"\x00" * scale
    path = os.path.join(tmp, "code.pgm")
    with open(path, "wb") as f:
        f.write(b"P5\n%d %d\n255\n" % (side, side) + bytes(pix))
    p = subprocess.run(["zbarimg", "--raw", "-q", "-Sbinary", path], capture_output=True)
    out = p.stdout
    if out.endswith(b"\n"):
        out = out[:-1]
    return p.returncode, out


def main():
    codes, refused, fails = parse(sys.argv[1])
    bad = 0

    def check(ok, what):
        nonlocal bad
        if not ok:
            bad += 1
            if bad <= 20:
                print("FAIL", what)

    for f in fails:
        check(False, f)
    check(len(codes) >= 214, "%d codes, every length 0 to 213 expected" % len(codes))
    check(sorted(refused) == [-1, 214, 277], "refused: %s" % refused)
    lens = {len(d) for d, _, _ in codes}
    check(lens >= set(range(214)), "a length missing")

    # the smallest version, and the edges of each
    for data, size, m in codes:
        n = len(data)
        v = (size - 17) // 4
        check(len(m) == size and all(len(r) == size for r in m), "%d bytes: not %d x %d" % (n, size, size))
        check(n <= CAP[v - 1] and (v == 1 or n > CAP[v - 2]), "%d bytes: version %d" % (n, v))
    edges = sorted(set(CAP) | {c + 1 for c in CAP[:-1]} | {0, 1})
    check(lens >= set(edges), "an edge missing")
    if not bad:
        print("ok   %d codes, lengths 0 to 213 (each version's edges %s), the version the smallest; %s refused"
              % (len(codes), ",".join(map(str, edges)), ", ".join(map(str, sorted(refused)))))

    oracles = 0
    try:
        import qrcode
    except ImportError:
        qrcode = None
        print("skip qrcode isn't installed (pip install qrcode)")
    if qrcode:
        oracles += 1
        before = bad
        same_auto, broke = 0, []
        for data, size, m in codes:
            try:
                version, masked = by_qrcode(qrcode, data)
            except ValueError:
                # qrcode's Reed-Solomon divides by a block's leading zero
                # (glog(0)): all zero bytes; qrcodegen and zbarimg check it
                broke.append(len(data))
                continue
            check(version == (size - 17) // 4, "%d bytes: qrcode picks version %d" % (len(data), version))
            scores = [penalty(c) for c in masked]
            want = scores.index(min(scores))
            check(m == masked[want], "%d bytes: not qrcode's code with mask %d (penalties %s)"
                  % (len(data), want, scores))
            q = qrcode.QRCode(version=version, error_correction=qrcode.constants.ERROR_CORRECT_M, border=0)
            from qrcode.util import QRData, MODE_8BIT_BYTE
            q.add_data(QRData(data, mode=MODE_8BIT_BYTE, check_data=False))
            q.make(fit=False)
            same_auto += [list(map(bool, r)) for r in q.modules] == m
        check(len(broke) <= 1, "qrcode couldn't make %d codes" % len(broke))
        if bad == before:
            print("ok   python's qrcode: %d codes the same, module for module, with the mask Nayuki's penalty picks "
              "(qrcode's own penalty picks the same mask in %d)%s" % (len(codes) - len(broke), same_auto,
              "; %d all-zero bytes qrcode can't make" % broke[0] if broke else ""))

    try:
        import qrcodegen
    except ImportError:
        qrcodegen = None
        print("skip qrcodegen (Nayuki's python version) isn't installed (pip install qrcodegen)")
    if qrcodegen:
        oracles += 1
        before = bad
        Q = qrcodegen.QrCode
        for data, size, m in codes:
            q = Q.encode_segments([qrcodegen.QrSegment.make_bytes(data)], Q.Ecc.MEDIUM, 1, 10, -1, False)
            want = [[q.get_module(x, y) for x in range(q.get_size())] for y in range(q.get_size())]
            check(m == want, "%d bytes: not Nayuki's qrcodegen's code" % len(data))
        if bad == before:
            print("ok   Nayuki's qrcodegen: every code the same, mask and all")

    if shutil.which("zbarimg"):
        oracles += 1
        n, before = 0, bad
        with tempfile.TemporaryDirectory() as tmp:
            for i, (data, size, m) in enumerate(codes):
                if i % 7 and i < len(codes) - 12:
                    continue
                rc, got = zbar_read(m, tmp)
                check(rc == 0 and got == data, "%d bytes: zbarimg read %r" % (len(data), got[:40]))
                n += 1
        if bad == before:
            print("ok   zbarimg read back %d codes, the same bytes" % n)
    else:
        print("skip zbarimg isn't installed (zbar-tools)")

    check(oracles > 0 and (qrcode or qrcodegen), "no oracle: install qrcode or qrcodegen")
    if bad:
        print("FAIL %d" % bad)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
