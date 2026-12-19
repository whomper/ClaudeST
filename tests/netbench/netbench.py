#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""netbench.py: the Pi's side of NETTEST 2 (the NetUSBee measured without
STinG) and NETTEST 3 (the same through STinG and its driver). Standard
Python 3, nothing installed, no root. Run it on the Pi while NETTEST runs
on the Atari:

    python3 netbench.py

It listens on port 8799, UDP and TCP, until Ctrl+C and answers the
Atari's commands, printing what each test saw:
    UDP HELLO              -> HELLO netbench 5
    UDP SINK / SINKEND     count the Atari's 'D' datagrams -> SINKSTAT bytes datagrams ms
    UDP SOURCE kbs ms size send 'D' datagrams at kbs KB/s for ms -> SOURCEEND sent ms
    UDP ECHO / ECHOEND     send each 'E' datagram back
    UDP TCPSTAT            -> TCPSTAT bytes ms n, the last TCP SINK's count and how many
                              have ended (n: version 3; NETTEST 2 reads the first two)
    UDP SRCSTAT            -> SRCSTAT n bytes retrans stall_ms rto_ms cwnd, the last TCP
                              SOURCE: how many have ended, the segments Linux sent again,
                              its longest wait to hand bytes on (version 4)
    UDP REPORT k=v ...     the Atari's side of its run (NETTEST 10) -> REPORTED (version 5)
    TCP "SINK\n"           count the bytes after the line until the Atari closes
    TCP "SOURCE ms\n"      send ms of bytes (each its offset's low 8 bits), then close

Version 5 (16 Dec 2026) can run as a standing service (the Gateway's `net`):
each Atari's address has its own state, so two at once never read each
other's figures; a UDP SOURCE goes only to an address that said HELLO in
the last five minutes, at most 4096 KB/s for 30 s, one at a time for each
address, in a thread of its own; and on_result(ip, kind, ...) hands each
test's figures to the program that runs it (Server's hook), as
    ("hello",)                              a HELLO: a run starts or goes on
    ("udp_in", bytes, datagrams, ms)        the Atari's UDP SINK
    ("udp_out", bytes, datagrams, ms)       a UDP SOURCE sent (what arrived: REPORT's src_got)
    ("echo", datagrams)                     an ECHO's datagrams sent back
    ("tcp_in", bytes, ms)                   a TCP SINK
    ("tcp_out", bytes, ms, retrans, stall_ms, rto_ms, cwnd)   a TCP SOURCE
    ("report", {key: value})                REPORT's keys (REPORT_KEYS only)
NETTEST 4 to 9 take any HELLO answer that starts "HELLO" and send no
REPORT: they work with it unchanged.
"""
import socket
import struct
import sys
import threading
import time

PORT = 8799
VERSION = 5
SOURCE_MAX_MS = 30000           # a UDP or TCP SOURCE's longest
SOURCE_MAX_KBS = 4096           # a UDP SOURCE's fastest
HELLO_FOR = 300.0               # seconds a HELLO lets an address ask for a SOURCE
# REPORT's keys: numbers or short words, nothing else kept (no paths, no names
# but the driver's)
REPORT_KEYS = ("netest", "driver", "drv_ver", "mss", "rwin", "delay", "missed", "overruns",
               "badcrc", "colls", "ring", "irq_off_us", "duplex", "cpu", "tos", "src_got",
               "tcp_in_kbs", "tcp_out_kbs", "udp_in_kbs", "udp_out_kbs", "echo_ms", "wait_ms",
               "verdict")


def tcp_info(conn):
    """Linux's TCP_INFO: (segments sent again in all, rto in ms, cwnd), or None"""
    try:
        b = conn.getsockopt(socket.IPPROTO_TCP, getattr(socket, "TCP_INFO", 11), 104)
        if len(b) < 104:
            return None
        rto = struct.unpack_from("I", b, 8)[0] // 1000
        cwnd = struct.unpack_from("I", b, 80)[0]
        total = struct.unpack_from("I", b, 100)[0]
        return (total, rto, cwnd)
    except OSError:
        return None


def report_keys(words):
    """REPORT's k=v words: the known keys, each value 1-32 of [A-Za-z0-9._,+-]"""
    out = {}
    for w in words:
        k, eq, v = w.partition("=")
        if not eq or k not in REPORT_KEYS or not 0 < len(v) <= 32:
            continue
        if all(c.isalnum() and c.isascii() or c in "._,+-" for c in v):
            out[k] = v
    return out


class Bench:
    """one Atari's state (version 5: one for each address)"""

    def __init__(self, send, log=print, on_result=None, ip=""):
        self.send = send          # send(bytes, addr)
        self.log = log
        self.ip = ip
        self.on_result = on_result or (lambda *a: None)
        self.hello_at = None      # when this address last said HELLO (monotonic)
        self.sourcing = False     # a UDP SOURCE runs for this address
        self.echoed = 0           # datagrams the running ECHO sent back
        self.sink = None          # [bytes, datagrams, first, last]
        self.echo = False
        self.tcp_last = (0, 1)    # the last TCP SINK: bytes, ms
        self.tcp_sinks = 0        # TCP SINKs ended
        self.source_end = -10.0   # when the last SOURCE ended
        self.src_last = (0, 0, 0, 0, 0)   # the last TCP SOURCE: bytes, retrans, stall ms, rto ms, cwnd
        self.src_n = 0            # TCP SOURCEs ended

    def handle(self, data, addr):
        """one datagram from the Atari; a SOURCE runs to its end here"""
        if data[:1] == b"D" and self.sink is not None:
            now = time.monotonic()
            s = self.sink
            if not s[1]:
                s[2] = now
            s[0] += len(data)
            s[1] += 1
            s[3] = now
            return
        # an echo's data is long; ECHOEND (and an ECHO) are commands, never
        # sent back (netbench 3 up to d8247f8f echoed ECHOEND too, so the
        # echo never ended and the next ECHO came back as data)
        if data[:1] == b"E" and self.echo and len(data) > 32:
            self.send(data, addr)
            self.echoed += 1
            return
        cmd = data.decode("ascii", "replace").split()
        if not cmd:
            return
        if cmd[0] == "HELLO":
            self.hello_at = time.monotonic()
            self.send(b"HELLO netbench %d" % VERSION, addr)
            self.on_result(self.ip, "hello")
            self.log("HELLO from %s" % addr[0])
        elif cmd[0] == "SINK":
            if self.sink is None or self.sink[1]:
                self.sink = [0, 0, 0.0, 0.0]
            self.send(b"SINKING", addr)
        elif cmd[0] == "SINKEND":
            s = self.sink or [0, 0, 0.0, 0.0]
            ms = max(1, int((s[3] - s[2]) * 1000))
            self.send(b"SINKSTAT %d %d %d" % (s[0], s[1], ms), addr)
            if self.sink is not None:
                self.log("received %d datagrams, %d bytes in %d ms: %.1f KB/s"
                         % (s[1], s[0], ms, s[0] / 1024 / (ms / 1000)))
                self.on_result(self.ip, "udp_in", s[0], s[1], ms)
            self.sink = None
        elif cmd[0] == "SOURCE" and len(cmd) == 4:
            # a SOURCE asked again while one ran (its SOURCING lost in the
            # flood) waited in the socket: not a second flood
            if self.sourcing or time.monotonic() - self.source_end < 0.25:
                self.log("SOURCE asked again during the last one: not run")
                return
            if self.hello_at is None or time.monotonic() - self.hello_at > HELLO_FOR:
                self.log("SOURCE from %s without a HELLO: not run" % addr[0])
                return
            try:
                kbs, ms, size = int(cmd[1]), int(cmd[2]), int(cmd[3])
            except ValueError:
                return
            self.sourcing = True
            threading.Thread(target=self.source, args=(addr, kbs, ms, size), daemon=True).start()
        elif cmd[0] == "ECHO":
            self.echo = True
            self.echoed = 0
            self.send(b"ECHOING", addr)
            self.log("ECHO from %s" % addr[0])
        elif cmd[0] == "ECHOEND":
            if self.echo:
                self.on_result(self.ip, "echo", self.echoed)
            self.echo = False
            self.send(b"ECHOSTOP", addr)
        elif cmd[0] == "TCPSTAT":
            self.send(b"TCPSTAT %d %d %d" % (self.tcp_last + (self.tcp_sinks,)), addr)
        elif cmd[0] == "SRCSTAT":
            self.send(b"SRCSTAT %d %d %d %d %d %d" % ((self.src_n,) + self.src_last), addr)
        elif cmd[0] == "REPORT":
            keys = report_keys(cmd[1:])
            self.send(b"REPORTED", addr)
            self.log("REPORT from %s: %d keys" % (addr[0], len(keys)))
            self.on_result(self.ip, "report", keys)

    def tcp(self, conn, addr):
        """one TCP connection from the Atari: SINK or SOURCE"""
        conn.settimeout(15)
        try:
            head = b""
            while b"\n" not in head and len(head) < 64:
                d = conn.recv(64 - len(head))
                if not d:
                    return
                head += d
            line, rest = head.split(b"\n", 1) if b"\n" in head else (head, b"")
            cmd = line.decode("ascii", "replace").split()
            if cmd[:1] == ["SINK"]:
                n, first, last = len(rest), (time.monotonic() if rest else 0.0), time.monotonic()
                while True:
                    d = conn.recv(65536)
                    if not d:
                        break
                    now = time.monotonic()
                    if not first:
                        first = now
                    n += len(d)
                    last = now
                ms = max(1, int((last - first) * 1000)) if first else 1
                self.tcp_last = (n, ms)
                self.tcp_sinks += 1
                self.log("TCP: received %d bytes in %d ms: %.1f KB/s" % (n, ms, n / 1024 / (ms / 1000)))
                self.on_result(self.ip, "tcp_in", n, ms)
            elif cmd[:1] == ["SOURCE"] and len(cmd) == 2:
                ms = max(1, min(int(cmd[1]), SOURCE_MAX_MS))
                # a small send buffer: what is still queued when the time is
                # up reaches the Atari soon after (Linux doubles it: 32 KB)
                conn.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 16384)
                buf = bytes(range(256)) * 256
                off, t0 = 0, time.monotonic()
                stall = 0.0     # the longest send() (the Atari's window shut, or a loss)
                while time.monotonic() - t0 < ms / 1000.0:
                    t = time.monotonic()
                    off += conn.send(memoryview(buf)[off % len(buf):])
                    stall = max(stall, time.monotonic() - t)
                info = tcp_info(conn)
                conn.shutdown(socket.SHUT_WR)
                while conn.recv(4096):
                    pass
                info = tcp_info(conn) or info
                retrans, rto, cwnd = info if info else (0, 0, 0)
                self.src_last = (off, retrans, int(stall * 1000), rto, cwnd)
                self.src_n += 1
                self.log("TCP: sent %d bytes in %d ms, %d sent again, longest wait %d ms, rto %d ms"
                         % (off, ms, retrans, stall * 1000, rto))
                self.on_result(self.ip, "tcp_out", off, ms, retrans, int(stall * 1000), rto, cwnd)
        except (OSError, ValueError) as e:
            self.log("TCP: %s" % e)
        finally:
            conn.close()

    def source(self, addr, kbs, ms, size):
        try:
            self._source(addr, max(1, min(kbs, SOURCE_MAX_KBS)), max(1, min(ms, SOURCE_MAX_MS)), size)
        finally:
            self.sourcing = False

    def _source(self, addr, kbs, ms, size):
        size = max(16, min(size, 1472))
        self.send(b"SOURCING", addr)
        time.sleep(0.05)
        body = bytearray(b"\x5a" * size)
        body[0:1] = b"D"
        rate = kbs * 1024.0
        t0 = time.monotonic()
        sent = 0
        while True:
            now = time.monotonic() - t0
            if now >= ms / 1000.0:
                break
            due = int(now * rate / size) + 1
            while sent < due:
                body[1:5] = sent.to_bytes(4, "big")
                self.send(bytes(body), addr)
                sent += 1
            time.sleep(0.0005)
        took = int((time.monotonic() - t0) * 1000)
        # the count, again over a second: a slow Atari is still reading the
        # flood, and a full ring loses what comes meanwhile
        for _ in range(6):
            time.sleep(0.2)
            self.send(b"SOURCEEND %d %d" % (sent, took), addr)
        self.source_end = time.monotonic()
        self.log("sent %d datagrams of %d bytes at %d KB/s asked" % (sent, size, kbs))
        self.on_result(self.ip, "udp_out", sent * size, sent, took)


class Server:
    """the Benches of every address that talks to the port; allow(ip) says
    which may (None: any), on_result(ip, kind, ...) gets each test's figures"""

    def __init__(self, send, log=print, on_result=None, allow=None):
        self.send = send
        self.log = log
        self.on_result = on_result
        self.allow = allow
        self.benches = {}
        self.lock = threading.Lock()

    def bench(self, ip):
        with self.lock:
            b = self.benches.get(ip)
            if b is None:
                b = self.benches[ip] = Bench(self.send, log=self.log, on_result=self.on_result, ip=ip)
            return b

    def handle(self, data, addr):
        if self.allow is None or self.allow(addr[0]):
            self.bench(addr[0]).handle(data, addr)

    def tcp(self, conn, addr):
        if self.allow is not None and not self.allow(addr[0]):
            conn.close()
            return
        self.bench(addr[0]).tcp(conn, addr)


def serve(host="", port=PORT, log=print, ready=None, on_result=None, allow=None):
    """UDP and TCP on port until the process ends"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 21)
    s.bind((host, port))
    ls = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind((host, port))
    ls.listen(4)
    b = Server(lambda d, a: s.sendto(d, a), log=log, on_result=on_result, allow=allow)

    def accept():
        while True:
            conn, addr = ls.accept()
            threading.Thread(target=b.tcp, args=(conn, addr), daemon=True).start()
    threading.Thread(target=accept, daemon=True).start()
    if ready:
        ready()
    while True:
        data, addr = s.recvfrom(2048)
        b.handle(data, addr)


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else PORT
    try:
        serve(port=port, ready=lambda: print("netbench %d: listening on UDP and TCP port %d (Ctrl+C to stop)"
                                             % (VERSION, port), flush=True))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
