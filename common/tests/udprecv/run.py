#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""UDPRECV.TTP (make) in Hatari through FAKESTNG against a sender here:
common's UDP endpoint (atari/netudp.h) receiving 300 datagrams of 1456
bytes, as a server streams them (EVideo's frames, docs/UDP.md):

    python3 run.py WORK [MACHINE]       (Falcon-4 by default)

Three runs: clean (every datagram, in order); every 10th lost at the
bridge (FAKESTING_UDPDROP=10: 30 lost, the rest whole); every 7th held
back behind the next (FAKESTING_UDPSWAP=7: all come, some out of order).
Each datagram's length is checked, and its number.

    python3 run.py WORK aranym

the same three through MiNTnet on a network card (aranym/run.py --inet:
FreeMiNT, inet4.xdd and nfeth.xif in ARAnyM, a tap here), the loss and the
order made by the sender itself, and a TCP case (200 KB, then the close)
so net_tos.c's MiNTnet TCP path runs on a real interface too."""
import os
import re
import socket
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "speed"))
import speed  # noqa: E402

N, SIZE = 300, 1456


RATE = 40000     # bytes a second; an ST's 68000 takes about a quarter (run.py's machine)


def sender(sock, stop, drop=0, swap=0):
    """HELLO from the Atari: COUNT, the datagrams (RATE), END; with drop or
    swap (aranym, no bridge between) every drop-th left out, every swap-th
    sent after the next"""
    sock.settimeout(0.5)
    peer = None
    while not stop.is_set():
        try:
            d, peer = sock.recvfrom(64)
        except socket.timeout:
            continue
        if d.startswith(b"HELLO"):
            break
    if stop.is_set():
        return
    sock.sendto(b"COUNT %d %d" % (N, SIZE), peer)
    time.sleep(0.2)
    held = None
    for i in range(N):
        d = i.to_bytes(4, "big") + bytes([i & 255]) * (SIZE - 4)
        time.sleep(SIZE / float(RATE))
        if drop and (i + 1) % drop == 0:
            continue
        if swap and (i + 1) % swap == 0 and held is None:
            held = d
            continue
        sock.sendto(d, peer)
        if held is not None:
            sock.sendto(held, peer)
            held = None
    for _ in range(5):
        time.sleep(0.3)
        sock.sendto(b"END", peer)


def one(work, machine, drop=0, swap=0):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    stop = threading.Event()
    th = threading.Thread(target=sender, args=(sock, stop), daemon=True)
    th.start()
    r = speed.Rig(work, machine, display=os.environ.get("RIG_DISPLAY", ":96"))
    r.extra += r.m.network(block=True, udp_drop=drop, udp_swap=swap)   # (a network card's speed)
    r.put(os.path.join(HERE, "build", "UDPRECV.TTP"))
    r.write("UDPRECV.INF", "127.0.0.1 %d\r\n" % sock.getsockname()[1])
    try:
        r.start("C:\\UDPRECV.TTP", ready="UDPRECV got", boot=600)
        lines = [l[8:] for l in r.console().splitlines() if l.startswith("UDPRECV ")]
    finally:
        r.stop()
        stop.set()
        sock.close()
    return lines


def tcp_server(srv, stop, total=200 * 1024):
    """one connection: total bytes (byte i is i & 255), then the close"""
    srv.settimeout(0.5)
    while not stop.is_set():
        try:
            c, _ = srv.accept()
        except socket.timeout:
            continue
        data = bytes(i & 255 for i in range(total))
        c.sendall(data)
        time.sleep(0.5)
        c.close()
        return


def one_aranym(work, drop=0, swap=0, tcp=False):
    """a case through aranym/run.py --inet: UDPRECV's lines from its log"""
    import importlib.util
    spec = importlib.util.spec_from_file_location("aranym_run", os.path.join(HERE, "..", "aranym", "run.py"))
    ara = importlib.util.module_from_spec(spec)	# (by its path: this file's own name is run.py too)
    spec.loader.exec_module(ara)
    stop = threading.Event()
    if tcp:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("0.0.0.0", 0))
        sock.listen(1)
        th = threading.Thread(target=tcp_server, args=(sock, stop), daemon=True)
    else:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.bind(("0.0.0.0", 0))		# (the tap's address comes with the run: its HOST_IP)
        th = threading.Thread(target=sender, args=(sock, stop, drop, swap), daemon=True)
    th.start()
    os.makedirs(work, exist_ok=True)
    inf = os.path.join(work, "udprecv.inf")
    with open(inf, "w", newline="") as f:
        f.write("%s%s %d\r\n" % ("TCP " if tcp else "", ara.HOST_IP, sock.getsockname()[1]))
    want = "UDPRECV tcp got" if tcp else "UDPRECV got"
    try:
        ara.main([os.path.join(work, "ara"), os.path.join(HERE, "build", "UDPRECV.TTP"), "--inet",
                  "--copy", inf, "--wait", "20", "--steps", "until %s 180" % want, "--expect", want])
        log = open(os.path.join(work, "ara", "aranym.log"), errors="replace").read()
    finally:
        stop.set()
        sock.close()
    return [l[8:] for l in log.splitlines() if l.startswith("UDPRECV ")]


def main():
    work = sys.argv[1]
    machine = sys.argv[2] if len(sys.argv) > 2 else "Falcon-4"
    if machine == "aranym":
        return main_aranym(work)
    global RATE
    if machine.startswith("ST"):
        RATE = 10000
    bad = 0
    for name, drop, swap in (("clean", 0, 0), ("every 10th lost", 10, 0), ("every 7th behind the next", 0, 7)):
        lines = one(os.path.join(work, name.split()[0] + str(drop or swap)), machine, drop, swap)
        got = next((l for l in lines if l.startswith("got ")), "")
        m = re.match(r"got (\d+) of (\d+), (\d+) out of order, (\d+) lost, (\d+) wrong", got)
        port = next((l for l in lines if l.startswith("port ")), "port ?")
        if not m:
            ok, why = False, "no result: %s" % " | ".join(lines[-3:])
        else:
            g, n, order, lost, wrong = map(int, m.groups())
            want_lost = N // drop if drop else 0
            ok = n == N and wrong == 0 and lost == want_lost and (order > 0) == bool(swap) and port != "port 0"
            why = "%s, %s" % (got, port)
        print("%s  %s: %s" % ("ok  " if ok else "FAIL", name, why))
        bad += not ok
    print("udprecv on %s: %s" % (machine, "all passed" if not bad else "%d failed" % bad))
    return 1 if bad else 0


def main_aranym(work):
    bad = 0
    for name, drop, swap in (("clean", 0, 0), ("every 10th lost", 10, 0), ("every 7th behind the next", 0, 7)):
        lines = one_aranym(os.path.join(work, name.split()[0] + str(drop or swap)), drop, swap)
        got = next((l for l in lines if l.startswith("got ")), "")
        m = re.match(r"got (\d+) of (\d+), (\d+) out of order, (\d+) lost, (\d+) wrong", got)
        port = next((l for l in lines if l.startswith("port ")), "port ?")
        if not m:
            ok, why = False, "no result: %s" % " | ".join(lines[-3:])
        else:
            g, n, order, lost, wrong = map(int, m.groups())
            ok = n == N and wrong == 0 and lost == (N // drop if drop else 0) and (order > 0) == bool(swap) \
                and port != "port 0"
            why = "%s, %s" % (got, port)
        print("%s  %s: %s" % ("ok  " if ok else "FAIL", name, why), flush=True)
        bad += not ok
    lines = one_aranym(os.path.join(work, "tcp"), tcp=True)
    got = next((l for l in lines if l.startswith("tcp got ")), "")
    ok = got == "tcp got %d bytes, 0 wrong" % (200 * 1024)
    print("%s  TCP, 200 KB: %s" % ("ok  " if ok else "FAIL", got or " | ".join(lines[-3:]) or "nothing"))
    bad += not ok
    print("udprecv on ARAnyM (MiNTnet, nfeth): %s" % ("all passed" if not bad else "%d failed" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
