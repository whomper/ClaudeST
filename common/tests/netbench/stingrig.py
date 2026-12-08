#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""NETTEST3 under real STinG 1.26 in Hatari with an EtherNEC on the
cartridge port (common/net/enec's Hatari and wire.py, root: a TAP
interface), against netbench.py on this computer's side of the TAP, with
each driver:

    sudo python3 stingrig.py --sting DIR --enec FILE [--hatari HATARI]
                             [--machine ST|Falcon-4]... [--driver enec|aeranec]...

The floppy: AUTO\\STING.PRG then AUTO\\NETTEST3.PRG (build/NETTEST4.TTP),
STING\\ with TCP.STX, UDP.STX, the driver, DEFAULT.CFG and ROUTE.TAB as
common/net/enec/test/run.py makes them (MSS 1460, window 5840, Delay 10),
and NETTEST.INF with RIG=1, NATFEATS=1, PI= and PORTIP= (the port's
address, which STinG's CPX would set). NETTEST3's lines come through
NatFeats. NETDROP=N loses every Nth frame each way (wire.py).
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENEC = os.path.join(HERE, "..", "..", "net", "enec")
sys.path.insert(0, os.path.join(ENEC, "hatari"))
sys.path.insert(0, os.path.join(ENEC, "test"))
import wire  # noqa: E402
import run as enecrun  # noqa: E402
import netbench  # noqa: E402

INF = "PI=%s\r\nPORTIP=%s\r\nRIG=1\r\nNATFEATS=1\r\n" % (wire.PI, wire.ATARI)
if os.environ.get("READMS"):	# NETTEST busy that long after each TCP read (a program writing to disk)
    INF += "READMS=%s\r\n" % os.environ["READMS"]
if os.environ.get("WRITEKB"):	# NETTEST writes that many KB to its disk every that many KB read
    INF += "WRITEKB=%s\r\n" % os.environ["WRITEKB"]
if os.environ.get("HOLDMS"):	# with WRITEKB: every interrupt held off that long instead of the write
    INF += "HOLDMS=%s\r\n" % os.environ["HOLDMS"]


EXTRA = []	# more of STinG's modules on the floppy (webrig.py: RESOLVE.STX)


def cfg_text(sets):
    """DEFAULT.CFG as common/net/enec/test/run.py has it, with KEY=VALUE changes"""
    lines = enecrun.CFG.split("\n")
    for kv in sets or []:
        k, v = kv.split("=", 1)
        k = k.strip().upper()
        for i, x in enumerate(lines):
            if x.split("=")[0].strip().upper() == k:
                lines[i] = "%-11s = %s" % (k, v.strip())
                break
        else:
            lines.insert(len(lines) - 1, "%-11s = %s" % (k, v.strip()))
    return "\n".join(lines)


def floppy(path, sting, driver_file, driver_name, prg, sets=None, tcp=None):
    subprocess.run(["mkfs.fat", "-C", "-F", "12", "-f", "2", "-r", "112", "-s", "2", "-S", "512",
                    path, "720"], check=True, capture_output=True)
    work = tempfile.mkdtemp()
    for d in ("AUTO", "STING"):
        os.makedirs(os.path.join(work, d))
    shutil.copy(os.path.join(sting, "AUTO", "STING.PRG"), os.path.join(work, "AUTO", "STING.PRG"))
    shutil.copy(prg, os.path.join(work, "AUTO", "NETTEST3.PRG"))
    with open(os.path.join(work, "AUTO", "STING.INF"), "w") as f:
        f.write("A:\\STING\\\r\n")
    for x in ["TCP.STX", "UDP.STX"] + EXTRA:
        shutil.copy(os.path.join(sting, "STING", x), os.path.join(work, "STING", x))
    if tcp:  # another TCP.STX (--tcp: 01.40, as most users have)
        shutil.copy(tcp, os.path.join(work, "STING", "TCP.STX"))
    shutil.copy(driver_file, os.path.join(work, "STING", driver_name))
    with open(os.path.join(work, "STING", "DEFAULT.CFG"), "w") as f:
        f.write(cfg_text(sets).replace("\n", "\r\n"))
    with open(os.path.join(work, "STING", "ROUTE.TAB"), "w") as f:
        f.write("0.0.0.0\t\t0.0.0.0\t\tEtherNet\t0.0.0.0\r\n")
    with open(os.path.join(work, "NETTEST.INF"), "w") as f:
        f.write(INF)
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    subprocess.run(["mmd", "-i", path, "::AUTO", "::STING"], check=True, env=env)
    subprocess.run(["mcopy", "-i", path, os.path.join(work, "NETTEST.INF"), "::NETTEST.INF"], check=True, env=env)
    for d, names in (("AUTO", ["STING.PRG", "STING.INF", "NETTEST3.PRG"]),
                     ("STING", ["TCP.STX", "UDP.STX"] + EXTRA + [driver_name, "DEFAULT.CFG", "ROUTE.TAB"])):
        for n in names:
            subprocess.run(["mcopy", "-i", path, os.path.join(work, d, n), "::%s/%s" % (d, n)],
                           check=True, env=env)
    shutil.rmtree(work)


def run(machine, driver, hatari, sting, enec, timeout=900, sets=None, stats=None, tcp=None):
    last = {k: (stats or {}).get(k, 0) for k in ("resent_by_atari", "resent_to_atari", "out_of_order", "to_atari", "from_atari")}
    args, tos = enecrun.MACHINES[machine]
    tmp = tempfile.mkdtemp()
    img = os.path.join(tmp, "boot.st")
    if driver == "enec":
        floppy(img, sting, enec, "ENEC.STX", os.path.join(HERE, "build", "NETTEST4.TTP"), sets, tcp)
    else:
        floppy(img, sting, os.environ.get("AERANEC_STX") or os.path.join(ENEC, "build", "AERANEC.STX"), "AERANEC.STX",
               os.path.join(HERE, "build", "NETTEST4.TTP"), sets, tcp)
    env = dict(os.environ, HOME=tmp, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               HATARI_ENEC="%d,%d" % (wire.HATARI_PORT, wire.OUR_PORT))
    cmd = [hatari, "--confirm-quit", "no", "--natfeats", "yes", "--sound", "off", "--fast-forward", "no",
           "--tos", os.path.join(enecrun.TOS, tos), "--disk-a", img, "--log-level", "error",
           "--statusbar", "no", "-z", "1"] + args
    t0 = time.time()
    stall_debug = os.environ.get("STALL_DEBUG")	# Hatari's debugger: commands for it, and a --parse file
    if os.environ.get("STALL_PARSE"):
        cmd += ["--parse", os.environ["STALL_PARSE"]]
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                         bufsize=1, stdin=subprocess.PIPE if stall_debug else None)
    if stall_debug:
        p.stdin.write(stall_debug.replace(";", "\n") + "\n")
        p.stdin.flush()
    out = []
    heard = [time.time()]

    def watchdog():
        # a machine that has stopped (no line for two minutes) or a run past its time is
        # ended, and the run says so: readline() alone would wait for ever
        while p.poll() is None:
            if time.time() - heard[0] > 120 or time.time() - t0 > timeout:
                print("  %s/%s %.0f: STOPPED: nothing from the machine for %.0f s" %
                      (machine, driver, time.time() - t0, time.time() - heard[0]), flush=True)
                p.kill()
                return
            time.sleep(1)
    threading.Thread(target=watchdog, daemon=True).start()
    try:
        while time.time() - t0 < timeout:
            line = p.stdout.readline()
            heard[0] = time.time()
            if not line:
                break
            line = line.rstrip()
            if line:
                out.append(line)
                print("  %s/%s %.0f: %s" % (machine, driver, time.time() - t0, line), flush=True)
                if stats is not None and (line[:2] in ("1.", "2.", "3.", "4.", "5.", "6.") or "Through STinG and" in line):
                    # what the wire saw in the part just ended
                    d = {k: stats[k] - last[k] for k in ("resent_by_atari", "resent_to_atari", "out_of_order", "to_atari", "from_atari")}
                    print("  %s/%s   (the wire in that part: %s)" % (machine, driver, d), flush=True)
                    last.update({k: stats[k] for k in last})
            if "NETTEST3 done" in line or "NETTEST4 done" in line:
                break
    finally:
        p.terminate()
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
    shutil.rmtree(tmp)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--machine", action="append")
    ap.add_argument("--driver", action="append")
    ap.add_argument("--hatari", default=os.path.join(ENEC, "build", "hatari-src", "hatari", "build", "src", "hatari"))
    ap.add_argument("--sting", required=True)
    ap.add_argument("--enec", required=True)
    ap.add_argument("--set", action="append", help="KEY=VALUE in STinG's DEFAULT.CFG (RCV_WND=8760, MSS=1024, THREADING=5)")
    ap.add_argument("--runs", type=int, default=1)
    ap.add_argument("--tcp", help="another TCP.STX in place of the STING folder's (01.40)")
    a = ap.parse_args()
    stats = wire.start(lambda m: print("  wire:", m, flush=True))
    t = threading.Thread(target=netbench.serve, kwargs={"host": wire.PI, "log": lambda m: print("  netbench:", m, flush=True)},
                         daemon=True)
    t.start()
    time.sleep(0.5)
    res = {}
    for k in range(a.runs):
        for m in a.machine or ["ST", "Falcon-4"]:
            for d in a.driver or ["enec", "aeranec"]:
                print("== %s, %s, run %d, %s" % (m, d, k + 1, " ".join(a.set or ["the usual settings"])), flush=True)
                before = dict(stats)
                res[(m, d, k)] = run(m, d, a.hatari, a.sting, a.enec, sets=a.set, stats=stats, tcp=a.tcp)
                print("  wire: %s" % {x: stats[x] - before[x] for x in stats if isinstance(stats[x], int)}, flush=True)
    print("== summary")
    fail = 0
    for (m, d, k), out in res.items():
        done = any("NETTEST3 done" in x or "NETTEST4 done" in x for x in out)
        tcp = [x for x in out if x.startswith("TCP, the fastest")]
        udp = [x for x in out if x.startswith("UDP from the Pi")]
        ping = [x for x in out if "50 pings" in x]
        print("%-9s %-8s run %d %s" % (m, d, k + 1, "finished" if done else "DID NOT FINISH"))
        for x in ping + udp + tcp:
            print("          %s" % x.strip())
        fail += not done or not tcp
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
