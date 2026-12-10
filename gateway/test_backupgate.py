# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""backupgate's tests: the service on a port of its own over a store in a
temporary folder, and EBackup's requests made with http.client as the
Atari makes them. Run beside aeragate.py (AERA-Gateway's gateway/, or
EBackup's gate/ with gateway/ beside it):

    python3 -m unittest discover -s gate -p 'test_*.py'
"""

import http.client
import os
import shutil
import sys
import tempfile
import threading
import unittest
import zlib
from http.server import ThreadingHTTPServer
from urllib.parse import quote

HERE = os.path.dirname(os.path.abspath(__file__))
for d in (HERE, os.path.join(HERE, "..", "gateway")):
    if os.path.exists(os.path.join(d, "aeragate.py")):
        sys.path.insert(0, d)
        break
sys.path.insert(0, HERE)

import aeragate      # noqa: E402
import backupgate    # noqa: E402

LOG = []


def setUpModule():
    # (only while these tests run: the other gateways' tests read aeragate's own log)
    global _saved
    _saved = aeragate.DASH_SOCKET, aeragate.say
    aeragate.DASH_SOCKET = ""
    aeragate.say = lambda *w: LOG.append(" ".join(str(x) for x in w))


def tearDownModule():
    aeragate.DASH_SOCKET, aeragate.say = _saved


def q(**kw):
    return "&".join("%s=%s" % (k, quote(str(v), safe="", encoding="latin-1")) for k, v in kw.items())


class Gate(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.store = tempfile.mkdtemp(prefix="backupgate-")
        backupgate.Config.store = cls.store
        backupgate.Config.reserve = 0
        backupgate.Config.allow = []
        cls.srv = ThreadingHTTPServer(("127.0.0.1", 0), backupgate.Handler)
        cls.srv.daemon_threads = True
        cls.port = cls.srv.server_address[1]
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        shutil.rmtree(cls.store, ignore_errors=True)

    def setUp(self):
        self.c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        LOG.clear()
        backupgate.Config.allow = []

    def tearDown(self):
        self.c.close()

    def req(self, method, path, body=None, headers=None):
        self.c.request(method, path, body=body, headers=headers or {})
        r = self.c.getresponse()
        return r.status, r.read(), r

    def put_file(self, a, s, p, data, date=0x5588, tm=0x9000, attr=0x20, piece=8192, crc=None):
        """a file sent as EBackup sends it: pieces, the last with its CRC"""
        off = 0
        while True:
            b = data[off:off + piece]
            last = off + len(b) >= len(data)
            args = dict(a=a, s=s, p=p, off=off, size=len(data), date=date, time=tm, attr=attr)
            if last:
                args["crc"] = "%08x" % (crc if crc is not None else zlib.crc32(data) & 0xFFFFFFFF)
            st, out, _ = self.req("POST", "/v1/put?" + q(**args), b)
            if last or st != 200:
                return st, out
            off += len(b)

    def backup(self, a, s, files, keep=5, send=None):
        """a whole backup: begin, the files that changed, the list, commit"""
        st, out, _ = self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        self.assertEqual(st, 200, out)
        for p, (data, date, tm) in files.items():
            if send is None or p in send:
                st, out = self.put_file(a, s, p, data, date, tm)
                self.assertEqual((st, out), (200, b"safe\n"))
        lst = "".join("%d\t%d\t%d\t%d\t%s\n" % (len(d), date, tm, 0x20, p) for p, (d, date, tm) in files.items())
        st, out, _ = self.req("POST", "/v1/list?" + q(a=a, s=s, first=1), lst.encode("latin-1"))
        self.assertEqual(st, 200, out)
        return self.req("POST", "/v1/commit?" + q(a=a, s=s, keep=keep), b"")

    def manifest(self, a, s, v=None):
        args = dict(a=a, s=s)
        if v:
            args["v"] = v
        st, out, _ = self.req("GET", "/v1/manifest?" + q(**args))
        self.assertEqual(st, 200, out)
        lines = out.decode("latin-1").splitlines()
        files = {}
        for l in lines[1:]:
            e = l.split("\t", 5)
            files[e[5]] = (int(e[0]), int(e[1]), int(e[2]), int(e[3]), int(e[4], 16))
        return lines[0], files

    def versions(self, a, s):
        st, out, _ = self.req("GET", "/v1/versions?" + q(a=a, s=s))
        self.assertEqual(st, 200)
        return [l.split("\t")[0] for l in out.decode().splitlines()]

    # the cases

    def test_running(self):
        st, out, _ = self.req("GET", "/v1/")
        self.assertEqual(st, 200)
        self.assertIn(b"backupgate", out)

    def test_new_set_has_an_empty_manifest(self):
        head, files = self.manifest("Falcon", "Never")
        self.assertTrue(head.startswith("EBACKUP 1 - 0"))
        self.assertEqual(files, {})

    def test_backup_compare_and_restore(self):
        a, s = "Falcon", "Documents"
        big = os.urandom(70000)
        files = {"C:\\DOCS\\BUDGET.XLS": (big, 0x5588, 0x9000),
                 "C:\\DOCS\\NOTES.DOC": (b"notes", 0x5582, 0x1000),
                 "C:\\DOCS\\EMPTY.TXT": (b"", 0x5582, 0x1000),
                 "D:\\LETTERS\\L\xe9TTRE.TXT": (b"caf\x82", 0x5582, 0x1000)}
        st, out, _ = self.backup(a, s, files)
        self.assertEqual(st, 200, out)
        v, n, size = out.decode().split()
        self.assertEqual(int(n), 4)
        self.assertEqual(int(size), 70009)
        head, man = self.manifest(a, s)
        self.assertTrue(head.startswith("EBACKUP 1 %s 4" % v))
        self.assertEqual(man["C:\\DOCS\\BUDGET.XLS"], (70000, 0x5588, 0x9000, 0, zlib.crc32(big)))
        self.assertIn("D:\\LETTERS\\L\xe9TTRE.TXT", man)     # the Atari's bytes, kept as they came
        # the archive bit is not kept: it is the Atari's "changed" mark
        self.assertTrue(all(e[3] & 0x20 == 0 for e in man.values()))
        # a whole file, then a piece of it
        st, out, _ = self.req("GET", "/v1/file?" + q(a=a, s=s, v=v, p="C:\\DOCS\\BUDGET.XLS"))
        self.assertEqual((st, out), (200, big))
        st, out, r = self.req("GET", "/v1/file?" + q(a=a, s=s, v=v, p="C:\\DOCS\\BUDGET.XLS"),
                              headers={"Range": "bytes=65536-"})
        self.assertEqual((st, out), (206, big[65536:]))
        self.assertEqual(r.getheader("Content-Range"), "bytes 65536-69999/70000")
        st, out, _ = self.req("GET", "/v1/file?" + q(a=a, s=s, v=v, p="C:\\DOCS\\EMPTY.TXT"))
        self.assertEqual((st, out), (200, b""))
        # the log: who and how many, never a file's or a set's name
        self.assertTrue(any("backed up: 4 files" in l for l in LOG), LOG)
        self.assertFalse(any("BUDGET" in l or "Documents" in l for l in LOG), LOG)
        # and the pieces' times: how many, how long arriving, stored, and the wait for the Atari between them
        # (pieces of 8 KB: BUDGET.XLS in 9, NOTES.DOC, EMPTY.TXT and the letter in one each)
        self.assertTrue(any("the backup: 12 pieces, 68 KB: arriving " in l and "waiting for the Atari" in l
                            for l in LOG), LOG)

    def test_unchanged_files_are_shared_and_deleted_ones_kept(self):
        a, s = "ST", "Shared"
        one = {"C:\\A.TXT": (b"aaaa", 1, 1), "C:\\B.TXT": (b"bbbb", 1, 1), "C:\\GONE.TXT": (b"old", 1, 1)}
        st, out, _ = self.backup(a, s, one)
        self.assertEqual(st, 200, out)
        v1 = out.decode().split()[0]
        two = {"C:\\A.TXT": (b"aaaa", 1, 1), "C:\\B.TXT": (b"bbbbbb", 2, 2)}
        st, out, _ = self.backup(a, s, two, send={"C:\\B.TXT"})
        self.assertEqual(st, 200, out)
        v2 = out.decode().split()[0]
        self.assertGreater(v2, v1)
        d = os.path.join(self.store, a, s)
        i1 = os.stat(os.path.join(d, v1, "C", "A.TXT")).st_ino
        i2 = os.stat(os.path.join(d, v2, "C", "A.TXT")).st_ino
        self.assertEqual(i1, i2, "an unchanged file is one file in both versions")
        self.assertNotIn("C:\\GONE.TXT", self.manifest(a, s, v2)[1])
        self.assertIn("C:\\GONE.TXT", self.manifest(a, s, v1)[1])
        st, out, _ = self.req("GET", "/v1/file?" + q(a=a, s=s, v=v1, p="C:\\GONE.TXT"))
        self.assertEqual((st, out), (200, b"old"))

    def test_a_file_not_sent_and_not_in_the_last_version_is_missing(self):
        a, s = "TT", "Missing"
        files = {"C:\\NEW.TXT": (b"new", 1, 1), "C:\\SENT.TXT": (b"sent", 1, 1)}
        st, out, _ = self.backup(a, s, files, send={"C:\\SENT.TXT"})
        self.assertEqual(st, 409)
        self.assertEqual(out.decode("latin-1"), "missing 1\nC:\\NEW.TXT\n")
        # sent then, the same backup is committed
        self.assertEqual(self.put_file(a, s, "C:\\NEW.TXT", b"new", 1, 1), (200, b"safe\n"))
        st, out, _ = self.req("POST", "/v1/commit?" + q(a=a, s=s, keep=5), b"")
        self.assertEqual(st, 200, out)

    def test_a_changed_date_is_missing_too(self):
        a, s = "TT", "Dates"
        st, _, _ = self.backup(a, s, {"C:\\X.TXT": (b"x", 1, 1)})
        self.assertEqual(st, 200)
        st, out, _ = self.backup(a, s, {"C:\\X.TXT": (b"x", 1, 2)}, send=set())
        self.assertEqual((st, out), (409, b"missing 1\nC:\\X.TXT\n"))
        self.req("POST", "/v1/abort?" + q(a=a, s=s), b"")

    def test_versions_beyond_keep_go(self):
        a, s = "STE", "Keep"
        made = []
        for i in range(4):
            st, out, _ = self.backup(a, s, {"C:\\F.TXT": (b"v%d" % i, i, i)}, keep=2)
            self.assertEqual(st, 200, out)
            made.append(out.decode().split()[0])
        self.assertEqual(self.versions(a, s), [made[3], made[2]])
        self.assertEqual(len(set(made)), 4, "every version a name of its own, in order")
        self.assertEqual(made, sorted(made))

    def test_a_wrong_crc_is_refused_and_nothing_kept(self):
        a, s = "Falcon", "Crc"
        self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        st, out = self.put_file(a, s, "C:\\BAD.TXT", b"data", crc=0x12345678)
        self.assertEqual(st, 422)
        self.assertTrue(out.startswith(b"crc "))
        st, out, _ = self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        self.assertEqual(out, b"EBACKUP 1 partial 0\n")
        self.req("POST", "/v1/abort?" + q(a=a, s=s), b"")

    def test_a_backup_cut_short_has_its_times_said_at_the_next_begin(self):
        a, s = "Falcon", "Cut"
        self.assertEqual(self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")[0], 200)
        st, out, _ = self.req("POST", "/v1/put?" + q(a=a, s=s, p="C:\\X", off=0, size=20000, date=0, time=0,
                                                       attr=0), bytes(8192))
        self.assertEqual((st, out), (200, b"at 8192\n"))
        LOG.clear()
        self.assertEqual(self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")[0], 200)
        self.assertTrue(any("the backup before, cut short: 1 piece, 8 KB" in l for l in LOG), LOG)
        self.assertFalse(any("Cut" in l or "C:\\X" in l for l in LOG), LOG)

    def test_a_backup_cut_short_goes_on(self):
        a, s = "Falcon", "Resume"
        data = os.urandom(30000)
        self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        self.assertEqual(self.put_file(a, s, "C:\\DONE.TXT", b"done", 3, 4), (200, b"safe\n"))
        args = dict(a=a, s=s, p="C:\\HALF.BIN", size=len(data), date=1, time=1, attr=0)
        st, out, _ = self.req("POST", "/v1/put?" + q(off=0, **args), data[:8192])
        self.assertEqual((st, out), (200, b"at 8192\n"))
        # the Atari comes back: begin says what is safe, a put at the wrong place says where to go on
        st, out, _ = self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        self.assertEqual(out.decode("latin-1"),
                         "EBACKUP 1 partial 1\n4\t3\t4\t0\t%08x\tC:\\DONE.TXT\n" % zlib.crc32(b"done"))
        st, out, _ = self.req("POST", "/v1/put?" + q(off=16384, **args), data[16384:24576])
        self.assertEqual((st, out), (409, b"at 8192\n"))
        st, out, _ = self.req("POST", "/v1/put?" + q(off=8192, **args), data[8192:])
        self.assertEqual(st, 400)       # no crc on the last piece
        self.assertEqual(self.put_file(a, s, "C:\\HALF.BIN", data, 1, 1, 0), (200, b"safe\n"))
        self.req("POST", "/v1/abort?" + q(a=a, s=s), b"")

    def test_answers_go_out_at_once(self):
        """each answer whole and at once (TCP_NODELAY, one write): a client that delays its ACKs, as STinG may, and
        sends each request in one write, waited Linux's 40 ms delayed ACK on every piece while backupgate wrote
        the headers and the body apart with Nagle on (9 Dec 2026)"""
        import socket
        import time
        self.assertTrue(backupgate.Handler.disable_nagle_algorithm)
        s = socket.create_connection(("127.0.0.1", self.port), timeout=10)
        quick = getattr(socket, "TCP_QUICKACK", None)
        f = s.makefile("rb")

        def post(path, body):
            if quick is not None:
                s.setsockopt(socket.IPPROTO_TCP, quick, 0)      # ACKs delayed, as a slow stack's
            s.sendall(b"POST %s HTTP/1.1\r\nHost: x\r\nContent-Length: %d\r\n\r\n%s"
                      % (path.encode(), len(body), body))
            status = int(f.readline().split()[1])
            n = 0
            while True:
                line = f.readline()
                if line in (b"\r\n", b""):
                    break
                if line.lower().startswith(b"content-length:"):
                    n = int(line.split(b":")[1])
            return status, f.read(n)

        try:
            self.assertEqual(post("/v1/begin?" + q(a="Fast", s="Big"), b"")[0], 200)
            piece, n = bytes(32768), 20
            t = time.time()
            for i in range(n):
                st, out = post("/v1/put?" + q(a="Fast", s="Big", p="C:\\BIG.DAT", off=i * len(piece),
                                              size=(n + 1) * len(piece), date=0, time=0, attr=0), piece)
                self.assertEqual((st, out), (200, b"at %d\n" % ((i + 1) * len(piece))))
            ms = (time.time() - t) * 1000 / n
        finally:
            f.close()
            s.close()
        # with Nagle on it was 40 ms or more a piece; now a few
        self.assertLess(ms, 20, "%.1f ms a piece" % ms)

    def test_paths_and_names_are_checked(self):
        bad = ["..\\X", "C:\\..\\X", "C:\\A\\..\\..\\X", "C:\\", "C:X", "C:\\A\\\\B", "C:\\A/B", "1:\\X",
               "C:\\A\x01B", "C:\\."]
        self.req("POST", "/v1/begin?" + q(a="Falcon", s="Paths"), b"")
        for p in bad:
            st, out = self.put_file("Falcon", "Paths", p, b"x")
            self.assertEqual(st, 400, p)
        for a in ["..", ".hidden", "a/b", "a\\b", "", "x" * 33, " lead"]:
            st, _, _ = self.req("POST", "/v1/begin?" + q(a=a, s="S"), b"")
            self.assertEqual(st, 400, a)
            st, _, _ = self.req("POST", "/v1/begin?" + q(a="A", s=a), b"")
            self.assertEqual(st, 400, a)
        st, _, _ = self.req("GET", "/v1/manifest?" + q(a="Falcon", s="Paths", v="../../etc"))
        self.assertEqual(st, 404)
        self.req("POST", "/v1/abort?" + q(a="Falcon", s="Paths"), b"")
        for root, dirs, files in os.walk(self.store):
            self.assertTrue(os.path.realpath(root).startswith(os.path.realpath(self.store)))

    def test_bodies_are_bounded(self):
        st, _, _ = self.req("POST", "/v1/list?" + q(a="A", s="S"), b"x" * 10,
                            headers={"Content-Length": str(backupgate.LIST_MAX + 1)})
        self.assertEqual(st, 413)
        self.c.close()
        self.c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        st, _, _ = self.req("POST", "/v1/put?" + q(a="A", s="S", p="C:\\X", off=0, size=1, date=0, time=0, attr=0),
                            b"too long")
        self.assertIn(st, (400, 409))

    def test_history_and_counts(self):
        a, s = "Falcon", "History"
        st, out, _ = self.backup(a, s, {"C:\\F.TXT": (b"one", 1, 1), "C:\\G.TXT": (b"g", 1, 1)})
        v1 = out.decode().split()[0]
        st, out, _ = self.backup(a, s, {"C:\\F.TXT": (b"two!", 2, 2), "C:\\G.TXT": (b"g", 1, 1)},
                                 send={"C:\\F.TXT"})
        v2 = out.decode().split()[0]
        st, out, _ = self.backup(a, s, {"C:\\F.TXT": (b"two!", 2, 2)}, send=set())
        v3 = out.decode().split()[0]
        st, out, _ = self.req("GET", "/v1/history?" + q(a=a, s=s, p="C:\\F.TXT"))
        rows = [l.split("\t") for l in out.decode().splitlines()]
        self.assertEqual([r[0] for r in rows], [v3, v2, v1])
        self.assertEqual([(r[1], r[2]) for r in rows], [("4", "2"), ("4", "2"), ("3", "1")])
        self.assertEqual(rows[2][4], "%08x" % zlib.crc32(b"one"))
        st, out, _ = self.req("GET", "/v1/counts?" + q(a=a, s=s))
        self.assertEqual(out.decode("latin-1"), "3\tC:\\F.TXT\n2\tC:\\G.TXT\n")
        st, out, _ = self.req("GET", "/v1/history?" + q(a=a, s=s, p="C:\\NONE"))
        self.assertEqual((st, out), (200, b""))

    def test_the_list_of_ataris_and_sets(self):
        self.backup("Mega STE", "Boot disk", {"C:\\AUTO\\X.PRG": (b"prg", 1, 1)})
        st, out, _ = self.req("GET", "/v1/ataris")
        self.assertEqual(st, 200)
        rows = [l.split("\t") for l in out.decode("latin-1").splitlines()]
        self.assertIn(("Mega STE", "Boot disk"), [(r[0], r[1]) for r in rows])
        st, out, _ = self.req("GET", "/v1/sets?" + q(a="Mega STE"))
        self.assertEqual(out.decode().split("\t")[:2], ["Boot disk", "1"])

    def test_an_address_not_allowed_is_refused(self):
        backupgate.Config.allow = ["192.168.1.60"]
        st, out, _ = self.req("GET", "/v1/")
        self.assertEqual(st, 403)

    def test_a_disk_shared_with_others_is_never_filled(self):
        a, s = "Falcon", "Reserve"
        self.req("POST", "/v1/begin?" + q(a=a, s=s), b"")
        keep = backupgate.Config.reserve
        try:
            backupgate.Config.reserve = backupgate.free_bytes() - 1000   # 1000 bytes left for backups
            self.assertEqual(self.put_file(a, s, "C:\\SMALL.TXT", b"x" * 500), (200, b"safe\n"))
            st, out = self.put_file(a, s, "C:\\BIG.BIN", b"x" * 5000)
            self.assertEqual(st, 507)
            self.assertIn(b"full", out)
        finally:
            backupgate.Config.reserve = keep
        self.req("POST", "/v1/abort?" + q(a=a, s=s), b"")
        self.assertFalse(os.path.exists(os.path.join(self.store, a, s, ".partial")))

    def test_the_store_comes_from_the_command_line(self):
        with self.assertRaises(SystemExit):
            backupgate.parser().parse_args([])
        self.assertEqual(backupgate.parser().parse_args(["--store", "/x"]).port, 8980)

    def test_the_store_needs_hard_links(self):
        self.assertTrue(backupgate.links_ok(self.store))


if __name__ == "__main__":
    unittest.main()
