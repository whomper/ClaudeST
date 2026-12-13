#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""run.py WORK PRG [--copy FILE ...] [--depth 32] [--size 800x600] [--display :94]
          [--wait S] [--steps "..."] [--cnf LINE ...] [--expect TEXT ...]
          [--expect-in FILE TEXT ...]

The regression gate's row 5 (decided 8 Dec 2026, in place of MiNT + XaAES on
Hatari's TT): an Atari GEM program on a graphics card's screen, deeper than
any Atari's own, under FreeMiNT 1.17.0 and XaAES, in ARAnyM (68040, EmuTOS
1.4, fVDI's ARAnyM driver), as on a CT60's Radeon, a FireBee or a Vampire.
Hatari has no such screen. The default is 32 bits a pixel at 800 x 600; 24
and 16 are there for a rig that wants them (fVDI's driver has no 15).

WORK is made afresh: WORK/c holds C:'s files (FreeMiNT and XaAES from
common/tests/xaaes/fetch.py's archive, fVDI's snapshot, PRG and the --copy
files in the root), XAAES.CNF ends with "run c:\\PRG" so the program starts
by itself, and WORK/disk.img is that folder as an IDE disk (FAT16, its
words' bytes turned as ARAnyM keeps them). FreeMiNT is ARAnyM's bootstrap,
fVDI is started by MINT.CNF before XaAES. Afterwards the disk is read back
into WORK/out, with what the program wrote; the run fails on a CRASH.LOG
there or a "BUS ERROR"/"exception" from the kernel.

ARAnyM runs in a window on an Xvfb display; its output (NatFeats lines and
MiNT's messages) is WORK/aranym.log. Every step acts on that window through
xdotool, coordinates the Atari screen's (the window is the screen, 1:1):
  wait S            seconds
  shot              a picture of the screen (WORK/shots/NNNN.png)
  move X Y          the mouse
  click X Y, rclick X Y, dclick X Y
  drag X1 Y1 X2 Y2  press at X1 Y1, move to X2 Y2, let go
  key NAME          a key by its X name (Return, Escape, Tab, Delete, Help, F10...) or a character
  ctrl c            Control with a letter (a capital adds Shift)
  until TEXT [S]    wait (default 120 s) for TEXT in aranym.log; the run fails when it doesn't come
--wait S    without --steps: run S seconds (default 60); with --steps: S seconds before the first step
--cnf       a line of its own in XAAES.CNF before the run line
--expect    a line the run must have logged in aranym.log by its end (the program's own
            "quit" line, say): MiNT shows a program's bus error in an XaAES alert, which
            reaches no log, so without it such a run reads as passed (EPDF, 8 Dec 2026)
--expect-in FILE TEXT  the same in a file the program wrote, read back from the disk
            (WORK/out/FILE, its name's case as the disk has it): a program that logs
            its quit to its own log (EUpdate's EUPDATE.LOG with LOG=1)

--inet      MiNTnet on a network card: a tap on this computer (HOST_IP, made and taken away by the run,
            after a failure too), ARAnyM's [ETH0] bridged to it, FreeMiNT's inet4.xdd and nfeth.xif in
            the mint folder, and SETIF.PRG (setif/, its address ATARI_IP; the archive has no ifconfig)
            run from MINT.CNF. A test's far end listens on HOST_IP; no route is set. Needs root (ip tuntap)

describe() names the configuration for a gate report. Needs aranym (apt install aranym), Xvfb, xdotool,
ImageMagick's import and mtools; FreeMiNT's archive is fetch.py's, fVDI's files are in fvdi/.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(COMMON, "tools"))
sys.path.insert(0, os.path.join(COMMON, "tests", "xaaes"))
import machines  # noqa: E402
import fetch as mintfetch  # noqa: E402

# fVDI 0.96a-35a-020 (tho-otto.de's snapshot, zip SHA-256 fa22a1ab...def1e), its two files kept here as the
# zip has them (fvdi/README.txt): the snapshot's host resets this build machine's proxy
FVDI = {"fvdi.prg": "eef7d35cfd3c05ce7e1aaff4af386b683bd4d19b80101d0b6533bb4fc1c19395",
        "aranym.sys": "01a7dad00912b675c58fc2778f18a5d86d6e35b4949154b8224516d311930b6d"}


# --inet's link: private addresses of its own (a tap per run, its name the run's)
HOST_IP, ATARI_IP, NETMASK = "192.168.78.1", "192.168.78.20", "255.255.255.0"


def setif():
    """setif/build/SETIF.PRG, made when it isn't there"""
    d = os.path.join(HERE, "setif")
    prg = os.path.join(d, "build", "SETIF.PRG")
    if not os.path.exists(prg):
        subprocess.run(["make", "-s", "-C", d], check=True)
    return prg


def tap_up(name):
    subprocess.run(["ip", "tuntap", "add", "dev", name, "mode", "tap"], check=True)
    subprocess.run(["ip", "addr", "add", "%s/24" % HOST_IP, "dev", name], check=True)
    subprocess.run(["ip", "link", "set", name, "up"], check=True)


def tap_down(name):
    subprocess.run(["ip", "tuntap", "del", "dev", name, "mode", "tap"], check=False,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def describe(depth=32, size="800x600"):
    return ("ARAnyM (68040), EmuTOS 1.4, FreeMiNT 1.17.0 + XaAES, fVDI at %sx%d (row 5: a %d-bit screen)"
            % (size, depth, depth))


def fvdi(name):
    path = os.path.join(HERE, "fvdi", name)
    data = open(path, "rb").read()
    if hashlib.sha256(data).hexdigest() != FVDI[name]:
        sys.exit("aranym/run.py: %s is not fVDI's file" % path)
    return data


def tree(root, prg, copies, depth, size, cnf, inet=False):
    """C:'s files in root; the archive (for the kernel)"""
    shutil.rmtree(root, ignore_errors=True)
    z = zipfile.ZipFile(mintfetch.get_zip(None))
    for name in z.namelist():		# (as fetch.py takes XaAES: the 68030's module as XAAES.KM)
        base = os.path.basename(name)
        if not name.startswith(mintfetch.XA) or name.endswith("/") or \
           (base.endswith(".km") and base != "xaaes030.km") or base in ("xaaes_de.rsc", "xa_he_de.txt"):
            continue
        out = os.path.join(root, name if base != "xaaes030.km" else mintfetch.XA + "xaaes.km")
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "wb") as f:
            f.write(z.read(name))
    src = os.path.join(COMMON, "tests", "xaaes", "cnf")
    mdir = os.path.join(root, "mint", "1-17-0")
    shutil.copy(os.path.join(src, "mint.ini"), os.path.join(mdir, "mint.ini"))
    with open(os.path.join(src, "mint.cnf")) as f:
        mint = f.read()
    if inet:
        for src_name in ("driver/xdd/inet4.xdd", "driver/xif/nfeth.xif"):
            with open(os.path.join(mdir, os.path.basename(src_name)), "wb") as f:
                f.write(z.read(src_name))
        shutil.copy(setif(), os.path.join(root, "setif.prg"))
    with open(os.path.join(mdir, "mint.cnf"), "w") as f:
        f.write(("exec u:\\c\\setif.prg eth0 %s %s\n" % (ATARI_IP, NETMASK) if inet else "") +
                "exec u:\\c\\fvdi.prg\n" + mint)		# (the VDI before the AES)
    xcnf = os.path.join(root, mintfetch.XA, "xaaes.cnf")
    shutil.copy(os.path.join(src, "xaaes.cnf"), xcnf)
    with open(xcnf, "a") as f:
        for line in cnf:
            f.write(line + "\n")
        if prg:
            f.write("run c:\\%s\n" % os.path.basename(prg).lower())
    os.makedirs(os.path.join(root, "clipbrd"), exist_ok=True)
    os.makedirs(os.path.join(root, "gemsys"), exist_ok=True)
    with open(os.path.join(root, "fvdi.prg"), "wb") as f:
        f.write(fvdi("fvdi.prg"))
    with open(os.path.join(root, "gemsys", "aranym.sys"), "wb") as f:
        f.write(fvdi("aranym.sys"))
    with open(os.path.join(root, "fvdi.sys"), "w", newline="") as f:
        f.write("PATH = C:\\GEMSYS\r\nbooted\r\n01r aranym.sys mode %sx%d@60\r\n" % (size, depth))
    for p in ([prg] if prg else []) + list(copies):
        dst = os.path.join(root, os.path.basename(p).lower())
        if os.path.isdir(p):
            shutil.copytree(p, dst)
        else:
            shutil.copy(p, dst)
    return z


def swap(path):
    b = bytearray(open(path, "rb").read())
    b[0::2], b[1::2] = b[1::2], b[0::2]
    open(path, "wb").write(b)


def disk(root, img, mb=48):
    """an IDE disk of one FAT16 partition (MBR) with root's files"""
    size = mb * 2048
    mbr = bytearray(512)
    mbr[446:462] = bytes([0, 0, 0, 0, 6, 0, 0, 0]) + (2048).to_bytes(4, "little") + (size - 2048).to_bytes(4, "little")
    mbr[510:512] = b"\x55\xaa"
    with open(img, "wb") as f:
        f.write(mbr)
        f.truncate(size * 512)
    part = img + "@@1M"
    subprocess.run(["mformat", "-i", part, "-v", "AERA", "::"], check=True)
    subprocess.run(["mcopy", "-s", "-i", part] + [os.path.join(root, n) for n in os.listdir(root)] + ["::"],
                   check=True)
    swap(img)
    return mb


def read_back(img, out):
    plain = img + ".plain"
    shutil.copy(img, plain)
    swap(plain)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    # (MiNT leaves the FAT's clean bit off, and mtools then reads nothing without MTOOLS_SKIP_CHECK)
    subprocess.run(["mcopy", "-s", "-n", "-i", plain + "@@1M", "::*", out], check=False,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=dict(os.environ, MTOOLS_SKIP_CHECK="1"))
    os.remove(plain)


def config(path, kernel, img, mb, tap=None):
    cyl = mb * 2048 // (16 * 63)
    with open(path, "w") as f:
        if tap:
            # (bridge: ARAnyM opens the tap made here as it is; ptp would set it up through aratapif)
            f.write("[ETH0]\nType = bridge\nTunnel = %s\nHostIP = %s\nAtariIP = %s\nNetmask = %s\n"
                    % (tap, HOST_IP, ATARI_IP, NETMASK))
        f.write("[GLOBAL]\nFastRAM = 64\nBootstrap = %s\nBootstrapArgs = MEM_PROT=NO\nEmuTOS = %s\n"
                "BootDrive = C\n[STARTUP]\nGrabMouse = No\nDebugger = No\n[VIDEO]\nFullScreen = No\n"
                "BootColorDepth = 8\n[IDE0]\nPresent = Yes\nIsCDROM = No\nByteSwap = No\nReadOnly = No\n"
                "Path = %s\nCylinders = %d\nHeads = 16\nSectorsPerTrack = 63\nModelName = Disk\n"
                % (kernel, machines.emutos(), img, cyl))


class Run:
    def __init__(self, work, display):
        self.work, self.display = work, display
        self.env = dict(os.environ, DISPLAY=display, SDL_AUDIODRIVER="dummy")
        self.log = os.path.join(work, "aranym.log")
        self.shots = os.path.join(work, "shots")
        os.makedirs(self.shots, exist_ok=True)
        self.nshot = 0
        self.win = None

    def text(self):
        return open(self.log, errors="replace").read()

    def x(self, *args):
        try:
            subprocess.run(["xdotool"] + [str(a) for a in args], env=self.env, check=False, timeout=20)
        except subprocess.TimeoutExpired:
            pass

    def window(self, timeout=60):
        """ARAnyM's window, looked for again each time: SDL makes it anew when the screen's mode changes
        (fVDI's), and an id kept from the start names a window that is gone"""
        t0, self.win = time.time(), None
        while time.time() - t0 < timeout and not self.win:
            try:
                w = subprocess.run(["xdotool", "search", "--name", "ARAnyM"], env=self.env, capture_output=True,
                                   text=True, timeout=20).stdout.split()
            except subprocess.TimeoutExpired:
                w = []
            self.win = w[-1] if w else None
            if not self.win:
                time.sleep(1)
        return self.win

    def shot(self):
        self.nshot += 1
        path = os.path.join(self.shots, "%04d.png" % self.nshot)
        self.window()
        try:
            subprocess.run(["import", "-window", self.win, path], env=self.env, check=False, timeout=30)
        except subprocess.TimeoutExpired:
            pass
        return path

    def at(self, x, y):
        """the pointer to (x, y): ARAnyM takes the host's pointer as moves, and the first move into its
        window is lost, so it is moved a pixel off first and then to the place (a click with the pointer
        left where it was opened nothing: EBackup, 8 Dec 2026)"""
        self.window()
        self.x("mousemove", "--window", self.win, int(x) + 1, int(y) + 1)
        time.sleep(0.1)
        self.x("mousemove", "--window", self.win, x, y)

    def step(self, s):
        w = s.split()
        if not w:
            return None
        op = w[0]
        if op == "wait":
            time.sleep(float(w[1]))
        elif op == "shot":
            print("shot %s" % self.shot())
        elif op == "move":
            self.at(w[1], w[2])
        elif op in ("click", "rclick", "dclick"):
            self.at(w[1], w[2])
            time.sleep(0.2)
            b = "3" if op == "rclick" else "1"
            for i in range(2 if op == "dclick" else 1):
                self.x("mousedown", b)	# held long enough for the AES to see it pressed
                time.sleep(0.08)
                self.x("mouseup", b)
                time.sleep(0.12)
        elif op == "drag":
            self.at(w[1], w[2])
            time.sleep(0.2)
            self.x("mousedown", "1")
            time.sleep(0.3)
            self.at(w[3], w[4])
            time.sleep(0.3)
            self.x("mouseup", "1")
        elif op == "key":
            self.window()
            self.x("windowfocus", self.win)
            self.x("key", w[1] if len(w[1]) > 1 else w[1])
        elif op == "ctrl":
            self.window()
            self.x("windowfocus", self.win)
            c = w[1]
            self.x("key", ("ctrl+shift+" + c.lower()) if c.isupper() else "ctrl+" + c)
        elif op == "until":
            limit, words = 120.0, w[1:]
            if len(words) > 1 and words[-1].replace(".", "", 1).isdigit():
                limit, words = float(words[-1]), words[:-1]
            want = " ".join(words)
            t0 = time.time()
            while time.time() - t0 < limit:
                if want in self.text():
                    return None
                time.sleep(1)
            return "%r did not come in %d s" % (want, limit)
        else:
            return "unknown step %r" % s
        return None


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("work")
    ap.add_argument("prg")
    ap.add_argument("--copy", nargs="*", default=[])
    ap.add_argument("--depth", type=int, default=32, choices=(16, 24, 32))
    ap.add_argument("--size", default="800x600")
    ap.add_argument("--display", default=":94")
    ap.add_argument("--wait", type=float)
    ap.add_argument("--steps")
    ap.add_argument("--cnf", action="append", default=[])
    ap.add_argument("--expect", action="append", default=[])
    ap.add_argument("--expect-in", nargs=2, action="append", default=[], metavar=("FILE", "TEXT"))
    ap.add_argument("--inet", action="store_true", help="MiNTnet on a network card, a tap here (HOST_IP)")
    a = ap.parse_args(argv)
    tap = None
    if a.inet:
        tap = "aera%d" % (os.getpid() % 100000)
        tap_up(tap)
        # (stopped by a signal, the run still ends through its finallys: ARAnyM stopped, the tap taken away)
        import signal
        signal.signal(signal.SIGTERM, lambda *x: sys.exit("aranym/run.py: stopped"))
        signal.signal(signal.SIGHUP, lambda *x: sys.exit("aranym/run.py: stopped"))
    try:
        return run(a, tap)
    finally:
        if tap:
            tap_down(tap)


def run(a, tap):
    for tool in ("aranym", "mformat", "mcopy", "import", "xdotool", "Xvfb"):
        if shutil.which(tool) is None:
            sys.exit("aranym/run.py: %s is needed (aranym: apt install aranym)" % tool)
    work = os.path.abspath(a.work)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    root = os.path.join(work, "c")
    z = tree(root, a.prg, a.copy, a.depth, a.size, a.cnf, inet=bool(tap))
    kernel = os.path.join(work, "mintara.prg")
    with open(kernel, "wb") as f:
        f.write(z.read("auto/mintara.prg"))
    img = os.path.join(work, "disk.img")
    mb = disk(root, img)
    cfg = os.path.join(work, "config")
    config(cfg, kernel, img, mb, tap)
    print(describe(a.depth, a.size), flush=True)
    w, h = (int(v) for v in a.size.split("x"))
    xvfb = machines.xvfb(a.display, "%dx%dx24" % (max(1024, w + 64), max(768, h + 64)))
    r = Run(work, a.display)
    fails = []
    with open(r.log, "w") as lf:
        p = subprocess.Popen(["aranym", "-c", cfg, "-N"], env=r.env, stdout=lf, stderr=subprocess.STDOUT)
    try:
        if not r.window():
            fails.append("no ARAnyM window")
        elif a.steps:
            time.sleep(a.wait or 0)
            for s in a.steps.split(";"):
                err = r.step(s.strip())
                if err:
                    fails.append(err)
                    break
                if p.poll() is not None:
                    fails.append("ARAnyM ended at step %r" % s.strip())
                    break
        else:
            time.sleep(a.wait or 60)
        time.sleep(3)		# (MiNT's cache written out; ARAnyM then stopped with SIGTERM, below)
    finally:
        # SIGTERM first: ARAnyM closes its disk image and writes what it holds; a kill lost the last
        # directory change (a rename's: pf_save's NAME.INF stayed NAME.IN$, EBackup, 8 Dec 2026)
        p.terminate()
        try:
            p.wait(timeout=15)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
        machines.xvfb_stop(xvfb)
    read_back(img, os.path.join(work, "out"))
    text = r.text()
    for bad in ("BUS ERROR", "ADDRESS ERROR", "ILLEGAL INSTRUCTION", "PRIVILEGE VIOLATION"):
        if bad in text.upper():
            fails.append("the log says %s (%s)" % (bad.lower(), r.log))
    for want in a.expect:
        if want not in text:
            fails.append("the log never says %r (%s): the program didn't end as it should" % (want, r.log))
    out = os.path.join(work, "out")
    for name, want in a.expect_in:
        found = [os.path.join(d, n) for d, _, ns in os.walk(out) for n in ns
                 if os.path.relpath(os.path.join(d, n), out).lower() == name.replace("\\", "/").lower()]
        if not found:
            fails.append("%s wasn't written (WORK/out): the program didn't end as it should" % name)
        elif want not in open(found[0], errors="replace").read():
            fails.append("%s never says %r: the program didn't end as it should" % (found[0], want))
    crash = [os.path.join(d, n) for d, _, ns in os.walk(os.path.join(work, "out")) for n in ns
             if n.lower() == "crash.log"]
    if crash:
        fails.append("CRASH.LOG: %s" % crash[0])
    if not os.listdir(os.path.join(work, "out")):
        fails.append("the disk read back nothing (mtools): no CRASH.LOG check was made")
    for f in fails:
        print("FAIL " + f)
    print("aranym/run.py: %s" % ("%d failed" % len(fails) if fails else "passed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
