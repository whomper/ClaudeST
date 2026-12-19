#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""test_netbench.py: netbench 5 on this computer, over its loopback: two
Ataris kept apart, SOURCE capped and only after a HELLO, REPORT's keys
filtered, on_result's figures, an address not allowed not answered.

    python3 test_netbench.py
"""
import socket
import threading
import time
import unittest

import netbench


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class Rig:
    def __init__(self, allow=None):
        self.port = free_port()
        self.results = []
        self.ready = threading.Event()
        threading.Thread(target=netbench.serve, daemon=True,
                         kwargs={"host": "127.0.0.1", "port": self.port, "log": lambda m: None,
                                 "ready": self.ready.set, "allow": allow,
                                 "on_result": lambda *a: self.results.append(a)}).start()
        self.ready.wait(5)

    def udp(self, src="127.0.0.1"):
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.bind((src, 0))
        u.settimeout(1.0)
        return u

    def ask(self, u, msg):
        u.sendto(msg, ("127.0.0.1", self.port))
        try:
            return u.recv(2048)
        except socket.timeout:
            return None

    def wait(self, kind, n=1, t=5.0):
        end = time.time() + t
        while time.time() < end:
            got = [r for r in self.results if r[1] == kind]
            if len(got) >= n:
                return got
            time.sleep(0.02)
        return [r for r in self.results if r[1] == kind]


class T(unittest.TestCase):
    def test_hello_version(self):
        r = Rig()
        self.assertEqual(r.ask(r.udp(), b"HELLO"), b"HELLO netbench 5")

    def test_source_needs_hello(self):
        r = Rig()
        u = r.udp()
        self.assertIsNone(r.ask(u, b"SOURCE 100 200 512"))
        self.assertEqual(r.ask(u, b"HELLO"), b"HELLO netbench 5")
        self.assertEqual(r.ask(u, b"SOURCE 100 200 512"), b"SOURCING")
        out = r.wait("udp_out")
        self.assertEqual(len(out), 1)
        ip, kind, nbytes, sent, ms = out[0]
        self.assertEqual((ip, nbytes), ("127.0.0.1", sent * 512))
        self.assertGreater(sent, 0)
        self.assertEqual(len(r.wait("hello")), 1)

    def test_source_capped(self):
        b = netbench.Bench(lambda d, a: None, log=lambda m: None)
        seen = []
        b._source = lambda addr, kbs, ms, size: seen.append((kbs, ms))
        b.source(("127.0.0.1", 1), 10 ** 9, 10 ** 9, 512)
        self.assertEqual(seen, [(netbench.SOURCE_MAX_KBS, netbench.SOURCE_MAX_MS)])
        self.assertFalse(b.sourcing)

    def test_two_ataris_apart(self):
        r = Rig()
        a, b = r.udp("127.0.0.1"), r.udp("127.0.0.2")
        for u in (a, b):
            r.ask(u, b"HELLO")
            self.assertEqual(r.ask(u, b"SINK"), b"SINKING")
        for _ in range(10):
            a.sendto(b"D" + bytes(99), ("127.0.0.1", r.port))
        for _ in range(3):
            b.sendto(b"D" + bytes(49), ("127.0.0.1", r.port))
        time.sleep(0.2)
        self.assertTrue(r.ask(a, b"SINKEND").startswith(b"SINKSTAT 1000 10 "))
        self.assertTrue(r.ask(b, b"SINKEND").startswith(b"SINKSTAT 150 3 "))
        ins = sorted((x[0], x[2], x[3]) for x in r.wait("udp_in", 2))
        self.assertEqual(ins, [("127.0.0.1", 1000, 10), ("127.0.0.2", 150, 3)])

    def test_echo_only_to_its_asker(self):
        r = Rig()
        a, b = r.udp("127.0.0.1"), r.udp("127.0.0.2")
        self.assertEqual(r.ask(a, b"ECHO"), b"ECHOING")
        b.sendto(b"E" + bytes(63), ("127.0.0.1", r.port))
        with self.assertRaises(socket.timeout):
            b.recv(2048)
        self.assertEqual(r.ask(a, b"E" + bytes(63)), b"E" + bytes(63))
        self.assertEqual(r.ask(a, b"ECHOEND"), b"ECHOSTOP")
        self.assertEqual([x[2] for x in r.wait("echo")], [1])

    def test_report_filtered(self):
        r = Rig()
        u = r.udp()
        msg = (b"REPORT driver=AERANEC drv_ver=01.09 rwin=4380 missed=3 verdict=ring_full,dup_mismatch "
               b"path=C:\\STING\\X unknown=1 tos=" + b"9" * 40 + b" mss=1460;rm")
        self.assertEqual(r.ask(u, msg), b"REPORTED")
        keys = r.wait("report")[0][2]
        self.assertEqual(keys, {"driver": "AERANEC", "drv_ver": "01.09", "rwin": "4380", "missed": "3",
                                "verdict": "ring_full,dup_mismatch"})

    def test_tcp_in_and_out(self):
        r = Rig()
        c = socket.create_connection(("127.0.0.1", r.port))
        c.sendall(b"SINK\n" + bytes(50000))
        c.close()
        got = r.wait("tcp_in")
        self.assertEqual(got[0][2], 50000)
        u = r.udp()
        self.assertTrue(r.ask(u, b"TCPSTAT").startswith(b"TCPSTAT 50000 "))
        c = socket.create_connection(("127.0.0.1", r.port))
        c.sendall(b"SOURCE 200\n")
        n = 0
        while True:
            d = c.recv(65536)
            if not d:
                break
            n += len(d)
        c.close()
        out = r.wait("tcp_out")
        self.assertEqual(out[0][2], n)
        self.assertGreater(n, 0)

    def test_not_allowed(self):
        r = Rig(allow=lambda ip: ip == "127.0.0.1")
        self.assertEqual(r.ask(r.udp("127.0.0.1"), b"HELLO"), b"HELLO netbench 5")
        self.assertIsNone(r.ask(r.udp("127.0.0.2"), b"HELLO"))
        c = socket.create_connection(("127.0.0.1", r.port), source_address=("127.0.0.2", 0))
        c.sendall(b"SINK\n" + bytes(1000))
        c.settimeout(2)
        try:
            self.assertEqual(c.recv(10), b"")
        except (ConnectionResetError, socket.timeout):
            pass
        c.close()
        time.sleep(0.2)
        self.assertEqual(r.wait("tcp_in", t=0.3), [])


if __name__ == "__main__":
    unittest.main()
