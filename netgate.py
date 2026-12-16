#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""netgate - NETTEST's partner on the Gateway, always listening (decided
16 Dec 2026): the Atari's network measured, TCP and UDP both ways, and
each run kept for the dashboard.

The protocol is netbench's (AERA-Atari common/tests/netbench/netbench.py,
copied here by tools/sync-netbench.sh, never edited here), on UDP and TCP
port 8799, so every NETTEST works with it as with netbench run by hand.
netgate adds what a Gateway service needs:
  - only the home network, or the addresses --allow names (guideline
    7.3); nothing is sent but netbench's answers to the asker;
  - one netbench per Atari, so two Ataris measuring at once each get
    their own figures;
  - a run: from an Atari's first datagram until 60 s with nothing from
    it. Each run's figures (bytes, ms and KB/s each way, datagrams lost,
    the echo's times, Linux's own counts, what NETTEST reported of its
    side) go to STATE/runs.jsonl, the last 500 kept, which the dashboard
    reads; never anything but figures, the Atari's address and the words
    of a fixed list;
  - one line in the log per run.

    netgate.py [--port 8799] [--bind 0.0.0.0] [--allow IP] [--state DIR] [-v]

Standard Python 3 only.
"""

import argparse
import ipaddress
import json
import os
import re
import socket
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import aeragate  # noqa: E402
import netbench  # noqa: E402

VERSION = "1.0"
IDLE_S = 60                 # a run ends after this long with nothing from its Atari
RUNS_KEPT = 500
REPORT_VALUE = re.compile(r"^[A-Za-z0-9._,+-]{1,32}$")


class Config:
    port = netbench.PORT
    bind = "0.0.0.0"
    allow = []
    state = "/var/lib/netgate"
    verbose = False


def say(*words):
    aeragate.say("netgate:", *words)


def allowed(addr):
    """the home network, or --allow (aeragate's rule, without telling the
    dashboard of every datagram of a flood)"""
    try:
        ip = ipaddress.ip_address(addr)
    except ValueError:
        return False
    if getattr(ip, "ipv4_mapped", None):
        ip = ip.ipv4_mapped
    if Config.allow:
        return str(ip) in Config.allow
    return aeragate.is_private(str(ip))


def kbs(nbytes, ms):
    return round(nbytes / 1.024 / ms, 1) if ms > 0 else 0.0


def report(fields):
    """REPORT's fields, kept only when their name is on the list and their
    value a number or a short word"""
    out = {}
    for k, v in (fields or {}).items():
        k, v = str(k), str(v)
        if k in netbench.REPORT_KEYS and REPORT_VALUE.match(v):
            out[k] = int(v) if v.isdigit() and len(v) < 10 else v
    return out


class Run:
    """one Atari's run: its tests' figures as netbench gives them"""

    def __init__(self, addr, now):
        self.addr, self.t, self.last = addr, now, now
        self.version = None
        self.tests = {"tcp_in": [], "tcp_out": [], "udp_in": [], "udp_out": [], "echo": []}
        self.report = {}

    def add(self, kind, figures):
        if kind == "hello":
            self.version = netbench.VERSION
        elif kind == "report":
            self.report.update(report(figures[0] if figures else {}))
        elif kind == "tcp_in":
            b, ms = figures[:2]
            self.tests[kind].append({"bytes": b, "ms": ms, "kbs": kbs(b, ms)})
        elif kind == "tcp_out":
            b, ms, retrans, stall, rto, cwnd = figures[:6]
            self.tests[kind].append({"bytes": b, "ms": ms, "kbs": kbs(b, ms), "retrans": retrans,
                                     "stall_ms": stall, "rto_ms": rto, "cwnd": cwnd})
        elif kind == "udp_in":
            b, n, ms = figures[:3]
            lost = figures[3] if len(figures) > 3 else 0
            self.tests[kind].append({"bytes": b, "datagrams": n, "ms": ms, "kbs": kbs(b, ms), "lost": lost})
        elif kind == "udp_out":
            b, n, ms = figures[:3]
            self.tests[kind].append({"bytes": b, "datagrams": n, "ms": ms, "kbs": kbs(b, ms)})
        elif kind == "echo":
            self.tests[kind].append({"datagrams": figures[0]})     # (its times are the Atari's: REPORT's echo_ms)

    def empty(self):
        return not any(self.tests.values()) and not self.report

    def record(self):
        out = {"t": int(self.t), "atari": self.addr, "netbench": self.version}
        out.update({k: v for k, v in self.tests.items() if v})
        if self.report:
            out["report"] = self.report
        return out

    def summary(self):
        """the log's line: the best of each way"""
        parts = []
        for k, word in (("tcp_in", "TCP in"), ("tcp_out", "out"), ("udp_in", "UDP in"), ("udp_out", "out")):
            if self.tests[k]:
                parts.append("%s %d KB/s" % (word, max(x["kbs"] for x in self.tests[k])))
        if "echo_ms" in self.report:
            parts.append("echo %s ms" % self.report["echo_ms"])
        return ", ".join(parts) or "nothing measured"


class Store:
    """STATE/runs.jsonl: the last RUNS_KEPT runs, a line each, written whole"""

    def __init__(self, folder):
        self.path = os.path.join(folder, "runs.jsonl")
        self.lock = threading.Lock()

    def add(self, rec):
        with self.lock:
            try:
                with open(self.path, encoding="utf-8") as f:
                    lines = [ln for ln in f.read().splitlines() if ln.strip()]
            except OSError:
                lines = []
            lines = (lines + [json.dumps(rec, separators=(",", ":"))])[-RUNS_KEPT:]
            d = os.path.dirname(self.path)
            fd, tmp = tempfile.mkstemp(prefix=".runs.", dir=d)
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as f:
                    f.write("\n".join(lines) + "\n")
                os.chmod(tmp, 0o644)        # (the dashboard reads it: figures and addresses only)
                os.replace(tmp, self.path)
            except OSError:
                try:
                    os.unlink(tmp)
                except OSError:
                    pass
                raise


class Gate:
    """the runs of the Ataris netbench's Server serves"""

    def __init__(self, send, store, now=time.time):
        self.store, self.now = store, now
        self.lock = threading.Lock()
        self.runs = {}              # address -> Run
        self.server = netbench.Server(send, log=(lambda *w: say(*w)) if Config.verbose else (lambda *w: None),
                                      on_result=self.result, allow=allowed)

    def result(self, ip, kind, *figures):
        """netbench's hook: a test's figures (a HELLO starts or goes on with a run)"""
        if kind == "hello":
            aeragate.client_ok(ip, Config.allow)        # (the dashboard: an Atari came)
        with self.lock:
            r = self.runs.get(ip)
            if r is None:
                r = self.runs[ip] = Run(ip, self.now())
            r.last = self.now()
            r.add(kind, figures)

    def datagram(self, data, addr):
        self.server.handle(data, addr)

    def connection(self, conn, addr):
        self.server.tcp(conn, addr)

    def reap(self):
        """the runs idle IDLE_S: kept, logged, their figures to the dashboard"""
        now = self.now()
        with self.lock:
            ended = [(a, self.runs.pop(a)) for a in [a for a, r in self.runs.items() if now - r.last >= IDLE_S]]
        for a, r in ended:
            if r.empty():
                continue
            self.store.add(r.record())
            say("%s ran NETTEST: %s" % (a, r.summary()))
            for k, way in (("tcp_in", "in"), ("udp_in", "in"), ("tcp_out", "out"), ("udp_out", "out")):
                for x in r.tests[k]:
                    aeragate.tell_rate(a, way, x["bytes"], x["ms"])


def serve(gate_ready=None):
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 21)
    u.bind((Config.bind, Config.port))
    t = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    t.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    t.bind((Config.bind, Config.port))
    t.listen(8)
    gate = Gate(lambda d, a: u.sendto(d, a), Store(Config.state))

    def accept():
        while True:
            conn, addr = t.accept()
            threading.Thread(target=gate.connection, args=(conn, addr), daemon=True).start()

    def reaper():
        while True:
            time.sleep(5)
            try:
                gate.reap()
            except OSError as e:
                say("couldn't keep a run: %s" % e.strerror)

    threading.Thread(target=accept, daemon=True).start()
    threading.Thread(target=reaper, daemon=True).start()
    say("netgate %s (netbench %s) listening on %s:%d, UDP and TCP" % (VERSION, netbench.VERSION, Config.bind,
                                                                       Config.port))
    if gate_ready:
        gate_ready(gate)
    while True:
        data, addr = u.recvfrom(2048)
        try:
            gate.datagram(data, addr)
        except Exception as e:      # noqa: BLE001 (one Atari's bad datagram never stops the others')
            say("%s: %s" % (addr[0], type(e).__name__))


def parser():
    ap = argparse.ArgumentParser(prog="netgate.py", description="NETTEST's partner, always listening")
    ap.add_argument("--port", type=int, default=netbench.PORT, help="UDP and TCP (8799 by default)")
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--allow", action="append", default=[], metavar="IP",
                    help="only these Ataris (more: repeat, or IP1,IP2); the home network by default")
    ap.add_argument("--state", default=Config.state, help="where the runs are kept (%s)" % Config.state)
    ap.add_argument("-v", "--verbose", action="store_true", help="each test as netbench says it")
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    Config.port, Config.bind, Config.state, Config.verbose = a.port, a.bind, a.state, a.verbose
    Config.allow = [x for v in a.allow for x in v.split(",") if x]
    os.makedirs(Config.state, exist_ok=True)
    serve()


if __name__ == "__main__":
    main()
