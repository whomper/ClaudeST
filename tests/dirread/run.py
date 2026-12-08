#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""atari/dirread.c's dir_read, on the drives the family meets: build/DIRTEST.PRG (make) lists the folders
C:\\DIRTEST.TXT names with flags 0, DR_VISIBLE and DR_NOLINKS, and says each entry on the console.

  tos MACHINE...  TOS's own GEMDOS (machines.py: ST is TOS 1.04, Falcon-4 4.04, TT 3.06, STE 1.62; FireBee
                  EmuTOS) on a real FAT floppy in A: (mtools): a file, a hidden one, a system one, a read-only
                  one, a folder with a file, a volume label. Flags 0: every one but the label; DR_VISIBLE: not the
                  hidden or system one (Fsfirst's 0x10 gives them on
                  TOS 1.04 and 4.04); the attributes as TOS keeps them; a folder that isn't there < 0.
  ext2            FreeMiNT 1.17 with XaAES (common/tests/xaaes, make base there once), D: an ext2 drive
                  (run.py --ext2): long names, case kept, a name beginning with a dot (left out with
                  DR_VISIBLE), a folder with a long name.
  vfat            the same on a FAT16 drive with VFAT entries (run.py --vfat, VFAT=D): long names where
                  Fsfirst gives the 8.3 ones alone.

    run.py WORK [tos ST Falcon-4 ...] [ext2] [vfat]      (default: tos ST Falcon-4, ext2, vfat)

What it can't show: a symbolic link (ext2img.py stages the folder with copies, so DR_NOLINKS answers as 0
here), a FireBee's own FireTOS.
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import machines  # noqa: E402

XAAES = os.path.join(HERE, "..", "xaaes")
PRG = os.path.join(HERE, "build", "DIRTEST.PRG")
failed = 0


def check(ok, what):
    global failed
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    failed += not ok


def parse(log):
    """{(flags, folder): {name: (size, attr)}}, {(flags, folder): result}"""
    got, res = {}, {}
    for l in log.splitlines():
        if l.startswith("DR f="):
            f, rest = l[5:].split(" ", 1)
            folder, name, size, attr = rest.rsplit("|", 3)
            got.setdefault((int(f), folder), {})[name] = (int(size), int(attr, 16))
        elif l.startswith("DR end f="):
            parts = l.split()
            f = int(parts[2][2:])
            folder = " ".join(parts[3:-2])
            res[(f, folder)] = int(parts[-2][2:])
    return got, res


def run_tos(work, spec):
    w = os.path.join(work, "tos-" + spec.replace(":", "-"))
    shutil.rmtree(w, ignore_errors=True)
    hd = os.path.join(w, "hd")
    os.makedirs(hd)
    shutil.copy(PRG, os.path.join(hd, "DIRTEST.PRG"))
    with open(os.path.join(hd, "DIRTEST.TXT"), "w", newline="\r\n") as f:
        f.write("A:\\\nA:\\FOLDER\\\nA:\\NOPE\n")
    img = os.path.join(w, "a.st")
    src = os.path.join(w, "src")
    os.makedirs(os.path.join(src, "FOLDER"))
    for n, data in (("A.TXT", b"aaaa"), ("HIDDEN.TXT", b"hh"), ("SYSTEM.TXT", b"sss"), ("RO.TXT", b"r"),
                    (os.path.join("FOLDER", "B.TXT"), b"bbbbb")):
        with open(os.path.join(src, n), "wb") as f:
            f.write(data)
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    subprocess.run(["mformat", "-C", "-i", img, "-f", "720", "-v", "AERA", "::"], check=True, capture_output=True, env=env)
    subprocess.run(["mcopy", "-s", "-i", img] + [os.path.join(src, n) for n in sorted(os.listdir(src))] + ["::"],
                   check=True, capture_output=True, env=env)
    for n, a in (("HIDDEN.TXT", "+h"), ("SYSTEM.TXT", "+s"), ("RO.TXT", "+r")):
        subprocess.run(["mattrib", "-i", img, a, "::/" + n], check=True, capture_output=True, env=env)
    m = machines.Machine(spec, hd)
    args = ["hatari", "--fast-boot", "yes", "--natfeats", "yes", "--log-level", "warn"] + m.args() + \
           ["--auto", "C:\\DIRTEST.PRG"]
    if "--monitor" in args:	# with a floppy in A: a Falcon would start in ST low
        args[args.index("--monitor") + 1] = "mono"
    args += ["--disk-a", img]
    logp = os.path.join(w, "hatari.log")
    p = subprocess.Popen(args, env=m.env(), stdout=open(logp, "w"), stderr=subprocess.STDOUT)
    for _ in range(300):
        time.sleep(0.5)
        if "DR done" in open(logp, errors="replace").read():
            break
    p.kill()
    p.wait()
    log = open(logp, errors="replace").read()
    what = m.describe()
    got, res = parse(log)
    root0, root1 = got.get((0, "A:\\"), {}), got.get((1, "A:\\"), {})
    check("DR done" in log, "%s: DIRTEST.PRG ran" % what)
    check(sorted(root0) == ["A.TXT", "FOLDER", "HIDDEN.TXT", "RO.TXT", "SYSTEM.TXT"],
          "%s: flags 0, every entry but the volume label: %s" % (what, sorted(root0)))
    # TOS 1.04 and 4.04 give hidden and system files with Fsfirst's 0x10 (measured 8 Dec 2026): DR_VISIBLE
    # leaves them out itself, as MiNT does (decided 8 Dec 2026)
    check(sorted(root1) == ["A.TXT", "FOLDER", "RO.TXT"],
          "%s: DR_VISIBLE leaves out the hidden and system files: %s" % (what, sorted(root1)))
    check(root0.get("HIDDEN.TXT", (0, 0))[1] & 0x02 and root0.get("SYSTEM.TXT", (0, 0))[1] & 0x04 and
          root0.get("RO.TXT", (0, 0))[1] & 0x01 and root0.get("FOLDER", (0, 0))[1] & 0x10 and
          root0.get("A.TXT") == (4, root0.get("A.TXT", (0, 0))[1]),
          "%s: the attributes and sizes as TOS keeps them: %s" % (what, root0))
    check(got.get((0, "A:\\FOLDER\\"), {}).get("B.TXT", (0,))[0] == 5 and res.get((0, "A:\\FOLDER\\")) == 0,
          "%s: a folder, with its backslash: B.TXT, 5 bytes" % what)
    check(res.get((0, "A:\\NOPE"), 0) < 0, "%s: a folder that isn't there: %s" % (what, res.get((0, "A:\\NOPE"))))


def tree(src, dot=True):
    os.makedirs(os.path.join(src, "Long folder name"))
    files = {"A long file name.mp3": b"x" * 1234, "UPPER.TXT": b"u", "MixedCase.Txt": b"mm",
             os.path.join("Long folder name", "inside of it.txt"): b"iii"}
    if dot:
        files[".hidden"] = b"h"
    for n, d in files.items():
        with open(os.path.join(src, n), "wb") as f:
            f.write(d)


def run_mint(work, kind):
    w = os.path.join(work, kind)
    shutil.rmtree(w, ignore_errors=True)
    src = os.path.join(w, "src")
    os.makedirs(src)
    tree(src)
    lst = os.path.join(w, "DIRTEST.TXT")
    with open(lst, "w", newline="\r\n") as f:
        f.write("D:\\\nD:\\Long folder name\n")
    cmd = [sys.executable, os.path.join(XAAES, "run.py"), os.path.join(w, "x"), machines.emutos(), PRG,
           "--copy", lst, "--" + kind, src, "--steps", "until DR done 120", "--wait", "20"]
    r = subprocess.run(cmd, cwd=XAAES, capture_output=True, text=True)
    logp = os.path.join(w, "x", "hatari.log")
    log = open(logp, errors="replace").read() if os.path.exists(logp) else ""
    got, res = parse(log)
    what = "FreeMiNT 1.17 + XaAES, %s drive D:" % kind
    root0, root1 = got.get((0, "D:\\"), {}), got.get((1, "D:\\"), {})
    names = ["A long file name.mp3", "Long folder name", "MixedCase.Txt", "UPPER.TXT"]
    if kind == "ext2":		# (mke2fs makes it)
        names.append("lost+found")
    if kind == "vfat":		# (VFATLCASE: a short name all in capitals comes in lower case in MiNT's domain)
        names = [n if n != "UPPER.TXT" else ("UPPER.TXT" if "UPPER.TXT" in root0 else "upper.txt") for n in names]
    check("DR done" in log, "%s: DIRTEST.PRG ran (run.py: %d)" % (what, r.returncode))
    check(sorted(root0) == sorted(names + [".hidden"]), "%s: flags 0, the long names as they are: %s" % (what, sorted(root0)))
    check(sorted(root1) == sorted(names), "%s: DR_VISIBLE leaves out the dot name: %s" % (what, sorted(root1)))
    check(root0.get("A long file name.mp3", (0,))[0] == 1234 and root0.get("Long folder name", (0, 0))[1] & 0x10,
          "%s: a size, a folder's attribute" % what)
    inside = got.get((0, "D:\\Long folder name"), {})
    check(list(inside) == ["inside of it.txt"] and res.get((0, "D:\\Long folder name")) == 0,
          "%s: a folder with a long name, without its backslash: %s" % (what, list(inside)))
    if not log:
        print(r.stdout[-2000:], r.stderr[-2000:])


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    work = os.path.abspath(sys.argv[1])
    os.makedirs(work, exist_ok=True)
    rest = sys.argv[2:] or ["tos", "ST", "Falcon-4", "ext2", "vfat"]
    specs, kinds, mode = [], [], None
    for a in rest:
        if a in ("tos", "ext2", "vfat"):
            mode = a
            if a != "tos":
                kinds.append(a)
        elif mode == "tos":
            specs.append(a)
    for s in specs:
        run_tos(work, s)
    for k in kinds:
        run_mint(work, k)
    print("all passed" if not failed else "%d failed" % failed)
    sys.exit(1 if failed else 0)


main()
