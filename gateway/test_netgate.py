# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""netgate: NETTEST's partner, always listening (decided 16 Dec 2026)"""
import contextlib
import io
import json
import os
import shutil
import socket
import sys
import tempfile
import threading
import time
import unittest
import unittest.mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aeragate  # noqa: E402
import netbench  # noqa: E402
import netgate  # noqa: E402


class Clock:
    def __init__(self):
        self.t = 1000000.0

    def __call__(self):
        return self.t


class GateTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="netgate-")
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.sent = []
        self.clock = Clock()
        netgate.Config.allow = []
        self.addCleanup(setattr, netgate.Config, "allow", [])
        self.store = netgate.Store(self.dir)
        self.gate = netgate.Gate(lambda d, a: self.sent.append((d, a)), self.store, now=self.clock)
        self.told = []
        p = unittest.mock.patch.object(netgate.aeragate, "tell_rate", lambda *a: self.told.append(a))
        p.start()
        self.addCleanup(p.stop)
        self.log = io.StringIO()
        say = aeragate.say
        aeragate.say = lambda *w: self.log.write(" ".join(str(x) for x in w) + "\n")
        self.addCleanup(setattr, aeragate, "say", say)
        aeragate.DASH_SOCKET = ""

    def udp(self, ip, data):
        self.gate.datagram(data, (ip, 40000))

    def sink(self, ip, n, size=1000):
        self.udp(ip, b"SINK")
        for _ in range(n):
            self.udp(ip, b"D" + b"x" * (size - 1))
        self.udp(ip, b"SINKEND")

    def runs(self):
        with open(os.path.join(self.dir, "runs.jsonl")) as f:
            return [json.loads(ln) for ln in f]

    def answers(self, ip):
        return [d for d, a in self.sent if a[0] == ip]

    def test_a_run_kept_once_idle(self):
        """HELLO, a UDP SINK and a REPORT; 60 s quiet: one line in runs.jsonl,
        the log's line, the dashboard told of its figures"""
        self.udp("192.168.1.60", b"HELLO")
        self.assertEqual(self.answers("192.168.1.60"), [b"HELLO netbench %d" % netbench.VERSION])
        self.sink("192.168.1.60", 50)
        self.udp("192.168.1.60", b"REPORT driver=AERANEC drv_ver=01.06 rwin=4380 echo_ms=1.9 verdict=ring_full")
        self.clock.t += 30
        self.gate.reap()
        self.assertFalse(os.path.exists(os.path.join(self.dir, "runs.jsonl")))        # (not idle yet)
        self.clock.t += netgate.IDLE_S
        self.gate.reap()
        [run] = self.runs()
        self.assertEqual(run["atari"], "192.168.1.60")
        self.assertEqual((run["udp_in"][0]["bytes"], run["udp_in"][0]["datagrams"]), (50000, 50))
        self.assertEqual(run["report"], {"driver": "AERANEC", "drv_ver": "01.06", "rwin": 4380, "echo_ms": "1.9",
                                         "verdict": "ring_full"})
        self.assertIn("192.168.1.60 ran NETTEST: UDP in", self.log.getvalue())
        self.assertEqual([a[:3] for a in self.told], [("192.168.1.60", "in", 50000)])
        self.gate.reap()
        self.assertEqual(len(self.runs()), 1)                   # (once only)

    def test_two_ataris_at_once_kept_apart(self):
        self.udp("192.168.1.60", b"HELLO")
        self.udp("192.168.1.61", b"HELLO")
        self.udp("192.168.1.60", b"SINK")
        self.udp("192.168.1.61", b"SINK")
        for _ in range(30):
            self.udp("192.168.1.60", b"D" + b"a" * 999)
        for _ in range(7):
            self.udp("192.168.1.61", b"D" + b"b" * 499)
        self.udp("192.168.1.61", b"SINKEND")
        self.udp("192.168.1.60", b"SINKEND")
        self.assertTrue(self.answers("192.168.1.60")[-1].startswith(b"SINKSTAT 30000 30 "))
        self.assertTrue(self.answers("192.168.1.61")[-1].startswith(b"SINKSTAT 3500 7 "))
        self.clock.t += netgate.IDLE_S + 1
        self.gate.reap()
        got = {r["atari"]: r["udp_in"][0]["bytes"] for r in self.runs()}
        self.assertEqual(got, {"192.168.1.60": 30000, "192.168.1.61": 3500})

    def test_only_the_home_network_or_allow(self):
        self.udp("203.0.113.9", b"HELLO")
        self.assertEqual(self.sent, [])
        netgate.Config.allow = ["192.168.1.60"]
        self.udp("192.168.1.61", b"HELLO")
        self.assertEqual(self.sent, [])
        self.udp("192.168.1.60", b"HELLO")
        self.assertEqual(len(self.sent), 1)
        self.clock.t += netgate.IDLE_S + 1
        self.gate.reap()
        self.assertFalse(os.path.exists(os.path.join(self.dir, "runs.jsonl")))   # (a HELLO alone isn't a run)

    def test_a_source_only_after_hello(self):
        """a forged UDP SOURCE (no HELLO from that address) sends nothing"""
        self.udp("192.168.1.62", b"SOURCE 4096 30000 1472")
        time.sleep(0.3)
        self.assertEqual(self.sent, [])

    def test_report_keys_filtered(self):
        self.udp("192.168.1.60", b"HELLO")
        self.sink("192.168.1.60", 2)
        self.udp("192.168.1.60", b"REPORT driver=ENEC path=/home/pi/x name=Wilhelmina mss=" + b"9" * 40 +
                 b" delay=10")
        self.clock.t += netgate.IDLE_S + 1
        self.gate.reap()
        self.assertEqual(self.runs()[0]["report"], {"driver": "ENEC", "delay": 10})
        with open(os.path.join(self.dir, "runs.jsonl")) as f:
            self.assertNotIn("Wilhelmina", f.read())

    def test_the_last_500_kept_whole(self):
        for i in range(netgate.RUNS_KEPT + 5):
            self.store.add({"t": i, "atari": "192.168.1.60"})
        runs = self.runs()
        self.assertEqual(len(runs), netgate.RUNS_KEPT)
        self.assertEqual((runs[0]["t"], runs[-1]["t"]), (5, netgate.RUNS_KEPT + 4))
        self.assertEqual(sorted(os.listdir(self.dir)), ["runs.jsonl"])          # (no temporary file left)
        self.assertEqual(os.stat(os.path.join(self.dir, "runs.jsonl")).st_mode & 0o777, 0o644)


class WireTest(unittest.TestCase):
    """netgate on real sockets: a stand-in NETTEST over UDP and TCP"""

    def test_hello_and_a_tcp_sink(self):
        dirn = tempfile.mkdtemp(prefix="netgate-")
        self.addCleanup(shutil.rmtree, dirn, True)
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
        s.close()
        netgate.Config.port, netgate.Config.bind, netgate.Config.state = port, "127.0.0.1", dirn
        netgate.Config.allow = []
        self.addCleanup(setattr, netgate.Config, "port", netbench.PORT)
        self.addCleanup(setattr, netgate.Config, "bind", "0.0.0.0")
        ready = []
        with contextlib.redirect_stderr(io.StringIO()):
            threading.Thread(target=netgate.serve, kwargs={"gate_ready": ready.append}, daemon=True).start()
            for _ in range(100):
                if ready:
                    break
                time.sleep(0.05)
        gate = ready[0]
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.settimeout(5)
        self.addCleanup(u.close)
        u.sendto(b"HELLO", ("127.0.0.1", port))
        self.assertEqual(u.recvfrom(100)[0], b"HELLO netbench %d" % netbench.VERSION)
        c = socket.create_connection(("127.0.0.1", port), timeout=5)
        c.sendall(b"SINK\n" + b"z" * 200000)
        c.close()
        for _ in range(100):
            if "127.0.0.1" in gate.runs and gate.runs["127.0.0.1"].tests["tcp_in"]:
                break
            time.sleep(0.05)
        self.assertEqual(gate.runs["127.0.0.1"].tests["tcp_in"][0]["bytes"], 200000)


if __name__ == "__main__":
    unittest.main()
