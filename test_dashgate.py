# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""dashgate: the counts, who may tell it, the services' states and
settings, and the page."""

import getpass
import http.client
import json
import os
import shutil
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dashgate  # noqa: E402
import aeragate  # noqa: E402


def wait_for(cond, seconds=3):
    end = time.time() + seconds
    while time.time() < end:
        if cond():
            return True
        time.sleep(0.02)
    return False


class TimeMachineShownTest(unittest.TestCase):
    """the dashboard's Settings say Time Machine's share: its folder and
    size, or off (decided 10 Dec 2026)"""

    def test_shown(self):
        d = tempfile.mkdtemp()
        self.addCleanup(lambda: __import__("shutil").rmtree(d, True))
        saved = dashgate.Config.smb_conf
        dashgate.Config.smb_conf = os.path.join(d, "smb.conf")
        self.addCleanup(lambda: setattr(dashgate.Config, "smb_conf", saved))

        def html():
            st = {"settings": dashgate.settings({"ftp": {"args": []}}),
                  "services": [{"key": "ftp", "state": "running"}], "gateway": {"where": "systemd"}}
            return dashgate.part_settings(st)
        self.assertIn("<dt>Time Machine</dt><dd class=\"\">off</dd>", html())
        with open(dashgate.Config.smb_conf, "w") as f:
            f.write("[global]\n\n[TimeMachine]\n   comment = AERA Time Machine\n   path = /mnt/disk/tm\n"
                    "   fruit:time machine = yes\n   fruit:time machine max size = 500G\n")
        self.assertIn("/mnt/disk/tm, up to 500 GB", html())


class AutoUpdateShownTest(unittest.TestCase):
    """the dashboard's Settings say the automatic update: every N hours, or
    off; not in Docker, where a release is a new image"""

    def setUp(self):
        self.units = tempfile.mkdtemp()
        self.addCleanup(lambda: __import__("shutil").rmtree(self.units, True))
        self.saved = dashgate.Config.units, dashgate.Config.docker
        dashgate.Config.units = self.units
        self.addCleanup(lambda: setattr(dashgate.Config, "units", self.saved[0]))
        self.addCleanup(lambda: setattr(dashgate.Config, "docker", self.saved[1]))

    def html(self, docker=False):
        dashgate.Config.docker = docker
        d = {"settings": dashgate.settings({"web": {"args": []}}),
             "services": [{"key": "web", "state": "running"}],
             "gateway": {"where": "container" if docker else "systemd"}}
        return dashgate.part_settings(d)

    def test_shown(self):
        self.assertIn("<dt>Automatic update</dt><dd class=\"\">off</dd>", self.html())
        with open(os.path.join(self.units, "aera-gateway-autoupdate.timer"), "w") as f:
            f.write("[Timer]\nOnUnitActiveSec=24h\n")
        self.assertIn("every 24 hours", self.html())
        self.assertNotIn("Automatic update", self.html(docker=True))


class NagleTest(unittest.TestCase):
    def test_no_nagle(self):
        """each answer at once (TCP_NODELAY): with Nagle a kept-open
        connection's answers each waited about 40 ms for a delayed ACK"""
        self.assertTrue(dashgate.Handler.disable_nagle_algorithm)
        self.assertTrue(dashgate.AdminHandler.disable_nagle_algorithm)


class StatsTest(unittest.TestCase):
    def test_counts(self):
        st = dashgate.Stats()
        st.take("web", "webgate", "c 192.168.1.31 ok")
        st.take("web", "webgate", "t 192.168.1.31 news.example.com")
        st.take("web", "webgate", "c 192.168.1.45 no")
        st.take("web", "webgate", "c not-an-address ok")
        st.take("web", "webgate", "t 192.168.1.31 <script>")
        st.take("web", "webgate", "x y z")
        self.assertEqual(st.total["web"], 2)
        self.assertEqual(st.today("web"), 2)
        self.assertEqual(st.trend("web")[-1], 2)
        self.assertEqual([(e["client"], e["to"], e["ok"]) for e in st.events],
                         [("192.168.1.31", "news.example.com", True), ("192.168.1.45", "", False)])
        self.assertEqual(st.clients["192.168.1.45"]["refused"], 1)
        self.assertEqual(st.clients["192.168.1.31"]["services"], {"web"})

    def test_a_second_place(self):
        """one connection that goes to two servers: both shown"""
        st = dashgate.Stats()
        st.take("mail", "emailgate", "c 192.168.1.31 ok")
        st.take("mail", "emailgate", "t - imap.example.com")
        st.take("mail", "emailgate", "t - smtp.example.com")
        self.assertEqual([e["to"] for e in st.events], ["imap.example.com", "smtp.example.com"])
        self.assertEqual(st.total["mail"], 1)
        self.assertEqual(st.last["mail"]["to"], "smtp.example.com")

    def test_transfers(self):
        """a gateway's transfers (16 Dec 2026): figures each way, summed over
        the last day; the best of those big enough to say the speed; nothing
        malformed or impossible taken"""
        clock = [100000.0]
        st = dashgate.Stats(now=lambda: clock[0])
        st.take("backup", "backupgate", "r 192.168.1.31 in 1048576 2000")     # 512 KB/s
        st.take("backup", "backupgate", "r 192.168.1.31 in 512 1")            # (small: not a best)
        st.take("backup", "backupgate", "r 192.168.1.31 out 204800 1000")     # 200 KB/s
        for bad in ("r 192.168.1.31 sideways 100 10", "r nobody in 100 10", "r 192.168.1.31 in -5 10",
                    "r 192.168.1.31 in 100 0", "r 192.168.1.31 in 100", "r 192.168.1.31 in x 10"):
            st.take("backup", "backupgate", bad)
        r = st.rate_of("backup")
        self.assertEqual(r["in"]["n"], 2)
        self.assertEqual(r["in"]["best"], 512)
        self.assertEqual(r["in"]["kbs"], int((1048576 + 512) / 1.024 / 2001))
        self.assertEqual((r["out"]["n"], r["out"]["kbs"], r["out"]["best"]), (1, 200, 200))
        self.assertEqual(st.total["backup"], 0)                 # (a transfer isn't a connection)
        clock[0] += dashgate.RATE_WINDOW + 1
        self.assertEqual(st.rate_of("backup"), {})
        self.assertEqual(st.rate_of("web"), {})

    def test_claude_from_the_kernel(self):
        st = dashgate.Stats()
        c = dashgate.Claude(st)
        c.poll(2323, {2323: [("192.168.1.32", "A")]})
        c.poll(2323, {2323: [("192.168.1.32", "A")]})
        c.poll(2323, {2323: [("192.168.1.32", "A"), ("192.168.1.32", "B")]})
        self.assertEqual(st.total["claude"], 2)


class SocketTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.path = os.path.join(self.dir, "events.sock")
        self.users = dashgate.Config.users
        self.stats = dashgate.Stats()

    def tearDown(self):
        dashgate.Config.users = self.users
        aeragate.DASH_SOCKET = ""

    def test_the_gateways_tell_it(self):
        """aeragate.client_ok and lookup, from a gateway's user"""
        dashgate.Config.users = {getpass.getuser(): "radio"}
        s = dashgate.listen(self.stats, self.path)
        self.addCleanup(s.close)
        aeragate.DASH_SOCKET = self.path
        self.assertTrue(aeragate.client_ok("192.168.1.31", []))
        self.assertFalse(aeragate.client_ok("203.0.113.9", []))
        aeragate.lookup("localhost", 80)
        self.assertTrue(wait_for(lambda: len(self.stats.events) == 2 and self.stats.events[1]["to"]))
        self.assertEqual([(e["client"], e["ok"]) for e in self.stats.events],
                         [("192.168.1.31", True), ("203.0.113.9", False)])
        self.assertEqual(self.stats.events[1]["to"], "localhost")

    def test_a_transfer_told(self):
        """aeragate.tell_rate: the Atari, the way, bytes and ms; nothing else"""
        dashgate.Config.users = {getpass.getuser(): "web"}
        s = dashgate.listen(self.stats, self.path)
        self.addCleanup(s.close)
        aeragate.DASH_SOCKET = self.path
        aeragate.tell_rate("192.168.1.31", "out", 300000, 1500)
        aeragate.tell_rate("not an address", "out", 1, 1)
        aeragate.tell_rate("192.168.1.31", "up", 1, 1)
        aeragate.tell_rate("192.168.1.31", "in", 0, 10)
        self.assertTrue(wait_for(lambda: self.stats.rate_of("web")))
        time.sleep(0.2)
        self.assertEqual(list(self.stats.rates["web"])[0]["bytes"], 300000)
        self.assertEqual(len(self.stats.rates["web"]), 1)

    def test_others_dropped(self):
        """a user that isn't a gateway's isn't counted"""
        dashgate.Config.users = {"emailgate-not-me": "mail"}
        s = dashgate.listen(self.stats, self.path)
        self.addCleanup(s.close)
        aeragate.DASH_SOCKET = self.path
        aeragate.client_ok("192.168.1.31", [])
        time.sleep(0.3)
        self.assertEqual(len(self.stats.events), 0)

    def test_nobody_listening(self):
        aeragate.DASH_SOCKET = self.path + ".none"
        self.assertTrue(aeragate.client_ok("192.168.1.31", []))


class ServicesTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.old = dashgate.Config.units, dashgate.Config.proc, dashgate.Config.models
        dashgate.Config.units = self.dir
        dashgate.Config.proc = self.dir
        dashgate.Config.models = os.path.join(self.dir, "models")
        os.makedirs(os.path.join(self.dir, "net"))
        os.makedirs(os.path.join(self.dir, "models", "translate-de_en-1_9"))
        with open(os.path.join(self.dir, "uptime"), "w") as f:
            f.write("1000.0 900.0\n")

    def tearDown(self):
        dashgate.Config.units, dashgate.Config.proc, dashgate.Config.models = self.old

    def unit(self, name, line):
        with open(os.path.join(self.dir, name + ".service"), "w") as f:
            f.write("[Service]\nUser=%s\nExecStart=%s\n" % (name, line))

    def test_from_systemd(self):
        self.unit("emailgate", "/usr/bin/python3 /opt/aera-gateway/emailgate.py -v --allow 192.168.1.31 "
                               "imap.example.com smtp.example.com:587")
        self.unit("webgate", "/usr/bin/python3 /opt/aera-gateway/webgate.py --port 8280 --allow 192.168.1.31,"
                             "192.168.1.32 --allow-local --browser")
        self.unit("translategate", "/opt/translategate/venv/bin/python3 /opt/aera-gateway/translategate.py "
                                   "--port 8480")
        calls = []

        class R:
            stdout = ("ActiveState=active\nActiveEnterTimestampMonotonic=400000000\n\n"
                      "ActiveState=failed\nActiveEnterTimestampMonotonic=0\n\n"
                      "ActiveState=activating\nActiveEnterTimestampMonotonic=0\n")

        def run(cmd, **kw):
            calls.append(cmd)
            return R()
        found = dashgate.from_systemd(run)
        self.assertEqual(calls[0][-3:], ["emailgate.service", "webgate.service", "translategate.service"])
        self.assertEqual({k: v["state"] for k, v in found.items()},
                         {"mail": "running", "web": "stopped", "translate": "starting"})
        self.assertAlmostEqual(found["mail"]["since"], time.time() - 600, delta=5)
        s = dashgate.settings(found)
        self.assertEqual(s["allow"], ["192.168.1.31", "192.168.1.32"])
        self.assertTrue(s["allow_local"])
        self.assertTrue(s["browser"])
        self.assertEqual(s["mail"], ["imap.example.com", "smtp.example.com:587"])
        self.assertEqual(s["languages"], ["de → en"])

    def test_connected_now(self):
        """established connections, from the kernel's list; listening ones aren't"""
        with open(os.path.join(self.dir, "net", "tcp"), "w") as f:
            f.write("  sl  local_address rem_address   st\n"
                    "   0: 00000000:2050 00000000:0000 0A 0 0\n"
                    "   1: 1401A8C0:2050 1F01A8C0:C350 01 0 0\n")
        with open(os.path.join(self.dir, "net", "tcp6"), "w") as f:
            f.write("  sl  local_address rem_address   st\n"
                    "   0: 0000000000000000FFFF00001401A8C0:0913 0000000000000000FFFF00002001A8C0:C351 01 0 0\n")
        peers = dashgate.tcp_peers()
        self.assertEqual([ip for ip, _ in peers[8272]], ["192.168.1.31"])
        self.assertEqual([ip for ip, _ in peers[2323]], ["192.168.1.32"])
        self.assertNotIn(0x2050 + 1, peers)

    def test_status(self):
        st = dashgate.Stats()
        st.take("dav", "ecalgate", "c 192.168.1.31 ok")
        found = {"dav": {"state": "running", "since": time.time() - 90, "args": ["--port", "8181"]}}
        d = dashgate.status(st, "192.168.1.50:8888", found, None, {8181: [("192.168.1.31", "x")]})
        dav = [s for s in d["services"] if s["key"] == "dav"][0]
        self.assertEqual((dav["ports"], dav["total"], dav["live"]), ([8181], 1, 1))
        self.assertEqual([s["state"] for s in d["services"] if s["key"] == "mail"], ["not installed"])
        self.assertEqual(d["gateway"]["address"], "192.168.1.50")
        self.assertTrue(d["ataris"][0]["live"])
        self.assertAlmostEqual(d["gateway"]["since"], time.time() - 90, delta=5)
        json.dumps(d)

    def test_in_docker(self):
        """the Docker image is the Gateway under its own systemd (decided 6 Dec
        2026): the dashboard says where it runs, from systemd's own record"""
        self.assertEqual(dashgate.status(dashgate.Stats(), "", {}, None, {})["gateway"]["where"], "systemd")
        dashgate.Config.docker = True
        self.addCleanup(setattr, dashgate.Config, "docker", False)
        self.assertEqual(dashgate.status(dashgate.Stats(), "", {}, None, {})["gateway"]["where"], "container")


SS_OUT = """0      0      192.168.1.20:8780 192.168.1.60:51234
\t cubic wscale:7,7 rto:204 rtt:0.5/0.25 mss:1448 bytes_sent:2000000 bytes_acked:1990000 bytes_received:300 segs_out:10
0      0      [::ffff:192.168.1.20]:8980 [::ffff:192.168.1.61]:40000
\t cubic bytes_acked:1000 bytes_received:5000000 segs_out:3
0      0      127.0.0.1:8280 127.0.0.1:50000
\t cubic bytes_acked:99999999 bytes_received:99999999
0      0      192.168.1.20:22 192.168.1.5:60000
\t cubic bytes_acked:5 bytes_received:5
"""


class FlowTest(unittest.TestCase):
    """the speeds now (16 Dec 2026): from the kernel's counts, each way, on the cards"""

    def test_ss_read(self):
        class R:
            stdout = SS_OUT
        got = dashgate.ss_sockets(run=lambda *a, **k: R)
        self.assertEqual(got[0], (8780, "192.168.1.60", 1990000, 300))
        self.assertEqual(got[1], (8980, "192.168.1.61", 1000, 5000000))
        self.assertEqual(len(got), 4)

    def test_speeds(self):
        clock = [100.0]
        socks = [[(8980, "192.168.1.61", 1000, 1000000), (8280, "127.0.0.1", 0, 0)]]
        units = [{"videogate": (10 * 1024 * 1024, 5000000000)}]
        f = dashgate.Flow(now=lambda: clock[0], ss=lambda: socks[0], units=lambda us: units[0])
        found = {"backup": {"args": []}, "video": {"args": []}, "web": {"args": []}}
        f.sample(found)
        self.assertEqual(f.of("backup"), {})                    # (one count alone says no speed)
        clock[0] += 2
        socks[0] = [(8980, "192.168.1.61", 1000 + 2048, 1000000 + 1024 * 1024), (8280, "127.0.0.1", 9999999, 0)]
        units[0] = {"videogate": (10 * 1024 * 1024 + 446 * 1024, 9000000000)}
        f.sample(found)
        self.assertEqual(f.of("backup"), {"down": 1.0, "up": 512.0})
        self.assertEqual(f.of("video")["down"], 223.0)          # (systemd's count of what videogate sent)
        self.assertEqual(f.of("video")["up"], 0)                # (not its downloads from the video site)
        self.assertEqual(f.of("web"), {})                       # (its browser's loopback isn't an Atari)
        f.idle()
        self.assertEqual(f.of("backup"), {})

    def test_on_the_cards(self):
        d = {"gateway": {"now": time.time()}, "services": [
            {"key": "video", "apps": "EVideo", "state": "running", "since": None, "ports": [8780], "speaks": "x",
             "today": 1, "total": 1, "trend": [0] * 8, "last": None, "live": 1, "flow": {"down": 223.4, "up": 0.05}},
            {"key": "backup", "apps": "EBackup", "state": "running", "since": None, "ports": [8980], "speaks": "x",
             "today": 1, "total": 1, "trend": [0] * 8, "last": None, "live": 0, "flow": {"down": 1.2, "up": 512}},
            {"key": "mail", "apps": "EMail", "state": "running", "since": None, "ports": [143], "speaks": "x",
             "today": 1, "total": 1, "trend": [0] * 8, "last": None, "live": 0, "flow": {}}]}
        html = dashgate.part_services(d)
        video, backup, mail = html.split('data-key="')[1:]
        self.assertIn('title="223 KB/s to the Atari"><span aria-hidden="true">\u2193</span> 223</span>', video)
        self.assertNotIn("\u2191", video)                       # (under 0.1 KB/s: nothing)
        self.assertIn("\u2193</span> 1.2</span>", backup)
        self.assertIn("\u2191</span> 512</span>", backup)
        self.assertNotIn('class="flow', mail)
        self.assertNotIn("KB/s<", html)                         # (no unit written: the arrows say it)


class VersionTest(unittest.TestCase):
    """each service's version (19 Dec 2026): what its running process tells, against what is installed"""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.old = dashgate.Config.opt
        dashgate.Config.opt = self.dir
        self.addCleanup(setattr, dashgate.Config, "opt", self.old)
        for name, v in (("videogate.py", "1.9"), ("backupgate.py", "1.7"), ("webgate.py", "1.0")):
            with open(os.path.join(self.dir, name), "w") as f:
                f.write('# x\nVERSION = "%s"                # y\n' % v)
        self.clock = [1000.0]
        self.stats = dashgate.Stats(now=lambda: self.clock[0])

    def found(self, **since):
        f = {}
        for key, script in (("video", "videogate.py"), ("backup", "backupgate.py"), ("web", "webgate.py")):
            f[key] = {"state": "running", "since": since.get(key, 900.0), "args": [],
                      "script": "%s/%s" % (self.dir, script)}
        return f

    def judge(self, key, script, now=1000.0, found=None):
        return dashgate.version_of(self.stats, key, script, found or self.found(), now)

    def test_a_process_tells_its_version(self):
        self.stats.take("video", "videogate", "v videogate.py 1.9")
        self.stats.take("video", "videogate", "v ../../etc 1.9")            # (not a program's name)
        self.stats.take("video", "videogate", "v videogate.py 1.9;x")       # (not a version)
        self.assertEqual(self.stats.versions, {("video", "videogate.py"): ("1.9", 1000.0)})

    def test_the_same_is_ok(self):
        self.stats.take("video", "videogate", "v videogate.py 1.9")
        v = self.judge("video", "videogate.py")
        self.assertEqual((v["version"], v["told"], v["state"], v["why"]), ("1.9", "1.9", "ok", ""))
        self.assertIsNone(self.judge("backup", "backupgate.py")["told"])     # (said nothing yet: the file's)

    def test_a_process_on_its_old_code_differs(self):
        self.stats.take("backup", "backupgate", "v backupgate.py 1.6")      # (the file now says 1.7)
        v = self.judge("backup", "backupgate.py")
        self.assertEqual((v["version"], v["state"]), ("1.6", "differs"))
        self.assertIn("runs v1.6, v1.7 is installed: restart it (sudo systemctl restart backupgate)", v["why"])

    def test_one_that_never_says_is_not_restarted(self):
        self.clock[0] = 2000.0
        v = self.judge("web", "webgate.py", now=2000.0)                     # (running since before, 1000 s of dashboard)
        self.assertEqual((v["version"], v["state"]), ("1.0", "silent"))     # (the file's, until it says)
        self.assertIn("not restarted since its update", v["why"])
        # just started: it has its moment to say
        v = self.judge("web", "webgate.py", now=2000.0, found=self.found(web=1990.0))
        self.assertEqual(v["state"], "ok")
        # a stopped service isn't judged
        f = self.found()
        f["web"]["state"] = "stopped"
        self.assertEqual(self.judge("web", "webgate.py", now=2000.0, found=f)["state"], "ok")

    def test_a_program_of_its_own_differs(self):
        f = self.found()
        own = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, own, True)
        with open(os.path.join(own, "webgate.py"), "w") as g:
            g.write('VERSION = "0.9"\n')
        f["web"]["script"] = os.path.join(own, "webgate.py")
        self.stats.take("web", "webgate", "v webgate.py 0.9")
        v = self.judge("web", "webgate.py", found=f)
        self.assertEqual((v["version"], v["state"]), ("0.9", "differs"))
        self.assertIn("a program of its own", v["why"])

    def test_claude_and_absent_services_have_none(self):
        self.assertIsNone(dashgate.version_of(self.stats, "claude", "claude_bridge.py", {"claude": {"state": "running"}},
                                              1000.0))
        self.assertIsNone(self.judge("mail", "emailgate.py"))

    def test_on_the_page(self):
        self.stats.take("video", "videogate", "v videogate.py 1.9")
        self.stats.take("backup", "backupgate", "v backupgate.py 1.6")
        self.clock[0] = 2000.0
        d = dashgate.status(self.stats, "", self.found(), None, {})
        by = {s["key"]: s for s in d["services"]}
        self.assertEqual(by["video"]["version"]["state"], "ok")
        self.assertEqual(dashgate.differing(d), ["web", "backup"])
        html = dashgate.part_services(d)
        self.assertIn('<span class="name">video</span><span class="ver" title="the version it runs">v 1.9</span>', html)
        self.assertIn('<span class="name">backup</span><span class="ver bad" title="runs v1.6', html)
        self.assertIn("2 services differ: web, backup", dashgate.part_tiles(d))
        self.stats.take("backup", "backupgate", "v backupgate.py 1.7")
        self.stats.take("web", "webgate", "v webgate.py 1.0")
        d = dashgate.status(self.stats, "", self.found(), None, {})
        self.assertEqual(dashgate.differing(d), [])
        self.assertIn("all services on this release", dashgate.part_tiles(d))
        back = {x["key"]: x for x in json.loads(json.dumps(d))["services"]}
        self.assertEqual(back["video"]["version"]["state"], "ok")                       # (in /status.json too)

class AnnounceTest(unittest.TestCase):
    def test_a_gateway_says_its_script_and_version(self):
        sent = []
        old = aeragate.tell_dash
        aeragate.tell_dash = sent.append
        self.addCleanup(setattr, aeragate, "tell_dash", old)

        class Main:
            VERSION = "1.9"
            __file__ = "/opt/aera-gateway/videogate.py"
        real = sys.modules["__main__"]
        sys.modules["__main__"] = Main
        try:
            self.assertTrue(aeragate.announce_version())
            Main.VERSION = "x y"                    # (not a version)
            self.assertFalse(aeragate.announce_version())
            Main.VERSION, Main.__file__ = "2.5", "/usr/local/bin/aera-gateway"      # (not a program of ours)
            self.assertFalse(aeragate.announce_version())
        finally:
            sys.modules["__main__"] = real
        self.assertEqual(sent, ["v videogate.py 1.9"])

    def test_the_first_report_comes_at_once_and_a_failed_send_is_swallowed(self):
        """not after a minute: as soon as the program has its VERSION; and nothing a send does stops the loop"""
        sent, calls = [], []
        old = aeragate.tell_dash
        self.addCleanup(setattr, aeragate, "tell_dash", old)

        def tell(line):
            calls.append(line)
            if len(calls) == 1:
                raise OSError("no socket")             # (the first send fails: swallowed by the loop)
            sent.append(line)
        aeragate.tell_dash = tell

        class Main:
            __file__ = "/opt/aera-gateway/ecalgate.py"
        real = sys.modules["__main__"]
        sys.modules["__main__"] = Main
        slept = []
        real_sleep = aeragate.time.sleep

        def sleep(n):
            slept.append(n)
            if n == aeragate.ANNOUNCE_EVERY:
                raise SystemExit                        # (the minute's wait reached: the test ends the loop)
            if len(slept) == 2:
                Main.VERSION = "1.1"                    # (set a moment after the import)
            real_sleep(0)
        aeragate.time.sleep = sleep
        try:
            with self.assertRaises(SystemExit):
                aeragate._announce_loop()
        finally:
            aeragate.time.sleep = real_sleep
            sys.modules["__main__"] = real
        self.assertEqual(sent, ["v ecalgate.py 1.1"])
        self.assertEqual(slept[-1], aeragate.ANNOUNCE_EVERY)
        self.assertLess(sum(slept[:-1]), 2)             # (well under the minute)


class NetworkTest(unittest.TestCase):
    """the Network section (16 Dec 2026): netgate's runs, each Atari's last
    with its chart, NETTEST's report and verdicts, and the apps' speeds"""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.path = os.path.join(self.dir, "runs.jsonl")
        now = time.time()
        runs = [{"t": now - 3600 * (5 - i), "atari": "192.168.1.60", "netbench": 5,
                 "tcp_in": [{"bytes": 1000000, "ms": 2500, "kbs": 300 + i * 10}],
                 "tcp_out": [{"bytes": 900000, "ms": 2500, "kbs": 280 + i, "retrans": 3, "stall_ms": 250,
                              "rto_ms": 204, "cwnd": 10}],
                 "udp_out": [{"bytes": 1472000, "datagrams": 1000, "ms": 2000, "kbs": 700}]} for i in range(5)]
        # (NETTEST 10's REPORT in the EtherNEC rig, 16 Dec 2026, as netgate keeps it; ring_full and a code
        # still to come added)
        runs[-1]["report"] = {"netest": 10, "driver": "EtherNet", "drv_ver": "01.09", "mss": 1460, "rwin": 5840,
                              "delay": 10, "missed": 0, "overruns": 3, "badcrc": 0, "colls": 0, "ring": 9,
                              "irq_off_us": 52, "duplex": "half", "cpu": 68030, "tcp_in_kbs": 233,
                              "tcp_out_kbs": 222, "udp_in_kbs": 287, "udp_out_kbs": 400, "echo_ms": "20.0",
                              "wait_ms": 25, "src_got": 998, "verdict": "ring_full,something_new"}
        runs.append({"t": now - 60, "atari": "192.168.1.61", "netbench": 5,
                     "udp_in": [{"bytes": 500000, "datagrams": 500, "ms": 1000, "kbs": 488.3, "lost": 0}]})
        with open(self.path, "w") as f:
            for r in runs:
                f.write(json.dumps(r) + "\n")
            f.write("not json\n")
        self.old = dashgate.Config.net_runs
        dashgate.Config.net_runs = self.path
        self.addCleanup(setattr, dashgate.Config, "net_runs", self.old)

    def status(self, stats=None):
        found = {"net": {"state": "running", "since": time.time() - 90, "args": []}}
        return dashgate.status(stats or dashgate.Stats(), "", found, None, {})

    def test_the_runs(self):
        net = self.status()["network"]
        self.assertEqual([a["ip"] for a in net["ataris"]], ["192.168.1.61", "192.168.1.60"])  # (the latest first)
        a = net["ataris"][1]
        self.assertEqual((a["runs"], len(a["history"])), (5, 5))
        self.assertEqual([h["tcp_in"] for h in a["history"]], [300, 310, 320, 330, 340])
        self.assertIsNone(a["history"][0]["udp_in"])

    def test_the_page(self):
        st = dashgate.Stats()
        st.take("backup", "backupgate", "r 192.168.1.60 in 1048576 2000")
        page = dashgate.page(self.status(st))
        self.assertIn('id="network"', page)
        self.assertIn("340 KB/s", page)                                     # (TCP in, the last run)
        self.assertIn("longest wait 250 ms, 3 sent again", page)
        self.assertIn("998 of 1,000 datagrams arrived", page)
        self.assertIn("EtherNet 01.09 · MSS 1460 · window 5840 · Delay 10", page)
        self.assertIn("overruns 3 · bad CRC 0 · collisions 0 · ring (frames) 9 · interrupts off (µs) 52 · "
                      "duplex half · CPU 68030", page)
        self.assertIn("The Atari received TCP 222 KB/s, UDP 400 KB/s · its longest TCP wait 25 ms", page)
        self.assertIn("take STinG&#x27;s Receive Window one step down (5840 to 4380, 4380 to 2920)", page)
        self.assertIn("something new", page)                                # (a code it doesn't know, as it came)
        self.assertIn("This NETTEST sends no report: the Pi's side only.", page)
        self.assertIn('<polyline class="way-tcp_in"', page)
        self.assertIn("The apps today", page)
        self.assertIn("512 KB/s, best 512 · 1", page)
        self.assertNotIn("<script>", page.split('id="network"')[1].split("</section>")[0])

    def test_nothing_yet(self):
        dashgate.Config.net_runs = os.path.join(self.dir, "none.jsonl")
        self.assertIn("No NETTEST run yet", dashgate.page(self.status()))
        d = dashgate.status(dashgate.Stats(), "", {}, None, {})
        self.assertIn("sudo aera-gateway install net", dashgate.page(d))


class PageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        dashgate.Handler.stats = dashgate.Stats()
        cls.srv = dashgate.Server(("127.0.0.1", 0), dashgate.Handler)
        cls.port = cls.srv.server_address[1]
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()
        cls.old = dashgate.Config.units
        dashgate.Config.units = tempfile.mkdtemp()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        dashgate.Config.units = cls.old

    def setUp(self):
        dashgate.Config.allow = []

    def get(self, path):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        c.request("GET", path)
        r = c.getresponse()
        body = r.read()
        c.close()
        return r.status, r, body

    def test_page(self):
        status, r, body = self.get("/")
        self.assertEqual(status, 200)
        self.assertIn(b"AERA-Gateway", body)
        self.assertIn(b'href="/configure">Configure</a>', body)
        status, _, body = self.get("/configure")
        self.assertEqual(status, 200)
        self.assertIn(b"install dash --password", body)
        self.assertIn("script-src 'self'", r.getheader("Content-Security-Policy"))
        self.assertEqual(r.getheader("Cache-Control"), "no-store")
        for path in ("/dash.css", "/dash.js"):
            self.assertEqual(self.get(path)[0], 200)
        self.assertNotIn("innerHTML", dashgate.JS)
        self.assertNotIn("https://", dashgate.PAGE + dashgate.CSS + dashgate.JS)    # (nothing from the internet)

    def test_filled_in(self):
        """the page reads the same with scripts off: everything is in it"""
        st = dashgate.Handler.stats
        st.take("web", "webgate", "c 192.168.1.31 ok")
        st.take("web", "webgate", "t 192.168.1.31 news.example.com")
        st.take("web", "webgate", "c 192.168.1.45 no")
        status, _, body = self.get("/")
        page = body.decode()
        for want in ('data-service="web"', "news.example.com", "192.168.1.31", "refused: not allowed",
                     "Connections this run", "Not installed", "1 try", '<meta http-equiv="refresh" content="30">',
                     'fill="none" stroke="#127a6f"', 'fill="#eef1f4"'):
            self.assertIn(want, page)
        self.assertNotIn("%(", page)
        d = {"gateway": {"now": 0, "since": None, "address": "", "where": "systemd", "model": "", "version": "1"},
             "services": [{"key": "web", "apps": "<b>", "speaks": "&", "state": "running", "since": None,
                           "ports": [1], "today": 0, "total": 0, "trend": [0] * 8, "live": 0, "last": None}],
             "events": [], "ataris": [], "computer": {},
             "settings": {"allow": [], "allow_local": False, "mail": [], "browser": None, "languages": [],
                          "claude": None}}
        out = dashgate.page(d)
        self.assertIn("&lt;b&gt;", out)
        self.assertNotIn("<b>&", out)
        self.assertIn("Nothing yet this run", out)

    def test_json(self):
        status, r, body = self.get("/status.json")
        self.assertEqual(status, 200)
        d = json.loads(body)
        self.assertEqual(sorted(d), ["ataris", "computer", "events", "gateway", "network", "services", "settings"])
        self.assertEqual([s["key"] for s in d["services"]],
                         ["mail", "dav", "ftp", "web", "pdf", "translate", "radio", "update", "video", "backup", "net",
                      "claude"])

    def test_who_may_see_it(self):
        dashgate.Config.allow = ["192.168.1.40"]
        status, _, body = self.get("/status.json")
        self.assertEqual((status, body), (403, b"dashgate: not from this computer\n"))

    def test_log_never_a_path(self):
        """-v names its own pages only: no other path, no query (7.3)"""
        import io
        import contextlib
        dashgate.Config.verbose = True
        self.addCleanup(setattr, dashgate.Config, "verbose", False)
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            self.get("/status.json?x=Wilhelmina")
            self.get("/home/Wilhelmina/secret")
            c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
            c.sock = __import__("socket").create_connection(("127.0.0.1", self.port))
            c.sock.sendall(b"GARBAGE /Wilhelmina\r\n\r\n")
            c.sock.recv(1000)
            c.close()
            time.sleep(0.2)
        log = err.getvalue()
        self.assertNotIn("Wilhelmina", log)
        self.assertIn("GET /status.json", log)
        self.assertIn("(another page)", log)

    def test_no_such_page(self):
        self.assertEqual(self.get("/etc/passwd")[0], 404)


class AdminTest(unittest.TestCase):
    """the admin pages over HTTPS: the sign-in, its lockout, the session,
    the token in every form, the log and a change asked of dashadmin
    (a stand-in here, answering as it does as root)"""

    @classmethod
    def setUpClass(cls):
        import dashadmin
        import ssl
        import subprocess
        cls.d = tempfile.mkdtemp(prefix="dashgate-admin-test.")
        cls.cert, cls.key = os.path.join(cls.d, "admin.crt"), os.path.join(cls.d, "admin.key")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1", "-subj",
                        "/CN=aera-gateway", "-keyout", cls.key, "-out", cls.cert], check=True,
                       capture_output=True)
        pw = os.path.join(cls.d, "dash-admin")
        with open(pw, "w") as f:
            f.write(dashadmin.hash_password("tea at four", iterations=100000) + "\n")
        units = os.path.join(cls.d, "units")
        os.makedirs(units)
        with open(os.path.join(units, "webgate.service"), "w") as f:
            f.write("[Service]\nExecStart=/usr/bin/python3 /opt/aera-gateway/webgate.py --port 8280 "
                    "--allow 192.168.1.60 --allow-local\nEnvironment=HTTPS_PROXY=http://user:secret@192.168.1.2:3128\n")
        cls.saved = {k: getattr(dashgate.Config, k) for k in (
            "units", "admin_password", "admin_request", "admin_result", "admin_port", "admin_cert", "admin_key")}
        dashgate.Config.units, dashgate.Config.admin_password = units, pw
        dashgate.Config.admin_request = os.path.join(cls.d, "admin", "request.json")
        dashgate.Config.admin_result = os.path.join(cls.d, "result.json")
        dashgate.Config.admin_cert, dashgate.Config.admin_key, dashgate.Config.admin_port = cls.cert, cls.key, 0
        cls.asked = []
        cls.stop = threading.Event()

        def helper():               # dashadmin, as systemd runs it for each request
            while not cls.stop.is_set():
                if os.path.exists(dashgate.Config.admin_request):
                    with open(dashgate.Config.admin_request) as f:
                        req = dashadmin.request(json.load(f))
                    os.unlink(dashgate.Config.admin_request)
                    cls.asked.append(req)
                    text = "192.168.1.60 went to news.example.com" if req["do"] == "log" else "webgate is running."
                    with open(dashgate.Config.admin_result, "w") as f:
                        json.dump({"id": req["id"], "ok": True, "text": text}, f)
                time.sleep(0.02)
        threading.Thread(target=helper, daemon=True).start()
        dashgate.AdminHandler.stats = dashgate.Stats()
        cls.srv = dashgate.AdminServer(("127.0.0.1", 0), dashgate.AdminHandler, cls.cert, cls.key)
        cls.port = cls.srv.server_address[1]
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()
        cls.ctx = ssl.create_default_context(cafile=cls.cert)
        cls.ctx.check_hostname = False      # (the Pi's own certificate, trusted once in the browser)

    @classmethod
    def tearDownClass(cls):
        cls.stop.set()
        cls.srv.shutdown()
        cls.srv.server_close()
        for k, v in cls.saved.items():
            setattr(dashgate.Config, k, v)
        import shutil
        shutil.rmtree(cls.d, True)

    def setUp(self):
        dashgate.Config.allow = []
        dashgate.AdminHandler.admin = dashgate.Admin()
        del self.asked[:]

    def ask(self, method, path, form=None, cookie=None, origin=None):
        from urllib.parse import urlencode
        c = http.client.HTTPSConnection("127.0.0.1", self.port, timeout=20, context=self.ctx)
        h = {"Host": "127.0.0.1:%d" % self.port}
        body = None
        if form is not None:
            body = urlencode(form)
            h["Content-Type"] = "application/x-www-form-urlencoded"
        if cookie:
            h["Cookie"] = cookie
        if origin:
            h["Origin"] = origin
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        out = r.status, r, r.read().decode("utf-8")
        c.close()
        return out

    def sign_in(self):
        status, r, _ = self.ask("POST", "/login", {"password": "tea at four"})
        self.assertEqual(status, 303)
        return r.getheader("Set-Cookie").split(";")[0]

    def csrf(self, cookie, path="/"):
        import re
        _, _, body = self.ask("GET", path, cookie=cookie)
        return re.search(r'name="csrf" value="([^"]+)"', body).group(1)

    def test_sign_in_as_a_browser_does(self):
        """what a browser sends with the form: its page's origin, or "null"
        when it holds it back (as every browser did under 1.63's
        Referrer-Policy: no-referrer, and nobody could sign in)"""
        status, r, _ = self.ask("GET", "/")
        self.assertEqual(r.getheader("Referrer-Policy"), "same-origin")
        for origin in ("https://127.0.0.1:%d" % self.port, "null"):
            dashgate.AdminHandler.admin = dashgate.Admin()
            status, r, _ = self.ask("POST", "/login", {"password": "tea at four"}, origin=origin)
            self.assertEqual(status, 303, origin)
            cookie = r.getheader("Set-Cookie").split(";")[0]
            csrf = self.csrf(cookie, "/s/web")
            del self.asked[:]
            self.assertEqual(self.ask("POST", "/s/web", {"csrf": csrf, "do": "restart"}, cookie, origin=origin)[0],
                             303, origin)
            self.assertEqual([r["do"] for r in self.asked], ["restart"], origin)
        self.assertEqual(self.ask("POST", "/login", {"password": "tea at four"},
                                  origin="https://192.168.1.99:8889")[0], 400)

    def test_sign_in(self):
        status, r, body = self.ask("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn('type="password"', body)
        self.assertIn("form-action 'self'", r.getheader("Content-Security-Policy"))
        self.assertEqual(self.ask("GET", "/s/web")[0], 303)              # (not without signing in)
        status, r, _ = self.ask("POST", "/login", {"password": "tea at four"})
        cookie = r.getheader("Set-Cookie")
        for want in ("aera_admin=", "Secure", "HttpOnly", "SameSite=Strict"):
            self.assertIn(want, cookie)
        status, _, body = self.ask("GET", "/", cookie=cookie.split(";")[0])
        self.assertIn('href="/s/web"', body)

    def test_lockout(self):
        for _ in range(dashgate.Config.tries - 1):
            self.assertEqual(self.ask("POST", "/login", {"password": "wrong"})[0], 403)
        status, _, body = self.ask("POST", "/login", {"password": "wrong"})
        self.assertEqual(status, 429)
        self.assertIn("Too many wrong passwords", body)
        self.assertEqual(self.ask("POST", "/login", {"password": "tea at four"})[0], 429)    # (even the right one)
        adm = dashgate.AdminHandler.admin
        adm.now = lambda: time.time() + dashgate.Config.lock_s + 1
        self.assertEqual(self.ask("POST", "/login", {"password": "tea at four"})[0], 303)

    def test_everyone_waits_after_many(self):
        adm = dashgate.AdminHandler.admin
        for i in range(dashgate.Config.all_tries):
            adm.sign_in("192.168.1.%d" % (100 + i // 4), "wrong")
        self.assertEqual(adm.sign_in("192.168.1.99", "tea at four"), "locked")

    def test_the_session_ends_when_idle_and_elsewhere(self):
        cookie = self.sign_in()
        adm = dashgate.AdminHandler.admin
        token = cookie.split("=", 1)[1]
        self.assertIsNotNone(adm.session(cookie, "127.0.0.1")[1])
        self.assertIsNone(adm.session(cookie, "192.168.1.77")[1])          # (another address: gone)
        cookie = self.sign_in()
        adm.now = lambda: time.time() + dashgate.Config.idle + 1
        self.assertEqual(self.ask("GET", "/s/web", cookie=cookie)[0], 303)
        self.assertNotIn(token, adm.sessions)

    def test_service_page(self):
        cookie = self.sign_in()
        status, _, body = self.ask("GET", "/s/web", cookie=cookie)
        self.assertEqual(status, 200)
        for want in ("Statistics", "Log", "192.168.1.60 went to news.example.com", "--allow-local",
                     "HTTPS_PROXY", 'name="allow" value="192.168.1.60"', 'name="allow_local" value="1" checked',
                     "Restart webgate"):
            self.assertIn(want, body)
        self.assertNotIn("secret", body)                    # (an Environment= value is never shown)
        self.assertEqual([r["do"] for r in self.asked], ["log"])
        self.assertEqual(self.ask("GET", "/s/mail", cookie=cookie)[0], 404)   # (not installed here)
        self.assertEqual(self.ask("GET", "/s/sshd", cookie=cookie)[0], 404)

    def test_a_change(self):
        cookie = self.sign_in()
        csrf = self.csrf(cookie, "/s/web")
        del self.asked[:]
        form = {"csrf": csrf, "do": "set", "allow": "192.168.1.60, 192.168.1.61", "has_allow_local": "1",
                "has_verbose": "1", "verbose": "1"}
        status, r, _ = self.ask("POST", "/s/web", form, cookie)
        self.assertEqual((status, r.getheader("Location")), (303, "/s/web"))
        self.assertEqual(len(self.asked), 1)
        req = self.asked[0]
        self.assertEqual((req["do"], req["key"], req["allow"], req["allow_local"], req["verbose"]),
                         ("set", "web", ["192.168.1.60", "192.168.1.61"], False, True))
        _, _, body = self.ask("GET", "/s/web", cookie=cookie)
        self.assertIn("Done", body)
        self.assertIn("webgate is running.", body)

    def test_the_automatic_update(self):
        """its card on the first page: now off, then set to every 12 hours,
        then shown on, with a way to turn it off; a wrong number asks nothing"""
        timer = os.path.join(dashgate.Config.units, "aera-gateway-autoupdate.timer")
        self.addCleanup(lambda: os.path.exists(timer) and os.remove(timer))
        cookie = self.sign_in()
        _, _, body = self.ask("GET", "/", cookie=cookie)
        self.assertIn("Automatic update", body)
        self.assertIn("Now: off.", body)
        self.assertNotIn("Turn off", body)
        csrf = self.csrf(cookie)
        del self.asked[:]
        status, r, _ = self.ask("POST", "/auto", {"csrf": csrf, "every": "12"}, cookie)
        self.assertEqual((status, r.getheader("Location")), (303, "/"))
        self.assertEqual([(q["do"], q["every"]) for q in self.asked], [("auto", 12)])
        with open(timer, "w") as f:                 # (what the installer writes)
            f.write("[Timer]\nOnBootSec=15min\nOnUnitActiveSec=12h\n")
        _, _, body = self.ask("GET", "/", cookie=cookie)
        self.assertIn("Done.", body)
        self.assertIn("Now: on, every 12 hours.", body)
        self.assertIn('value="12"', body)
        self.assertIn("Turn off", body)
        del self.asked[:]
        self.assertEqual(self.ask("POST", "/auto", {"csrf": csrf, "every": "0"}, cookie)[0], 303)
        self.assertEqual([(q["do"], q["every"]) for q in self.asked], [("auto", 0)])
        del self.asked[:]
        for bad in ("169", "x", ""):
            self.assertEqual(self.ask("POST", "/auto", {"csrf": csrf, "every": bad}, cookie)[0], 303)
        self.assertEqual(self.asked, [])
        _, _, body = self.ask("GET", "/", cookie=cookie)
        self.assertIn("It didn't work.", body)
        self.assertIn("the hours are 1 to 168", body)
        # never without the token
        self.assertEqual(self.ask("POST", "/auto", {"csrf": "x", "every": "6"}, cookie)[0], 403)
        self.assertEqual(self.asked, [])

    def test_a_restart(self):
        cookie = self.sign_in()
        csrf = self.csrf(cookie, "/s/web")
        del self.asked[:]
        self.assertEqual(self.ask("POST", "/s/web", {"csrf": csrf, "do": "restart"}, cookie)[0], 303)
        self.assertEqual([(r["do"], r["key"]) for r in self.asked], [("restart", "web")])

    def test_no_change_without_the_token_or_from_elsewhere(self):
        cookie = self.sign_in()
        csrf = self.csrf(cookie, "/s/web")
        del self.asked[:]
        form = {"do": "restart"}
        self.assertEqual(self.ask("POST", "/s/web", form)[0], 403)                          # no session
        self.assertEqual(self.ask("POST", "/s/web", form, cookie)[0], 403)                  # no token
        self.assertEqual(self.ask("POST", "/s/web", dict(form, csrf="x" + csrf), cookie)[0], 403)
        self.assertEqual(self.ask("POST", "/s/web", dict(form, csrf=csrf), cookie,
                                  origin="https://evil.example")[0], 400)
        self.assertEqual(self.ask("POST", "/s/web", {"csrf": csrf, "do": "set", "allow": "$(reboot)"},
                                  cookie)[0], 303)                  # (refused before it's asked)
        self.assertEqual(self.asked, [])
        _, _, body = self.ask("GET", "/s/web", cookie=cookie)
        self.assertIn("It didn't work", body)

    def test_sign_out(self):
        cookie = self.sign_in()
        csrf = self.csrf(cookie)
        self.assertEqual(self.ask("POST", "/logout", {"csrf": csrf}, cookie)[0], 303)
        self.assertEqual(self.ask("GET", "/s/web", cookie=cookie)[0], 303)

    def test_not_from_elsewhere(self):
        dashgate.Config.allow = ["192.168.1.40"]
        import ssl
        with self.assertRaises((ssl.SSLError, ConnectionError, http.client.HTTPException, OSError)):
            self.ask("GET", "/")

    def test_the_overview_has_configure(self):
        """Configure, on the overview: the admin pages in a window of their
        own; without them, how to turn them on"""
        d = {"gateway": {"address": "192.168.1.50", "admin_port": 8889}}
        self.assertEqual(dashgate.part_admin(d), '<a class="btn" href="https://192.168.1.50:8889/" target="_blank" '
                                                 'rel="noopener noreferrer">Configure</a>')
        self.assertEqual(dashgate.part_admin({"gateway": {"address": "x", "admin_port": None}}),
                         '<a class="btn" href="/configure">Configure</a>')
        self.assertIn("sudo aera-gateway install dash --password", dashgate.CONFIGURE)


if __name__ == "__main__":
    unittest.main()
