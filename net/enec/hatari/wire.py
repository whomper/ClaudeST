#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The other end of Hatari's EtherNEC (enec.c): a TAP interface on this
computer (root, /dev/net/tun) with the "Pi"'s address, bridged to the
card's UDP wire at 10 Mbit/s each way (the card paces what it sends
itself), and the servers STTEST.PRG talks to:

    TCP 5001  sink: a 4-byte count, then that many bytes; answers the count
    TCP 5002  source: a 4-byte count, then sends that many bytes, (i*7)&255
    UDP 5003  echo
    UDP 5004  "ready" -> pings the Atari, then answers "go"

Frames are looked at on the way: TCP data sent again is counted, each way.
NETDROP=N loses every Nth frame each way; ARPFLUSH=S forgets the Atari's
address every S seconds (Linux asks again). DROPDATA=K loses the Kth TCP
segment with data the Pi's port 8799 sends in each connection (once: a
loss early in a run, and how the Atari's TCP gets over it).
"""
import fcntl
import os
import select
import socket
import struct
import subprocess
import threading
import time

TAP = b"nbtap0"
ATARI = "192.168.77.20"
PI = "192.168.77.10"
HATARI_PORT, OUR_PORT = 47011, 47012

stats = {"to_atari": 0, "from_atari": 0, "dropped": 0, "resent_by_atari": 0, "resent_to_atari": 0,
         "out_of_order": 0,
         "ping": ""}


def tap_up():
    fd = os.open("/dev/net/tun", os.O_RDWR)
    fcntl.ioctl(fd, 0x400454ca, struct.pack("16sH", TAP, 0x0002 | 0x1000))
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    def ifr(ip):
        return struct.pack("16sH2s4s8s", TAP, socket.AF_INET, b"\0\0", socket.inet_aton(ip), b"\0" * 8)
    fcntl.ioctl(s, 0x8916, ifr(PI))
    fcntl.ioctl(s, 0x891c, ifr("255.255.255.0"))
    fl = struct.unpack("16sH", fcntl.ioctl(s, 0x8913, struct.pack("16sH", TAP, 0)))[1]
    fcntl.ioctl(s, 0x8914, struct.pack("16sH", TAP, fl | 0x1 | 0x40))
    return fd


class Resent:
    """TCP data sent again: a segment ending at or before the furthest seen.
    One whose bytes weren't all seen before came out of order (counted in
    stats' out_of_order), not again"""
    def __init__(self):
        self.top = {}
        self.seen = {}

    def see(self, f):
        if len(f) < 54 or f[12:14] != b"\x08\x00" or f[23] != 6:
            return 0
        ip = f[14:]
        hl = (ip[0] & 15) * 4
        tot = struct.unpack("!H", ip[2:4])[0]
        tcp = ip[hl:tot]
        thl = (tcp[12] >> 4) * 4
        n = len(tcp) - thl
        if n <= 0:
            return 0
        key = (ip[12:16], tcp[0:2], ip[16:20], tcp[2:4])
        seq = struct.unpack("!I", tcp[4:8])[0]
        end = (seq + n) & 0xffffffff
        top = self.top.get(key)
        seen = self.seen.setdefault(key, set())
        if len(seen) > 20000:
            seen.clear()
        if top is not None and ((top - end) & 0xffffffff) < 0x80000000:
            if (seq, end) in seen:
                return 1
            seen.add((seq, end))
            stats["out_of_order"] += 1
            return 0
        seen.add((seq, end))
        self.top[key] = end
        return 0


def data_seg(f):
    """a TCP segment with data from the Pi's port 8799: its connection, else None"""
    if len(f) < 54 or f[12:14] != b"\x08\x00" or f[23] != 6:
        return None
    ip = f[14:]
    hl = (ip[0] & 15) * 4
    tot = struct.unpack("!H", ip[2:4])[0]
    tcp = ip[hl:tot]
    if len(tcp) < 20 or tcp[0:2] != b"\x22\x5f" or len(tcp) - (tcp[12] >> 4) * 4 <= 0:
        return None
    return tcp[2:4]


def bridge(tap, s, drop):
    free = 0.0
    dropdata = int(os.environ.get("DROPDATA", "0"))
    conns = {}
    n = [0, 0]
    ra, rl = Resent(), Resent()
    model = ("127.0.0.1", HATARI_PORT)
    delay = float(os.environ.get("WIREDELAY", "0")) / 1000	# ms on the way to the Atari
    late = []
    # BCAST=MS: a home network's broadcasts (another machine's ARP question)
    # to the card every MS milliseconds, BCASTN at a time
    bcast = float(os.environ.get("BCAST", "0")) / 1000
    bcastn = int(os.environ.get("BCASTN", "1"))
    arp = (b"\xff" * 6 + b"\x02\0\0\0\0\x99" + b"\x08\x06" + b"\0\x01\x08\0\x06\x04\0\x01" +
           b"\x02\0\0\0\0\x99" + socket.inet_aton("192.168.77.98") + b"\0" * 6 +
           socket.inet_aton("192.168.77.99") + b"\0" * 18)
    next_b = time.monotonic() + bcast
    while True:
        r, _, _ = select.select([s, tap], [], [], 0.0005 if late or bcast else None)
        if bcast and time.monotonic() >= next_b:
            next_b += bcast
            for _ in range(bcastn):
                late.append((0, arp))
            late.sort(key=lambda x: x[0])
        while late and late[0][0] <= time.monotonic():
            f = late.pop(0)[1]
            now = time.monotonic()
            if free > now:
                time.sleep(free - now)
                now = free
            free = now + (max(len(f), 60) + 24) * 8 / 10e6
            stats["to_atari"] += 1
            s.sendto(f, model)
        if s in r:
            f, _ = s.recvfrom(4096)
            n[0] += 1
            stats["from_atari"] += 1
            stats["resent_by_atari"] += ra.see(f)
            if drop and n[0] % drop == 0:
                stats["dropped"] += 1
            else:
                os.write(tap, f)
        if tap in r:
            f = os.read(tap, 4096)
            n[1] += 1
            if drop and n[1] % drop == 0:
                stats["dropped"] += 1
                continue
            if dropdata:
                c = data_seg(f)
                if c is not None:
                    conns[c] = conns.get(c, 0) + 1
                    if conns[c] == dropdata:
                        stats["dropped"] += 1
                        continue
            stats["resent_to_atari"] += rl.see(f)
            if delay:
                late.append((time.monotonic() + delay, f))
                continue
            now = time.monotonic()
            if free > now:
                time.sleep(free - now)
                now = free
            free = now + (max(len(f), 60) + 24) * 8 / 10e6
            stats["to_atari"] += 1
            s.sendto(f, model)


def recv_n(c, n):
    b = b""
    while len(b) < n:
        x = c.recv(n - len(b))
        if not x:
            break
        b += x
    return b


def sink(c):
    with c:
        hdr = recv_n(c, 4)
        if len(hdr) < 4:
            return
        want = struct.unpack("!I", hdr)[0]
        got = 0
        while got < want:
            x = c.recv(65536)
            if not x:
                break
            got += len(x)
        c.sendall(struct.pack("!I", got))
        try:
            c.recv(16)
        except OSError:
            pass


def source(c):
    with c:
        hdr = recv_n(c, 4)
        if len(hdr) < 4:
            return
        want = struct.unpack("!I", hdr)[0]
        pat = bytes((i * 7) & 255 for i in range(256 * 64))
        sent = 0
        while sent < want:
            k = min(len(pat), want - sent)
            c.sendall(pat[:k])   # (len(pat) a multiple of 256: the pattern goes on)
            sent += k
        try:
            c.recv(16)
        except OSError:
            pass


def tcp_server(port, fn):
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind((PI, port))
    ls.listen(4)
    while True:
        c, _ = ls.accept()
        threading.Thread(target=fn, args=(c,), daemon=True).start()


def udp_servers(log):
    e = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    e.bind((PI, 5003))
    g = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    g.bind((PI, 5004))
    pinged = False
    while True:
        r, _, _ = select.select([e, g], [], [])
        if e in r:
            d, a = e.recvfrom(4096)
            e.sendto(d, a)
        if g in r:
            d, a = g.recvfrom(64)
            if not pinged:
                p = subprocess.run(["ping", "-c", "20", "-i", "0.05", "-W", "1", ATARI],
                                   capture_output=True, text=True)
                line = [x for x in p.stdout.split("\n") if "packets transmitted" in x]
                stats["ping"] = line[0] if line else p.stdout.strip()[-200:]
                log("ping: %s" % stats["ping"])
                pinged = True
            g.sendto(b"go", a)


def arp_flusher(every):
    while True:
        time.sleep(every)
        subprocess.run(["ip", "neigh", "flush", "dev", TAP.decode()], capture_output=True)


def start(log=print):
    tap = tap_up()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 22)
    s.bind(("127.0.0.1", OUR_PORT))
    drop = int(os.environ.get("NETDROP", "0"))
    threading.Thread(target=bridge, args=(tap, s, drop), daemon=True).start()
    threading.Thread(target=tcp_server, args=(5001, sink), daemon=True).start()
    threading.Thread(target=tcp_server, args=(5002, source), daemon=True).start()
    threading.Thread(target=udp_servers, args=(log,), daemon=True).start()
    flush = float(os.environ.get("ARPFLUSH", "0"))
    if flush:
        threading.Thread(target=arp_flusher, args=(flush,), daemon=True).start()
    return stats


if __name__ == "__main__":
    start()
    print("wire: up (%s <-> udp %d/%d)" % (TAP.decode(), OUR_PORT, HATARI_PORT))
    while True:
        time.sleep(60)
