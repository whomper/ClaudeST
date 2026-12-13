#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""NETTEST 7's web mode (NETTEST4.TTP with WEB=1) under real STinG 1.26 in
Hatari with an EtherNEC on the cartridge port, as stingrig.py runs it (root:
a TAP interface, common/net/enec/hatari/wire.py), against stand-ins on this
computer's side of the TAP: nothing is fetched from the internet.

    sudo python3 webrig.py --sting DIR --enec FILE [--hatari HATARI]
                           [--machine ST|Falcon-4]... [--driver enec|aeranec]...
                           [--switch half|mismatch]... [--no-cloudflare]

The floppy is stingrig.py's with RESOLVE.STX too. The stand-ins, at the "Pi"'s address (STinG's NAMESERVER there too):
  UDP 53  DNS: speed.cloudflare.com and ipv4.download.thinkbroadband.com
          answered with that address (--no-cloudflare: the first not found,
          so the second server is taken);
  TCP 80  HTTP/1.1: GET /__down?bytes=N and GET /5MB.zip, 200 with a
          Content-Length, Connection: close. WEBBYTES= (600000) caps what it
          sends, so a run is short; NETTEST reads what the length says.
--switch: the card model on a switch port in half duplex, the card itself
in half duplex (half: no bad CRC, "the link is clean") or in full duplex
from its EEPROM (mismatch: bad CRCs, no collisions, "run NECDUPLX HALF").
"""
import argparse
import os
import socket
import struct
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import stingrig  # noqa: E402
from stingrig import wire  # noqa: E402

NAMES = ["speed.cloudflare.com", "ipv4.download.thinkbroadband.com"]
served = {"dns": [], "http": []}


def dns_server(skip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((wire.PI, 53))
    while True:
        q, addr = s.recvfrom(512)
        if len(q) < 12:
            continue
        tid, flags, qd = struct.unpack(">HHH", q[:6])
        i, labels = 12, []
        while i < len(q) and q[i]:
            labels.append(q[i + 1:i + 1 + q[i]].decode("ascii", "replace"))
            i += 1 + q[i]
        question = q[12:i + 5]
        name = ".".join(labels).lower()
        qtype = struct.unpack(">H", q[i + 1:i + 3])[0] if i + 3 <= len(q) else 0
        served["dns"].append(name)
        ok = name in NAMES and name not in skip and qtype == 1
        hdr = struct.pack(">HHHHHH", tid, 0x8180 if ok else 0x8183, 1, 1 if ok else 0, 0, 0)
        ans = (struct.pack(">HHHIH", 0xC00C, 1, 1, 60, 4) + socket.inet_aton(wire.PI)) if ok else b""
        s.sendto(hdr + question + ans, addr)


def http_client(c, cap):
    try:
        req = b""
        while b"\r\n\r\n" not in req:
            d = c.recv(2048)
            if not d:
                return
            req += d
        first = req.split(b"\r\n")[0].decode("latin-1")
        host = [x for x in req.split(b"\r\n") if x.lower().startswith(b"host:")]
        served["http"].append("%s (%s)" % (first, host[0].decode("latin-1") if host else "no Host"))
        path = first.split(" ")[1] if first.count(" ") >= 2 else ""
        if path.startswith("/__down?bytes="):
            n = int(path.split("=", 1)[1])
        elif path == "/5MB.zip":
            n = 5242880
        else:
            c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            return
        n = min(n, cap)
        # as long a header as Cloudflare's speed server sends (some 1.5 KB: its
        # report-to, server-timing and the cf-meta lines): NETTEST 7 took 1 KB
        pad = b"".join(b"x-pad-%02d: %s\r\n" % (i, b"v" * 200) for i in range(8))
        c.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %d\r\n"
                  b"%sConnection: close\r\n\r\n" % (n, pad))
        block = bytes(range(256)) * 64
        while n > 0:
            k = min(n, len(block))
            c.sendall(block[:k])
            n -= k
    except OSError:
        pass
    finally:
        c.close()


def http_server(cap):
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind((wire.PI, 80))
    ls.listen(4)
    while True:
        c, _ = ls.accept()
        threading.Thread(target=http_client, args=(c, cap), daemon=True).start()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--machine", action="append")
    ap.add_argument("--driver", action="append")
    ap.add_argument("--switch", action="append", choices=["half", "mismatch"])
    ap.add_argument("--no-cloudflare", action="store_true")
    ap.add_argument("--hatari", default=os.path.join(stingrig.ENEC, "build", "hatari-src", "hatari", "build", "src", "hatari"))
    ap.add_argument("--sting", required=True)
    ap.add_argument("--enec", required=True)
    a = ap.parse_args()
    stingrig.INF += "WEB=1\r\n"
    stingrig.EXTRA.append("RESOLVE.STX")	# STinG's DNS
    cap = int(os.environ.get("WEBBYTES", "600000"))
    wire.start(lambda m: print("  wire:", m, flush=True))
    skip = {NAMES[0]} if a.no_cloudflare else set()
    threading.Thread(target=dns_server, args=(skip,), daemon=True).start()
    threading.Thread(target=http_server, args=(cap,), daemon=True).start()
    time.sleep(0.5)
    res, fail = {}, 0
    for sw in a.switch or ["mismatch", "half"]:
        os.environ["HATARI_ENEC_HALFSW"] = "1"
        if sw == "mismatch":
            os.environ["HATARI_ENEC_FUDUP"] = "1"
        else:
            os.environ.pop("HATARI_ENEC_FUDUP", None)
        for m in a.machine or ["Falcon-4"]:
            for d in a.driver or ["aeranec"]:
                print("== %s, %s, the switch port in half duplex, the card %s" %
                      (m, d, "in full duplex" if sw == "mismatch" else "in half duplex"), flush=True)
                served["dns"].clear()
                served["http"].clear()
                out = stingrig.run(m, d, a.hatari, a.sting, a.enec, timeout=1200)
                print("  the stand-ins: DNS %s; HTTP %s" % (served["dns"], served["http"]), flush=True)
                res[(sw, m, d)] = out
    print("== summary")
    for (sw, m, d), out in res.items():
        verdict = [x.strip() for x in out if x.startswith("Verdict") or (x.startswith("The web test: ") and " runs, " in x)
                   or x.startswith("The card counted") or "isn't AERANEC" in x]
        done = any("NETTEST4 done" in x for x in out)
        runs = [x for x in out if x.strip().startswith("run ") and "KB/s" in x]
        want = "duplex mismatch" if sw == "mismatch" else "the link is clean"
        if d == "enec":
            ok = done and len(runs) == 5 and any("isn't AERANEC" in x for x in out)
        else:
            ok = done and len(runs) == 5 and any(want in x for x in out)
        fail += not ok
        print("%-8s %-9s %-8s %s" % (sw, m, d, "ok" if ok else "FAILED"))
        for x in verdict:
            print("          %s" % x)
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
