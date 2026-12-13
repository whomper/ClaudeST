#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""All the AERA accessories at once (decided 19 Oct 2026): ECal, EContact,
EHypView and EMail's EMail check (EMAILCHK.ACC), their latest releases
(getrelease.py), loaded together on a Falcon with TT RAM, as on the reference configuration.
Not on a 4 MB machine, ST or Falcon-4 (decided 4 Nov 2026: the accessories are not run there; the
4 MB machines stay targets for the programs, each on its own): the script says so and stops.

    common/tests/family/acc_all.py WORK [MACHINE] [--nvdi [--font]] [--display :N] [--use FILE]...
                                   [--accs ECal,EContact] [--prg EMail] [--again] [--help-key]

MACHINE is Falcon (the DFB1: 14 MB + TT RAM, TOS 4.04, ECAL.ACC and ECONTACT.ACC),
Falcon by default, or another machine with more than 4 MB (TT); ST-2 (2 MB, TOS 1.04) is the ST:
there each accessory has a run of its own (WORK/NAME). Not on ST-1: no family accessory runs on a
1 MB ST (decided 26 Nov 2026; each shows common's acc_small_alert from its Desk entry and takes no
memory, which the app's own rig checks there). --nvdi boots
with the NVDI copy (machines.py, m.nvdi()); --font gives EHypView one of
NVDI's Bitstream fonts (FONT=Courier 10 Pitch, 10 pt), loaded at its boot. --use FILE puts a
candidate's accessory (ECAL.ACC, say) or --prg's program (EMAIL.PRG) in place of the release's
of that name, for the hub's run before the release; the report names it. --accs names the accessories (all four by default);
--prg APP starts that program's latest release (EMAIL.PRG; APP:FILE[:MORE...] for another
edition and the files it needs, as EWeb:EWEBST.PRG:EWEB.FNT on an ST) first, as on the reference configuration: the accessories
are then opened from its own Desk menu, and at the end the program is quit (^Q) and must give
the desktop back (--help-key: before that, the Help key in the program, its guide in EHypView's
accessory shot and checked, then closed); the program's own accessory (EHYPVIEW.ACC with --prg EHypView) is left
out, since it hands over to the program. The Atari boots to the desktop,
each accessory is opened from the Desk menu in turn, the three windows
left open over each other, then each opened again; the Desk menu and every
step are screenshots in WORK/shots. Checks: the desktop came, the Desk
menu lists three accessories, each opening changed the screen (its
window drew), Hatari still runs at the end, and no CRASH.LOG anywhere.
Each accessory's own log (LOG=1 is the apps' default where they have
one) is copied next to the shots. --again boots the same WORK/hd once
more, with the same arguments: the accessories' INFs as the first boot
left them, so each takes what it measured (MEMKB), as on the reference machine
from the second boot on, not a first boot's share. Run by the hub on real TOS images;
on EmuTOS it runs too (AERA_TOS=emutos).
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, "..", "..", "tools")
sys.path.insert(0, TOOLS)
import machines  # noqa: E402
import hubonly  # noqa: E402

hubonly.require("acc_all.py")

args = [a for a in sys.argv[1:]]
nvdi = "--nvdi" in args
again = "--again" in args
helpkey = "--help-key" in args
font = "--font" in args
display = ":90"
if "--display" in args:
    display = args[args.index("--display") + 1]
    args.remove(display)
accs = ["ECal", "EContact", "EHypView", "EMailCheck"]
if "--accs" in args:
    v = args[args.index("--accs") + 1]
    args.remove(v)
    accs = [a.strip() for a in v.split(",") if a.strip()]
prg = None
if "--prg" in args:
    prg = args[args.index("--prg") + 1]
    args.remove(prg)
use = {}
while "--use" in args:
    i = args.index("--use")
    f = os.path.abspath(args.pop(i + 1))
    args.pop(i)
    use[os.path.basename(f).upper()] = f
rest = [a for a in args if not a.startswith("--")]
if not rest:
    sys.exit(__doc__)
work = os.path.abspath(rest[0])
machine = rest[1] if len(rest) > 1 else "Falcon"
if machine.split(":")[0] == "ST-1":
    sys.exit("acc_all: no family accessory runs on a 1 MB ST (decided 26 Nov 2026). "
             "Run the ST's accessory checks on ST-2.")
if machine.split(":")[0] in ("ST", "Falcon-4"):
    sys.exit("acc_all: the accessories are not run on a 4 MB machine (%s): decided 4 Nov 2026. "
             "Run it on Falcon (TT RAM)." % machine)
st = machine.startswith("ST")
if machine.split(":")[0] == "ST-2" and len(accs) > 1:
    # an ST: each accessory in a run of its own (1 MB held a program and one accessory, not four:
    # Hatari "Program too large", 17 Nov 2026), in WORK/NAME, the same arguments otherwise
    import subprocess
    bad = []
    for a in accs:
        argv = [x for x in sys.argv[1:]]
        argv[argv.index(rest[0])] = os.path.join(work, a)
        if "--accs" in argv:
            argv[argv.index("--accs") + 1] = a
        else:
            argv += ["--accs", a]
        print("== ST-2: %s alone" % a, flush=True)
        if subprocess.call([sys.executable, os.path.abspath(__file__)] + argv):
            bad.append(a)
    print("ST-2, one accessory a run: " + ("all passed" if not bad else "failed: " + ", ".join(bad)), flush=True)
    sys.exit(1 if bad else 0)

fails = 0


def check(ok, what):
    global fails
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    fails += not ok


hd, shots, rel = (os.path.join(work, d) for d in ("hd", "shots", "rel"))
if again:
    # the same disk once more: the accessories' INFs as the first boot
    # left them, so each takes what it measured (MEMKB), not a first
    # boot's share (EUpdate's "0 KB free", 27 Oct 2026)
    if not os.path.isdir(hd):
        sys.exit("acc_all --again: no %s from an earlier run" % hd)
    shutil.rmtree(shots, ignore_errors=True)
    os.makedirs(shots)
else:
    shutil.rmtree(work, ignore_errors=True)
    for d in (hd, shots, rel):
        os.makedirs(d)
m = machines.Machine(machine + ("" if ":" in machine or not st else ":mono"), hd)
if nvdi and not m.nvdi():
    sys.exit("acc_all: no NVDI here (machines.py, AERA_NVDI)")
def get(app, names):
    """the release's files that --use doesn't give; True if it has them"""
    need = [n for n in names if n.upper() not in use]
    if not need:
        return True
    return subprocess.run([sys.executable, os.path.join(TOOLS, "getrelease.py"), app, rel] + need,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


# on an ST the ST edition, while a release has one: from TLS.OVL on (the
# guidelines, 7.4) the one ACC runs on every Atari
want = {"ECal": ("ECALST.ACC", "ECAL.ACC"), "EContact": ("ECONTST.ACC", "ECONTACT.ACC"),
        "EHypView": ("EHYPVIEW.ACC", "EHYPVIEW.ACC"), "EMailCheck": ("EMAILCHK.ACC", "EMAILCHK.ACC"),
        "EWeb": ("EWEB.ACC", "EWEB.ACC"), "EBackup": ("EBACKUP.ACC", "EBACKUP.ACC")}
# the release an accessory comes in, where it isn't its own app's name
repo = {"EMailCheck": "EMail"}
# accessories whose Desk entry shows an alert rather than a window: Esc
# closes it again, each round (EMail check's [Check now|About|OK]; EBackup's
# accessory, a dialog [Back up now|Stop|Open EBackup|OK], 9 Dec 2026)
alerts = {"EMailCheck", "EBackup"}
# the program's own accessory is left out: with the program running it
# hands over to it (its twin, the guidelines 2.1) and draws no window of
# its own, and a ^Q too many would quit the program
twin = prg.split(":")[0] if prg else None
if twin in accs:
    accs.remove(twin)
    print("note  %s's accessory left out: it hands over to %s's program in front" % (twin, twin), flush=True)
want = {a: (f[0] if st and f[1] not in use else f[1], f[1]) for a, f in want.items() if a in accs}
for app, (f, one) in list(want.items()):
    if not get(repo.get(app, app), [f]):
        if f == one or not get(repo.get(app, app), [one]):
            sys.exit("acc_all: %s's release has no %s" % (app, f))
        f = one
    want[app] = f
    if not again:
        shutil.copy(use.get(f, os.path.join(rel, f)), os.path.join(hd, f))
# EBackup's accessory with a set already (by hand, to C:\BACKUP): with no set
# its Desk entry gives an alert, not its window ("make one in EBackup")
if "EBackup" in want and not again:
    os.makedirs(os.path.join(hd, "DOCS"), exist_ok=True)
    os.makedirs(os.path.join(hd, "BACKUP"), exist_ok=True)
    with open(os.path.join(hd, "EBACKUP.INF"), "w", newline="") as f:
        f.write("[OPTIONS]\r\n[SET]\r\nNAME=Docs\r\nFOLDER=C:\\DOCS\r\nWHEN=hand\r\nTO=C:\\BACKUP\r\n")
# ECal and EContact as set up already (their folders, named in C:\NAME.INF),
# so that no first-time question holds the Desk menu
for name in ("ECAL", "ECONTACT"):
    if again:
        break
    os.makedirs(os.path.join(hd, name))
    with open(os.path.join(hd, name + ".INF"), "w", newline="") as f:
        f.write("[OPTIONS]\r\nFOLDER=C:\\%s\r\n" % name)
if "EMailCheck" in want and not again:
    # EMail check told where EMail is (C:\EMAIL, --prg EMail's folder), so
    # that its first-time question doesn't hold the Desk menu
    os.makedirs(os.path.join(hd, "EMAIL"), exist_ok=True)
    with open(os.path.join(hd, "EMAILCHK.INF"), "w", newline="") as f:
        f.write("; EMail's folder, where EMAIL.PRG and EMAIL.INF are\r\nFOLDER=C:\\EMAIL\r\n\r\n")
if "EWeb" in want and not again:
    # EWEB.ACC (EWeb 1.28 on; TT RAM only): its files beside it in the root,
    # from the folder the --use candidate or the release came from, and
    # EWEB.INF there with FOLDER= (the guidelines 6.1), a blank page at its
    # opening, so no network is asked for
    src = os.path.dirname(use["EWEB.ACC"]) if "EWEB.ACC" in use else rel
    # (fetched from EWeb's release whatever --use names: a --use TLS.OVL
    # is the program's candidate, for its own folder)
    for f in ("EWEB.FNT", "EWEBJS.OVL", "EWEBTW.OVL", "TLS.OVL"):
        if not os.path.exists(os.path.join(src, f)):
            src_f = os.path.join(rel, "eweb")
            os.makedirs(src_f, exist_ok=True)
            subprocess.run([sys.executable, os.path.join(TOOLS, "getrelease.py"), "EWeb", src_f, f],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            src_f = src
        if os.path.exists(os.path.join(src_f, f)):
            shutil.copy(os.path.join(src_f, f), os.path.join(hd, f.lower()))
    with open(os.path.join(hd, "eweb.inf"), "w", newline="") as f:
        f.write("HOME=about:blank\r\nFOLDER=C:\\\r\n")
if font and not again:
    with open(os.path.join(hd, "EHYPVIEW.INF"), "w", newline="") as f:
        f.write("FOLDER=C:\\\r\nFONT=Courier 10 Pitch\r\nPOINT=10\r\n")
auto = []
if prg:
    # APP:FILE[:MORE...] names an edition and the files it needs beside it
    # (EWeb:EWEBST.PRG:EWEB.FNT on an ST); else APP.PRG alone
    parts = prg.split(":")
    prg, pf, more = (parts[0], parts[1], parts[2:]) if len(parts) > 1 else (prg, prg.upper() + ".PRG", [])
    if not get(prg, [pf] + more):
        sys.exit("acc_all: %s's release has no %s" % (prg, " ".join(n for n in [pf] + more if n.upper() not in use)))
    if not again:
        os.makedirs(os.path.join(hd, prg.upper()), exist_ok=True)
        shutil.copy(use.get(pf.upper(), os.path.join(rel, pf)), os.path.join(hd, prg.upper(), pf))
        for f in more:
            shutil.copy(use.get(f.upper(), os.path.join(rel, f)), os.path.join(hd, prg.upper(), f))
        # NatFeats only where the INF asks (guidelines 6.5, 15 Nov 2026): the
        # program's INF holds NATFEATS=1 alone at its first start, so the
        # check below reads the line it says (EMail 2.21's family check)
        inf = os.path.join(hd, prg.upper(), prg.lower() + ".inf")
        if not os.path.exists(inf):
            with open(inf, "w", newline="") as f:
                # (EMail reads its keys in [OPTIONS], as its own rigs write it)
                f.write(("[OPTIONS]\r\n" if prg.upper() == "EMAIL" else "") + "NATFEATS=1\r\n")
    auto = ["--auto", "C:\\%s\\%s" % (prg.upper(), pf)]
versions = ", ".join("%s %s" % (a, use[f] if f in use else
                                 open(os.path.join(rel, repo.get(a, a).upper() + ".VERSION")).read().strip())
                     for a, f in want.items())
if prg:
    versions += ", %s %s in front" % (prg, use[pf.upper()] if pf.upper() in use else
                                      open(os.path.join(rel, prg.upper() + ".VERSION")).read().strip())
print("on %s%s; %s%s" % (m.describe(), " with NVDI" if nvdi else "", versions,
                         "; booted again (the accessories at what they measured)" if again else ""), flush=True)

x = machines.xvfb(display)
fifo = os.path.join(work, "cmd.fifo")
if os.path.exists(fifo):
    os.remove(fifo)
env = m.env(dict(os.environ, DISPLAY=display, SDL_VIDEODRIVER="x11"))
hatari = subprocess.Popen(["hatari", "--statusbar", "no", "--borders", "no", "--zoom", "1",
                           "--fast-boot", "yes", "--natfeats", "yes", "--log-level", "warn",
                           "--cmd-fifo", fifo] + m.args() + auto, env=env,
                          stdout=open(work + "/hatari.log", "w"), stderr=subprocess.STDOUT)


def xdo(*a):
    return subprocess.run(["xdotool", *a], env=env, capture_output=True, text=True).stdout


def undo():
    """Undo (scancode 0x61, which X has no key for), through Hatari's fifo"""
    with open(fifo, "w") as f:
        f.write("hatari-event keypress 0x61\n")


def win():
    for _ in range(100):
        w = (xdo("search", "--name", "Hatari") or xdo("search", "--class", "hatari")).split()
        if w:
            return w[0]
        time.sleep(0.2)
    sys.exit("acc_all: no Hatari window")


def shot(name):
    path = os.path.join(shots, name + ".png")
    subprocess.run(["import", "-display", display, "-window", win(), path], env=env)
    return path


def differs(a, b):
    """how many pixels two screenshots differ in"""
    r = subprocess.run(["compare", "-metric", "AE", a, b, "null:"], capture_output=True, text=True)
    try:
        return int(float(r.stderr.split()[0]))
    except (ValueError, IndexError):
        return -1


def click(x, y):
    g = dict(l.split("=") for l in xdo("getwindowgeometry", "--shell", win()).split())
    xdo("mousemove", str(int(g["X"]) + x), str(int(g["Y"]) + y))
    time.sleep(0.4)
    xdo("click", "1")
    time.sleep(0.6)


try:
    # the desktop: NVDI reads every font at boot (about 30 s on the Falcon)
    boot = (90 if nvdi else 45) * (2 if st else 1)
    prev = None
    for t in range(boot // 5):
        time.sleep(5)
        cur = shot("boot")
        if prev and differs(prev, cur) == 0 and t > 4:
            break
        prev = shutil.copy(cur, os.path.join(shots, "boot-prev.png"))
    desk = shot("0-desktop")
    # a program that says in the log that it started: without that line
    # TOS's "not enough memory" alert over the desktop passed for its
    # window (EWeb found it on a 4 MB Falcon)
    said = {"EWEB": "EWEB ready", "EMAIL": "EMail: v_opnvwk"}.get(prg.upper() if prg else "")
    ran = not said or said in open(work + "/hatari.log", errors="replace").read()
    check(hatari.poll() is None and os.path.getsize(desk) > 0 and ran,
          ("%s's window came" % prg if ran else "%s started (no \"%s\" in the log: see 0-desktop.png, "
           "TOS's memory alert?)" % (prg, said)) if prg else "the desktop came")
    if prg:
        # the program's own "can't open its screen" (guideline 2.1) is right
        # when the accessories hold the memory, but then it never ran: say so
        if "v_opnvwk -> 0" in open(work + "/hatari.log", errors="replace").read():
            print("NOTE  %s couldn't open its screen (v_opnvwk 0): the accessories hold the memory; "
                  "its own alert, see 0-desktop.png" % prg)
    if prg and prg.upper() in ("EMAIL", "ECAL", "ECONTACT"):
        # a first start's welcome (EMail's "Let's set up your mail account",
        # ECal's "Welcome to ECal!"),
        # then the account dialog: Undo closes each (Esc cancels the
        # welcome alert, but in a dialog with a text field it empties the
        # field since 27 Oct 2026, the guidelines 3.5; and in EFTP Return
        # opens the drive row A:, and TOS asks for a disk). On a slow
        # machine (a 4 MB Falcon with NVDI) each came later than the keys
        # were sent, and a Return on the dialog would save an empty account:
        # Undo once the screen is still, again until two change nothing
        def still(name, most=10):
            prev = shot(name)
            for _ in range(most):
                time.sleep(2)
                cur = shot(name + "-next")
                if differs(prev, cur) == 0:
                    return cur
                prev = shutil.copy(cur, os.path.join(shots, name + ".png"))
            return prev
        idle = 0
        for k in range(6):
            before = still("0a-%d" % k)
            undo()
            time.sleep(3)
            idle = idle + 1 if differs(before, still("0a-%d-undo" % k)) < 500 else 0
            if idle == 2:
                break
        desk = shot("0b-%s-ready" % prg.lower())
    click(30, 8)                                     # the Desk menu (the first title's middle:
    time.sleep(1)                                    # EWeb's "EWeb" starts past x 18)
    menu = shot("1-desk-menu")
    # the menu's box with one accessory under About and its line is small:
    # a single-accessory run (ST-1's EMail check alone) changed 3,238 pixels;
    # four over a window white beneath the menu (EPDF 0.5.3, no info line)
    # 3,790. The title alone turned black is some 1,300 (below)
    menu_px = 2000
    for _ in range(5):
        # a first boot under NVDI on a 4 MB Falcon can take more than a
        # second to draw it (EUpdate 1.19's run, 27 Oct 2026); the title
        # alone turned black is some 1,300 pixels ("ClaudeST", 1.68), the
        # menu's box many more
        if differs(desk, menu) > menu_px:
            break
        time.sleep(1)
        menu = shot("1-desk-menu")
    check(differs(desk, menu) > menu_px, "the Desk menu opens (see 1-desk-menu.png: %d accessories)" % len(want))
    alert_rows = set()
    if alerts & set(want):
        # which rows open an alert: the TOS orders the Desk menu as it
        # likes (TOS 1.04 the last loaded first), so EMail check's row is
        # told by its name, the longest ("  EMail check", "  E-Mail check")
        from PIL import Image
        im = Image.open(menu).convert("L")

        def extent(i):
            # (its row's text, inside the menu's box: the longest name ends
            # near x 120, the box's edge is past 160)
            y0 = 64 + 16 * i
            xs = [x for x in range(30, 160) for y in range(y0 - 6, y0 + 3) if im.getpixel((x, y)) < 100]
            return max(xs) if xs else 0
        def first_gap(i):
            # where the row's first word ends: the first run of 6 blank
            # columns after its text starts (a space is 8 pixels)
            y0 = 64 + 16 * i
            ink = [any(im.getpixel((x, y)) < 100 for y in range(y0 - 6, y0 + 3)) for x in range(30, 160)]
            start = ink.index(True) if True in ink else 0
            run = 0
            for k in range(start, len(ink)):
                run = 0 if ink[k] else run + 1
                if run >= 6:
                    return k
            return len(ink)
        ext = [extent(i) for i in range(len(want))]
        # the longest; where another is as long ("  E-Mail check" and
        # "  E-Hyper View", decided 29 Nov 2026), the one whose first word
        # ends first ("E-Mail")
        longest = [i for i in range(len(want)) if ext[i] >= max(ext) - 4]
        alert_rows = {min(longest, key=first_gap)} if "EMailCheck" in want else set()
        if "EBackup" in want:
            # "  E-Backup", the shortest name of the family's
            alert_rows.add(min(range(len(want)), key=lambda i: ext[i]))
        print("note  the rows that open a dialog or an alert in the Desk menu: %s (text to x %s)" % (sorted(i + 1 for i in alert_rows), ext), flush=True)
    click(300, 300)                                  # closed again
    time.sleep(1)
    for rnd in (1, 2):
        if rnd == 2 and len(want) == 1 and not alert_rows:
            # its window is still on top: closed (^Q, which closes an
            # accessory's window in every release, before and after ^U
            # took over from ^W), so that opening it again draws it
            xdo("key", "ctrl+q")
            time.sleep(3)
        for i in range(len(want)):            # the Desk menu's order is the loading order
            before = shot("%d-%d-before" % (rnd, i))
            click(30, 8)
            time.sleep(2 if nvdi else 1)             # the menu drawn (NVDI on Falcon-4: over a second)
            click(60, 64 + 16 * i)                   # its row, under About and the line
            time.sleep(8 if st else 5)
            after = shot("%d-%d-opened" % (rnd, i))
            n = differs(before, after)
            if i in alert_rows:
                xdo("key", "Escape")
                time.sleep(2)
                shot("%d-%d-closed" % (rnd, i))
            elif rnd == 1:          # a first start's welcome (EContact's) waits for OK,
                xdo("key", "Return")  # then offers to add an account: Esc declines
                time.sleep(2)
                xdo("key", "Escape")
                time.sleep(2)
                shot("%d-%d-welcomed" % (rnd, i))
            check(n > 2000, "round %d: the Desk menu's accessory %d drew its window (%d pixels)" % (rnd, i + 1, n))
    if prg:
        # the accessories' windows closed (^Q, the top one each time: an
        # accessory's ^Q closes its window in every release, while ^W
        # closed before 27 Oct 2026 and ^U after, and a ^U that reached
        # the program quit it, the next ^W opening drive W: on the
        # desktop), then the program quit: the desktop must come back
        for i in range(len(want) - len(alerts & set(want))):
            xdo("key", "ctrl+q")
            time.sleep(3)
        before = shot("8-accessories-closed")
        if helpkey:
            # the Help key in the program: its guide in EHypView's accessory
            # (the help front page's pictures in the screen's colours: the
            # owner's report of 27 Nov 2026), then that window closed
            with open(fifo, "w") as f:               # Help: scancode 0x62, no X key for it
                f.write("hatari-event keypress 0x62\n")
            time.sleep(10)
            helped = shot("8b-%s-help" % prg.lower())
            check(differs(before, helped) > 5000, "the Help key shows %s's guide (see 8b-%s-help.png, %d pixels)"
                  % (prg, prg.lower(), differs(before, helped)))
            xdo("key", "ctrl+u")
            time.sleep(3)
            before = shot("8c-help-closed")
        xdo("key", "ctrl+q")
        time.sleep(10 if st else 6)
        after = shot("9-%s-quit" % prg.lower())
        check(differs(before, after) > 2000, "%s quit, the desktop back (%d pixels)" % (prg, differs(before, after)))
    check(hatari.poll() is None, "Hatari still runs")
    crashes = [os.path.join(d, f) for d, _, fs in os.walk(hd) for f in fs if f.upper() == "CRASH.LOG"]
    check(not crashes, "no CRASH.LOG" + ("" if not crashes else ": " + ", ".join(crashes)))
    for d, _, fs in os.walk(hd):
        for f in fs:
            if f.upper().endswith(".LOG") and f.upper() != "CRASH.LOG":
                shutil.copy(os.path.join(d, f), os.path.join(shots, os.path.basename(d) + "-" + f))
finally:
    hatari.kill()
    m.stop()
    if x:
        x.kill()
print("screenshots in", shots)
print("all passed" if not fails else "%d failed" % fails)
sys.exit(1 if fails else 0)
