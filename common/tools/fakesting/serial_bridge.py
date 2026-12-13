#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The other end of FAKESTNG.PRG: Hatari's emulated serial port on one
side, real TCP connections on the other (see fakesting.c next to it
for the frames).

    serial_bridge.py FROM_ATARI TO_ATARI [--rate BYTES_PER_SECOND] [--block]

FROM_ATARI / TO_ATARI are the files or FIFOs given to Hatari as
--rs232-out / --rs232-in. Data to the Atari is paced, as a serial line
would be, so the emulated port's buffer doesn't overflow.

--block: the block transport (fakesting.c, at the top): FROM_ATARI and
TO_ATARI are C:\\AUTO\\FAKESTNG.TX and FAKESTNG.RX on the Atari's GEMDOS
drive, plain files that only grow. Each frame goes in one write, unpaced
unless --rate is given (a rig paces its server instead), and FROM_ATARI is
read as it grows. The Atari reads no faster than it makes room, so a
connection may have more on its way (BLOCK_WINDOW).

UDP: a UDP connection's socket is connected to the far end the Atari named,
and its port on this side goes to the Atari ('P'): the far end sends its
datagrams there (EVideo's frames, docs/UDP.md). Each datagram goes to the
Atari whole, its length first; one that finds no room (the Atari reading
slower than they come) is lost, as a real card's ring loses it.
FAKESTING_UDPDROP=N loses every Nth datagram on its way to the Atari, and
FAKESTING_UDPSWAP=N holds every Nth back until the next has gone (a
reordering): the rigs' loss and order (machines.py's network(udp_drop=,
udp_swap=)).

A rig that presses keys or clicks while the bridge streams presses and
releases apart (keydown, 0.1 s, keyup; the button down, 0.1 s, up), never
with hatari-event keypress: Hatari passes the bytes to the MFP back to
back, its receive interrupt outranks the keyboard ACIA, and a make and
break sent together overrun it, the break lost and the key auto-repeated
as held (EPlay's lib_test, 8 Dec 2026; a mouse packet can be lost the
same way). Real STinG hardware doesn't flood the MFP so: a rig's fault,
not the program's. To check a run: --trace ikbd_acia, an "ikbd read"
after two "prepare tx" lines.

Pressing apart doesn't save a mouse button's release: its packet (f8 00 00)
comes as three bytes back to back, and under a stream the last two can be
lost; the button then reads as held, and the next mouse packets as keypad
keys ('.', scan 0x71) into whatever field has the cursor (EPDF's
libview.py on ST:mono, 10 Dec 2026: three "prepare tx", one "ikbd read
rdr=0xf8"). A rig whose click starts a transfer holds the button down
till the answer it waits for has come, then lets go (EPDF c2f5d9e8e).
"""
import argparse
import os
import socket
import struct
import sys
import threading
import time


# what one connection may have on its way to the Atari: two connections'
# worth fit in FAKESTNG's 16 KB serial buffer
WINDOW = 6144
# with --block, what fits in a connection's 16 KB ring (RXSIZE)
BLOCK_WINDOW = 12288


def log(*a):
    print("bridge:", *a, file=sys.stderr, flush=True)


class Bridge:
    def __init__(self, src, dst, rate, block=False):
        self.rate = rate
        self.block = block
        self.window = BLOCK_WINDOW if block else WINDOW
        self.lock = threading.Lock()
        self.socks = {}
        self.credit = {}                 # bytes each connection may still send
        self.cv = threading.Condition()
        # read-write opens never block on a FIFO, whoever opens first
        self.out = os.fdopen(os.open(dst, os.O_RDWR), "wb", buffering=0)
        self.inp = os.fdopen(os.open(src, os.O_RDWR), "rb", buffering=0)

    def send(self, data, cn=None, s=None):
        """a frame to the Atari; with cn and s, only while s is still that
        connection's socket (checked as the frame goes, so that nothing of a
        connection the Atari has closed follows the open of the next one in
        its place)"""
        with self.lock:
            if cn is not None and self.socks.get(cn) is not s:
                return False
            if self.block:
                self.out.write(data)
                if self.rate:
                    time.sleep(len(data) / self.rate)
                return True
            for i in range(0, len(data), 256):
                self.out.write(data[i:i + 256])
                time.sleep(len(data[i:i + 256]) / self.rate)
        return True

    def read(self, n):
        buf = b""
        while len(buf) < n:
            c = self.inp.read(n - len(buf))
            if not c and self.block:
                time.sleep(0.001)       # a plain file: what the Atari writes next
                continue
            if not c:
                raise EOFError
            buf += c
        return buf

    def reader(self, cn, s):
        while True:
            # no more than the Atari has room for: it says what it read
            with self.cv:
                while self.credit.get(cn, 0) <= 0 and self.socks.get(cn) is s:
                    self.cv.wait(0.5)
                room = min(4096 if self.block else 1024, self.credit.get(cn, 0))
            if self.socks.get(cn) is not s:
                break
            try:
                data = s.recv(room)
            except OSError:
                data = b""
            if not data:
                break
            with self.cv:
                self.credit[cn] = self.credit.get(cn, 0) - len(data)
            if not self.send(b"D" + bytes([cn]) + struct.pack(">H", len(data)) + data, cn, s):
                break
        if self.send(b"E" + bytes([cn]), cn, s):
            log("conn %d closed by the server" % cn)

    def udp_reader(self, cn, s):
        """a UDP connection's datagrams to the Atari, each whole, its length
        first; lost when the Atari has no room for it, or as
        FAKESTING_UDPDROP and FAKESTING_UDPSWAP say"""
        drop = int(os.environ.get("FAKESTING_UDPDROP", "0") or 0)
        swap = int(os.environ.get("FAKESTING_UDPSWAP", "0") or 0)
        s.settimeout(0.5)
        n = lost = 0
        held = None
        while self.socks.get(cn) is s:
            try:
                d = s.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            n += 1
            if drop and n % drop == 0:
                lost += 1
                continue
            if swap and n % swap == 0 and held is None:
                held = d
                continue
            for x in ([d, held] if held is not None else [d]):
                rec = struct.pack(">H", len(x)) + x
                with self.cv:
                    ok = self.credit.get(cn, 0) >= len(rec)
                    if ok:
                        self.credit[cn] -= len(rec)
                if not ok:
                    lost += 1
                    continue
                if not self.send(b"D" + bytes([cn]) + struct.pack(">H", len(rec)) + rec, cn, s):
                    break
            held = None
        log("conn %d: UDP ended, %d datagrams, %d lost" % (cn, n, lost))

    def run(self):
        while True:
            t = self.read(1)
            cn = self.read(1)[0]
            if t == b"O":
                ip = socket.inet_ntoa(self.read(4))
                port = struct.unpack(">H", self.read(2))[0]
                log("conn %d: open %s:%d" % (cn, ip, port))
                try:
                    s = socket.create_connection((ip, port), timeout=10)
                    s.settimeout(None)
                    with self.lock:
                        self.socks[cn] = s
                    with self.cv:
                        self.credit[cn] = self.window
                    self.send(b"S" + bytes([cn, 1]))
                    threading.Thread(target=self.reader, args=(cn, s), daemon=True).start()
                except OSError as e:
                    log("conn %d: %s" % (cn, e))
                    self.send(b"S" + bytes([cn, 0]))
            elif t == b"U":
                ip = socket.inet_ntoa(self.read(4))
                port = struct.unpack(">H", self.read(2))[0]
                to = (ip, port)
                if (ip, port) == ("10.0.2.3", 53):	# FAKESTNG's NAMESERVER
                    dns = os.environ.get("FAKESTING_DNS", "")
                    if dns:
                        h, _, p = dns.rpartition(":")
                        to = (h, int(p))
                log("conn %d: UDP %s:%d" % (cn, to[0], to[1]))
                try:
                    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    s.connect(to)
                    with self.lock:
                        self.socks[cn] = s
                    with self.cv:
                        # (a UDP connection's window three quarters of its 16 KB ring: datagrams come
                        # whether read or not, as a real card's do)
                        self.credit[cn] = max(self.window, 12288)
                    self.send(b"S" + bytes([cn, 1]))
                    self.send(b"P" + bytes([cn]) + struct.pack(">H", s.getsockname()[1]))
                    threading.Thread(target=self.udp_reader, args=(cn, s), daemon=True).start()
                except OSError as e:
                    log("conn %d: %s" % (cn, e))
                    self.send(b"S" + bytes([cn, 0]))
            elif t == b"D":
                n = struct.unpack(">H", self.read(2))[0]
                data = self.read(n)
                s = self.socks.get(cn)
                if s:
                    try:
                        s.sendall(data)
                    except OSError:
                        pass
            elif t == b"A":
                n = struct.unpack(">H", self.read(2))[0]
                with self.cv:
                    self.credit[cn] = self.credit.get(cn, 0) + n
                    self.cv.notify_all()
            elif t == b"C":
                with self.lock:
                    s = self.socks.pop(cn, None)
                log("conn %d: closed by the Atari" % cn)
                if s:
                    # shutdown first: a plain close() waits for the reader
                    # thread's recv(), so the server never saw the end of
                    # an upload
                    try:
                        s.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
                    s.close()
                with self.cv:
                    self.cv.notify_all()
            else:
                log("unknown frame %r" % t)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--rate", type=int, default=None)
    ap.add_argument("--block", action="store_true")
    a = ap.parse_args()
    if a.rate is None and not a.block:
        a.rate = 20000
    for p in (a.src, a.dst):
        if not os.path.exists(p):
            if a.block:
                open(p, "wb").close()
            else:
                os.mkfifo(p)
    try:
        Bridge(a.src, a.dst, a.rate, a.block).run()
    except EOFError:
        log("Hatari went away")


if __name__ == "__main__":
    main()
