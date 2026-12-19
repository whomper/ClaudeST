# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""webgatecare.py: the browser's disk kept small (decided 19 Dec 2026)."""
import os
import tempfile
import unittest

import webgatecare as wc


def put(root, path, size):
    p = os.path.join(root, path)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(b"x" * size)
    return p


class SweepTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.home = os.path.join(self.tmp.name, "webgate")
        self.profile = os.path.join(self.home, "browser")
        for p in ("Default/Cookies", "Default/Login Data", "Default/Local Storage/leveldb/1", "Default/Preferences"):
            put(self.profile, p, 100)

    def exists(self, p):
        return os.path.exists(os.path.join(self.profile, p))

    def test_what_the_browser_rebuilds_goes_the_signins_stay(self):
        put(self.profile, "Default/Cache/Cache_Data/f_1", 5000)
        put(self.profile, "Default/Code Cache/js/a", 3000)
        put(self.profile, "Default/Service Worker/CacheStorage/x/y", 4000)
        put(self.profile, "Default/Service Worker/Database/z", 100)
        put(self.profile, "Crashpad/reports/dump.dmp", 9000)
        put(self.profile, "BrowserMetrics-1.pma", 2000)
        put(self.profile, "Default/IndexedDB/site/1", 7000)
        put(self.home, "Downloads/big.iso", 20000)
        put(self.home, ".cache/fontconfig/a", 300)
        # a crash loop's leavings: a metrics file a start under the profile, the crash reports under HOME/.config
        for i in range(3):
            put(self.profile, "BrowserMetrics/BrowserMetrics-%d.pma" % i, 4 << 20)
        put(self.home, ".config/chromium/Crash Reports/pending/x.dmp", 1 << 20)
        put(self.home, ".config/systemd/user/webgate-browser.service", 100)        # (the snap's unit: stays)
        rebuilt, storage, left = wc.sweep(self.profile, self.home)
        self.assertEqual(rebuilt, 5000 + 3000 + 4000 + 9000 + 2000 + 20000 + 300 + (12 << 20) + (1 << 20))
        self.assertFalse(os.path.exists(os.path.join(self.home, ".config/chromium/Crash Reports")))
        self.assertTrue(os.path.exists(os.path.join(self.home, ".config/systemd/user/webgate-browser.service")))
        self.assertEqual(storage, 0)                               # (under the cap: a site's storage stays)
        for p in ("Default/Cache", "Default/Code Cache", "Default/Service Worker/CacheStorage", "Crashpad/reports",
                  "BrowserMetrics-1.pma"):
            self.assertFalse(self.exists(p), p)
        self.assertFalse(os.path.exists(os.path.join(self.home, "Downloads")))
        for p in ("Default/Cookies", "Default/Login Data", "Default/Local Storage/leveldb/1", "Default/Preferences",
                  "Default/IndexedDB/site/1", "Default/Service Worker/Database/z"):
            self.assertTrue(self.exists(p), p)
        self.assertEqual(left, size := wc.size_of(self.profile))
        self.assertGreater(size, 0)

    def test_over_the_cap_a_sites_storage_goes_too(self):
        put(self.profile, "Default/IndexedDB/site/1", 2 << 20)
        put(self.profile, "Default/File System/f", 1 << 20)
        put(self.profile, "Default/Service Worker/Database/z", 1 << 20)
        rebuilt, storage, left = wc.sweep(self.profile, self.home, cap_mb=1)
        self.assertEqual(storage, (2 << 20) + (1 << 20) + (1 << 20))
        self.assertFalse(self.exists("Default/IndexedDB"))
        self.assertFalse(self.exists("Default/Service Worker"))
        for p in ("Default/Cookies", "Default/Login Data", "Default/Local Storage/leveldb/1"):
            self.assertTrue(self.exists(p), p)
        self.assertLess(left, 1 << 20)

    def test_nothing_where_there_is_no_profile_or_it_is_the_home(self):
        self.assertEqual(wc.sweep(os.path.join(self.tmp.name, "none"), self.home), (0, 0, 0))
        put(self.home, "Downloads/keep", 10)
        self.assertEqual(wc.sweep(self.home, self.home), (0, 0, 0))
        self.assertTrue(os.path.exists(os.path.join(self.home, "Downloads/keep")))

    def test_a_link_is_unlinked_never_followed(self):
        other = os.path.join(self.tmp.name, "elsewhere")
        put(other, "precious", 50)
        os.makedirs(self.profile + "/Default", exist_ok=True)
        os.symlink(other, self.profile + "/Default/Cache")
        wc.sweep(self.profile, self.home)
        self.assertFalse(os.path.lexists(self.profile + "/Default/Cache"))
        self.assertTrue(os.path.exists(os.path.join(other, "precious")))

    def test_hard_links_counted_once(self):
        a = put(self.tmp.name, "d/a", 1000)
        os.link(a, os.path.join(self.tmp.name, "d/b"))
        self.assertEqual(wc.size_of(os.path.join(self.tmp.name, "d")), 1000)


class DailyTest(unittest.TestCase):
    def test_restarted_when_no_atari_is_there(self):
        runs = []
        wc.connected = lambda port: False
        self.assertTrue(wc.daily(8280, "webgate-browser", run=lambda cmd, check: runs.append(cmd)))
        # (one that gave up after its start limit is reset first, and tried again)
        self.assertEqual(runs, [["systemctl", "reset-failed", "webgate-browser.service"],
                                ["systemctl", "restart", "webgate-browser.service"]])
        runs.clear()
        wc.daily(8280, "webgate-browser", "webgate", run=lambda cmd, check: runs.append(cmd))
        self.assertEqual(runs, [["systemctl", "--user", "-M", "webgate@", "reset-failed", "webgate-browser.service"],
                                ["systemctl", "--user", "-M", "webgate@", "restart", "webgate-browser.service"]])

    def test_left_for_tomorrow_when_one_is_connected(self):
        runs = []
        wc.connected = lambda port: True
        self.assertFalse(wc.daily(8280, "webgate-browser", run=lambda cmd, check: runs.append(cmd)))
        self.assertEqual(runs, [])

    def test_connected_reads_the_kernels_table(self):
        import io
        from unittest import mock
        head = "  sl  local_address rem_address   st\n"
        row = "   0: 00000000:%04X %s:C822 01 0 0 0\n"
        tcp = head + row % (8280, "0100007F") + row % (8280, "3C01A8C0") + row % (8180, "3D01A8C0")
        real = open

        def fake(path, *a, **k):
            if path == "/proc/net/tcp":
                return io.StringIO(tcp)
            if path == "/proc/net/tcp6":
                return io.StringIO(head)
            return real(path, *a, **k)
        with mock.patch("builtins.open", fake):
            self.assertTrue(wc.connected(8280))                       # (192.168.1.60)
            self.assertFalse(wc.connected(8999))
            tcp = head + row % (8280, "0100007F")
            self.assertFalse(wc.connected(8280))                      # (loopback alone)


if __name__ == "__main__":
    unittest.main()
