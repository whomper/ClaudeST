#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""make test: nettest.c's host build (on model.c, a DP8390) against this
computer's own network stack as the Pi: a TAP interface (root, /dev/net/tun)
with the Pi's address, the model's wire bridged to it, and netbench.py's
own serve() on the Pi's address. Linux answers ARP and ping and runs the
other end of every TCP connection. The frames NETTEST sends are looked at
on the way (IPv4, UDP and TCP checksums). Passes when every part of NETTEST
ran and its numbers agree with what was seen here.

    sudo python3 fakewire.py build/nettest_host
    sudo NETDROP=37 python3 fakewire.py build/nettest_host

NETDROP=N loses every Nth frame each way: TCP must still deliver every
byte (sent again on both sides), the UDP parts aren't held to loss then.
"""
import fcntl
import os
import select
import socket
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netbench  # noqa: E402

TAP = b"nbtap0"
FALCON = "192.168.77.20"
PI = "192.168.77.10"
OURS, THEIRS = 47012, 47011        # (the model's NETWIRE=THEIRS,OURS)
DROP = int(os.environ.get("NETDROP", "0"))

seen = {"ip": 0, "bad_ip_sum": 0, "udp_sum": 0, "bad_udp_sum": 0, "tcp": 0, "bad_tcp_sum": 0}


def csum(b):
    if len(b) % 2:
        b += b"\0"
    s = sum(struct.unpack("!%dH" % (len(b) // 2), b))
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff


def tap_up():
    fd = os.open("/dev/net/tun", os.O_RDWR)
    fcntl.ioctl(fd, 0x400454ca, struct.pack("16sH", TAP, 0x0002 | 0x1000))    # TUNSETIFF: TAP, no PI
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    def ifr(ip):
        return struct.pack("16sH2s4s8s", TAP, socket.AF_INET, b"\0\0", socket.inet_aton(ip), b"\0" * 8)
    fcntl.ioctl(s, 0x8916, ifr(PI))                       # SIOCSIFADDR
    fcntl.ioctl(s, 0x891c, ifr("255.255.255.0"))          # SIOCSIFNETMASK
    fl = struct.unpack("16sH", fcntl.ioctl(s, 0x8913, struct.pack("16sH", TAP, 0)))[1]
    fcntl.ioctl(s, 0x8914, struct.pack("16sH", TAP, fl | 0x1 | 0x40))   # SIOCSIFFLAGS: up, running
    return fd


def inspect(f):
    """a frame from NETTEST: its checksums"""
    if len(f) < 34 or f[12:14] != b"\x08\x00":
        return
    ip = f[14:]
    hl = (ip[0] & 15) * 4
    seen["ip"] += 1
    if csum(ip[:hl]) != 0:
        seen["bad_ip_sum"] += 1
        return
    tot = struct.unpack("!H", ip[2:4])[0]
    body = ip[hl:tot]
    ph = ip[12:20] + struct.pack("!BBH", 0, ip[9], len(body))
    if ip[9] == 17 and body[6:8] != b"\0\0":
        seen["udp_sum"] += 1
        if csum(ph + body) != 0:
            seen["bad_udp_sum"] += 1
    elif ip[9] == 6:
        seen["tcp"] += 1
        if csum(ph + body) != 0:
            seen["bad_tcp_sum"] += 1


def main():
    prog = sys.argv[1]
    try:
        tap = tap_up()
    except OSError as e:
        print("fakewire: a TAP interface needs root and /dev/net/tun (%s): run make test with sudo" % e)
        sys.exit(1)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 22)
    s.bind(("127.0.0.1", OURS))
    model = ("127.0.0.1", THEIRS)

    def bridge():
        """the wire: frames to the model at the NetUSBee's 10 Mbit/s (preamble
        and gap counted), as Linux would burst them into the ring at once"""
        free = 0.0
        n = [0, 0]
        while True:
            r, _, _ = select.select([s, tap], [], [])
            if s in r:
                f, _ = s.recvfrom(4096)
                inspect(f)
                n[0] += 1
                if not (DROP and n[0] % DROP == 0):
                    os.write(tap, f)
            if tap in r:
                f = os.read(tap, 4096)
                n[1] += 1
                if DROP and n[1] % DROP == 0:
                    continue
                now = time.monotonic()
                if free > now:
                    time.sleep(free - now)
                    now = free
                free = now + (max(len(f), 60) + 24) * 8 / 10e6
                s.sendto(f, model)

    up = threading.Event()
    threading.Thread(target=bridge, daemon=True).start()
    threading.Thread(target=netbench.serve, kwargs={"host": PI, "port": netbench.PORT, "ready": up.set,
                     "log": lambda m: print("  pi:", m, flush=True)}, daemon=True).start()
    up.wait(5)
    env = dict(os.environ, NETWIRE="%d,%d" % (THEIRS, OURS))
    os.makedirs("build", exist_ok=True)
    out = subprocess.run([prog, FALCON, PI], env=env, capture_output=True, text=True, timeout=600).stdout
    print(out)
    ok = []

    def check(cond, what):
        print("%s  %s" % ("ok  " if cond else "FAIL", what))
        ok.append(cond)

    def rows(head):
        part = out.split(head)[1] if head in out else ""
        return [x for x in part.split("\n\n")[0].split("\n")[1:] if x.strip()]

    check("RTL8019AS, address 00:00:E8:12:34:56" in out, "the card found, its address from the PROM")
    check(out.count("the bytes read back the same") == 2, "the card's buffer read back as written, both ways")
    check("the sums agree" in out, "the checksum in C and by csum_acc the same")
    if DROP:
        print("(every %dth frame lost each way)" % DROP)
    check("50 pings: " in out if DROP else "50 pings: 50 answered, 0 lost" in out,
          "50 pings answered by Linux")
    check("the Pi: HELLO netbench 4" in out, "netbench.py 4 answered")
    check(out.count("the Pi got") >= 4 + 3, "four UDP and three TCP sending tests counted by the Pi")
    resent = sum(int(x.split(" times sent again")[0].rsplit(" ", 1)[1]) for x in out.split("\n") if " times sent again" in x)
    check(not DROP or resent > 0, "lost segments sent again by the Falcon (%d)" % resent)
    check(seen["udp_sum"] > 0 and seen["tcp"] > 0 and not (seen["bad_ip_sum"] + seen["bad_udp_sum"] + seen["bad_tcp_sum"]),
          "every IP, UDP and TCP checksum sent right (%d UDP, %d TCP checked)" % (seen["udp_sum"], seen["tcp"]))
    r5 = rows("5. The Pi sends UDP")
    check(bool(r5) and (DROP or " 0 of " in r5[0]) and r5[0].endswith(" 0 bad"),
          "the Pi's UDP at 200 KB/s %s, its checksums right" % ("arriving" if DROP else "whole"))
    check(DROP or "round trips (0 lost)" in out, "echo with nothing lost")
    r7 = rows("7. TCP, the Falcon sends")
    good7 = 0
    for r in r7:
        try:
            got, of = r.split("the Pi got ")[1].split(" bytes")[0].split(" of ")
            good7 += int(got) == int(of) and int(of) > 0
        except (IndexError, ValueError):
            pass
    check(good7 == 3, "TCP from the Falcon: all three runs whole at the Pi")
    r8 = rows("8. TCP, the Pi sends")
    check(len(r8) == 4 and all(r.endswith(" 0 bad, 0 wrong") and " (0 KB)" not in r for r in r8),
          "TCP from the Pi: four windows, every byte right and every stream ended")
    check("TCP, the fastest: the Falcon sending" in out, "the summary")
    print("netbench: %s" % ("all passed" if all(ok) else "%d failed" % ok.count(False)))
    sys.exit(0 if all(ok) else 1)


if __name__ == "__main__":
    main()
