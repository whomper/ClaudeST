# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The Library (eftpgate --library; EPDF's docs/LIBRARY.md): logging in,
the listings and their facts, what stays inside ROOT, searching, the
variant and PREPARE with its 112 lines, storing with BASE, moving, the
trash and SITE EDIT, through a real eftpgate over FTP. aerapdf, pdftext and
pdfedit are stand-ins that note how they were run."""

import argparse
import contextlib
import ftplib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import unittest.mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import eftpgate  # noqa: E402
import library  # noqa: E402
import test_word  # noqa: E402

# the stand-ins: a "PDF" here is %PDF- and lines "TITLE: ..." and "PAGE: ..."
PDFTEXT = r'''#!/usr/bin/env python3
import sys
data = open(sys.argv[2], "rb").read().decode("utf-8", "replace")
if "LOCKED: " in data:
    sys.stderr.write("pdftext: encrypted: needs a password\n")      # (a protected PDF, as EPDF's pdftext)
    sys.exit(5)
pages = [l[6:] for l in data.splitlines() if l.startswith("PAGE: ")]
title = next((l[7:] for l in data.splitlines() if l.startswith("TITLE: ")), "")
kind = "master-pages" if "/Original" in data else "optimised" if "/AERA" in data else "master"
sys.stdout.write("pages %d kind %s title %s\n" % (len(pages), kind, title) + "".join("\f" + p for p in pages))
'''
AERAPDF = r'''#!/usr/bin/env python3
import json, os, sys, time
a = sys.argv[1:]
if "--keep-password" in a:
    # EPDF 2.61's aerapdf with LIB_AERAPDF=--keeps; an older one refuses it
    if "--keeps" not in os.environ.get("LIB_AERAPDF", ""):
        sys.stderr.write("econvert: --keep-password?\n")
        sys.exit(2)
    if "--password-fd" not in a:
        sys.stderr.write("econvert: --keep-password needs --password-fd\n")
        sys.exit(2)
with open(os.environ["LIB_RUNS"], "a") as f:
    f.write(json.dumps(a) + "\n")
for n in (250, 500, 1000):
    sys.stderr.write("progress %d 1000\n" % n)
    sys.stderr.flush()
    time.sleep(0.6)
if "--fail" in os.environ.get("LIB_AERAPDF", ""):
    sys.stderr.write("damaged: no page tree\n")
    sys.exit(1)
src, dst = a[-2], a[-1]
data = open(src, "rb").read()
if "--password-fd" in a and b"OLD" in data:
    sys.stderr.write("econvert: %s?\n" % src)     # (an aerapdf before --password-fd)
    sys.exit(2)
if b"LOCKED: " in data:
    # a protected PDF: its password after LOCKED:, through --password-fd only
    want = data.split(b"LOCKED: ", 1)[1].split(b"\n", 1)[0]
    got = None
    if "--password-fd" in a:
        fd = int(a[a.index("--password-fd") + 1])
        got = b""
        while True:
            b = os.read(fd, 384)
            if not b:
                break
            got += b
        seen = open("/proc/self/cmdline", "rb").read() + open("/proc/self/environ", "rb").read()
        if got and got in seen:
            sys.stderr.write("the password was in sight\n")
            sys.exit(9)
    if got != want:
        sys.stderr.write("needs a password\n")
        sys.exit(5)
open(dst, "wb").write(open(src, "rb").read() + b"\nVARIANT " + " ".join(a[3:-2]).encode())
'''
PDFEDIT = r'''#!/usr/bin/env python3
import os, sys
out, rest = sys.argv[1], sys.argv[2:]
lines = ["%PDF-1.4", "TITLE: edited"]
for i in range(0, len(rest), 2):
    lines.append("PAGE: from %s %s" % (os.path.basename(rest[i]), rest[i + 1]))
open(out, "w").write("\n".join(lines) + "\n")
'''


def pdf(*pages, title="", extra=""):
    return ("%PDF-1.4\n" + ("TITLE: %s\n" % title if title else "") + "".join("PAGE: %s\n" % p for p in pages)
            + extra).encode()


class LibraryTest(unittest.TestCase):
    def setUp(self):
        settle = unittest.mock.patch.object(library, "SETTLE", 0)     # (a file just put here is whole)
        settle.start()
        self.addCleanup(settle.stop)
        self.d = tempfile.mkdtemp(prefix="library-test.")
        self.addCleanup(shutil.rmtree, self.d, True)
        self.root = os.path.join(self.d, "root")
        self.state = os.path.join(self.d, "state")
        tools = os.path.join(self.d, "tools")
        for p in (self.root, self.state, tools):
            os.makedirs(p)
        for name, text in (("pdftext", PDFTEXT), ("aerapdf", AERAPDF), ("pdfedit", PDFEDIT)):
            with open(os.path.join(tools, name), "w") as f:
                f.write(text)
            os.chmod(os.path.join(tools, name), 0o755)
        self.runs = os.path.join(self.d, "runs")
        os.environ["LIB_RUNS"] = self.runs
        os.environ.pop("LIB_AERAPDF", None)
        os.makedirs(os.path.join(self.root, "Manuals"))
        self.put("Manuals/Atari ST Internals.pdf", pdf("the blitter chip", "the sound chip yamaha", title="Internals"))
        self.put("Manuals/Profibuch.pdf", pdf("ein Buch", "the GEMDOS calls"))
        self.put("Letter.pdf", pdf("dear friend"))
        self.tools = tools
        self.start()

    def start(self, **kw):
        pwfile = None
        if kw.get("password"):
            import dashadmin
            pwfile = os.path.join(self.d, "library-password")
            with open(pwfile, "w") as f:
                f.write(dashadmin.hash_password(kw["password"], iterations=100000) + "\n")
        a = argparse.Namespace(allow=None, allow_local=False, state=self.state, pasv_ports=None, cafile=None,
                               library=self.root, library_password_file=pwfile,
                               library_other=kw.get("other", "keep"), library_cache_mb=kw.get("cache_mb", 1024),
                               aerapdf=os.path.join(self.tools, "aerapdf"), pdftext=os.path.join(self.tools, "pdftext"),
                               pdfedit=os.path.join(self.tools, "pdfedit"), pdf_fonts=self.d,
                               word_socket=os.path.join(self.d, "word.sock"),
                               word_socket_bg=os.path.join(self.d, "word-bg.sock"))
        if getattr(self, "srv", None):
            self.srv.shutdown()
            self.srv.server_close()
        self.srv = eftpgate.Server(("127.0.0.1", 0), eftpgate.Session)
        self.srv.cfg = eftpgate.Config(a)
        self.lib = self.srv.cfg.library
        self.lib.scan()
        self.lib.index_waiting()        # (the background indexer's work, done here)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.addCleanup(self.srv.server_close)
        self.addCleanup(self.srv.shutdown)

    def put(self, rel, data):
        p = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)

    def ftp(self, user="library", password="x"):
        f = ftplib.FTP()
        f.connect("127.0.0.1", self.srv.server_address[1], timeout=20)
        f.login(user, password)
        self.addCleanup(f.close)
        return f

    def ask(self, f, cmd):
        """a command whose 112 lines come before its answer: (the 112s, the answer)"""
        f.putcmd(cmd)
        prelim = []
        while True:
            r = f.getline()
            if r.startswith("112 "):
                prelim.append(r)
                continue
            return prelim, r

    def get(self, f, cmd):
        out = io.BytesIO()
        f.retrbinary(cmd, out.write)
        return out.getvalue()

    def lines(self, f, cmd):
        out = []
        resp = f.retrlines(cmd, out.append)
        return out, resp

    def store(self, f, path, data, base=None):
        if base is not None:
            f.sendcmd("SITE BASE %s" % base)
        return f.storbinary("STOR " + path, io.BytesIO(data))

    def aerapdf_runs(self):
        try:
            with open(self.runs) as f:
                return [json.loads(l) for l in f]
        except OSError:
            return []

    # ---- logging in
    def test_login(self):
        f = ftplib.FTP()
        f.connect("127.0.0.1", self.srv.server_address[1], timeout=20)
        self.addCleanup(f.close)
        self.assertTrue(f.sendcmd("USER LiBrArY").startswith("331"))
        self.assertEqual(f.sendcmd("PASS anything"), "230 the Library: 3 documents")
        self.assertEqual(f.pwd(), "/")

    def test_login_isnt_kept_waiting(self):
        """the 230 doesn't wait on a big tree's check (common's client waits
        60 s): the check goes on behind, and one document reads as one"""
        for p in ("Manuals/Atari ST Internals.pdf", "Manuals/Profibuch.pdf"):
            os.unlink(os.path.join(self.root, p))
        self.lib.scanned = 0.0
        self.assertEqual(self.ftp().lastresp, "230")
        self.assertEqual(self.lib.count(), 1)
        f = ftplib.FTP()
        f.connect("127.0.0.1", self.srv.server_address[1], timeout=20)
        self.addCleanup(f.close)
        f.sendcmd("USER library")
        self.assertEqual(f.sendcmd("PASS x"), "230 the Library: 1 document")
        # a slow walk: the login answers after LOGIN_WAIT, and the check ends behind it
        self.lib.scanned = 0.0
        walk, go = self.lib.walk, threading.Event()

        def slow(*a):
            go.wait(20)
            return walk(*a)
        self.lib.walk = slow
        self.addCleanup(go.set)
        old = library.LOGIN_WAIT
        library.LOGIN_WAIT = 0.2
        self.addCleanup(setattr, library, "LOGIN_WAIT", old)
        self.put("New.pdf", pdf("new"))
        t = time.time()
        f2 = self.ftp()
        self.assertLess(time.time() - t, 5)
        self.assertIn(self.store(f2, "/Stored.pdf", pdf("stored"))[:3], ("226",))
        go.set()
        for _ in range(100):
            if self.lib.doc("/New.pdf"):
                break
            time.sleep(0.05)
        self.assertIsNotNone(self.lib.doc("/New.pdf"))
        # what was stored while the walk went on stands, at its version
        d = self.lib.doc("/Stored.pdf")
        self.assertIsNotNone(d)
        self.assertEqual(d["version"], 1)

    def test_password_and_no_library(self):
        self.start(password="tea at four")
        with self.assertRaises(ftplib.error_perm) as e:
            self.ftp(password="wrong")
        self.assertIn("not the Library's password", str(e.exception))
        self.ftp(password="tea at four")
        # a Gateway without --library
        srv = eftpgate.Server(("127.0.0.1", 0), eftpgate.Session)
        srv.cfg = eftpgate.Config(argparse.Namespace(allow=None, allow_local=False, state=self.state, pasv_ports=None,
                                                     cafile=None))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)
        f = ftplib.FTP()
        f.connect("127.0.0.1", srv.server_address[1], timeout=20)
        self.addCleanup(f.close)
        with self.assertRaises(ftplib.error_perm) as e:
            f.login("library", "x")
        self.assertIn("isn't set up", str(e.exception))

    def test_a_relayed_login_is_as_before(self):
        f = ftplib.FTP()
        f.connect("127.0.0.1", self.srv.server_address[1], timeout=20)
        self.addCleanup(f.close)
        with self.assertRaises(ftplib.error_perm) as e:
            f.login("librarian", "x")             # (a bare word that isn't "library")
        self.assertIn("log in as sftp:user@host", str(e.exception))

    def test_feat_without_mfmt(self):
        f = self.ftp()
        feat = f.sendcmd("FEAT")
        self.assertIn("AERA.id", feat)
        self.assertNotIn("MFMT", feat)
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("MFMT 20260101000000 Letter.pdf")

    # ---- listings and what stays inside
    def test_listing(self):
        os.makedirs(os.path.join(self.root, "aaa folder"))
        self.put("Manuals/bad\nname.pdf", pdf("x"))
        os.symlink("/etc", os.path.join(self.root, "out"))
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /")
        names = [r.split("; ", 1)[1] for r in rows]
        self.assertEqual(names, ["aaa folder", "Manuals", "Letter.pdf"])      # (folders first, .aera and the link not)
        rows, _ = self.lines(f, "MLSD /Manuals")
        self.assertEqual([r.split("; ", 1)[1] for r in rows], ["Atari ST Internals.pdf", "Profibuch.pdf"])
        d = self.lib.doc("/Manuals/Atari ST Internals.pdf")
        self.assertIn("AERA.id=%d;AERA.ver=1;AERA.pages=2;" % d["id"], rows[0])
        f.sendcmd("SITE SORT size desc")
        rows, _ = self.lines(f, "MLSD /Manuals")
        self.assertEqual(rows[0].split("; ", 1)[1], "Atari ST Internals.pdf")
        self.assertTrue(f.sendcmd("MLST /Letter.pdf").startswith("250"))
        self.assertEqual(f.size("/Letter.pdf"), len(pdf("dear friend")))

    def test_names_with_spaces(self):
        """a folder whose name has a space, or ends in one, listed and then
        opened (4 Dec 2026: MLSD took only its first word, and every command
        dropped a name's last spaces): only the line end isn't the name's"""
        os.makedirs(os.path.join(self.root, "Trips", "Photos only"))
        self.put("Trips/Photos only/p.heic", b"not a document")
        self.put("Trailing /In it.pdf", pdf("trailing"))
        self.lib.scan()
        self.lib.index_waiting()
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /Trips")
        self.assertEqual([r.split("; ", 1)[1] for r in rows], ["Photos only"])
        rows, resp = self.lines(f, "MLSD /Trips/Photos only")
        self.assertEqual(([r.split("; ", 1)[1] for r in rows], resp[:3]), (["p.heic"], "226"))
        names, _ = self.lines(f, "NLST /Trips/Photos only")
        self.assertEqual(names, ["p.heic"])
        lines, _ = self.lines(f, "LIST -la /Trips/Photos only")         # (LIST's flags, then the path whole)
        self.assertTrue(lines[0].endswith(" p.heic"), lines)
        rows, _ = self.lines(f, "MLSD /")
        self.assertIn("Trailing ", [r.split("; ", 1)[1] for r in rows])
        rows, _ = self.lines(f, "MLSD /Trailing ")
        self.assertEqual([r.split("; ", 1)[1] for r in rows], ["In it.pdf"])
        with self.assertRaises(ftplib.error_perm):
            self.lines(f, "MLSD /Trailing")                               # (another name)
        f.cwd("/Trailing ")
        self.assertEqual(f.pwd(), "/Trailing ")
        rows, _ = self.lines(f, "MLSD")
        self.assertEqual([r.split("; ", 1)[1] for r in rows], ["In it.pdf"])
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Trailing /In it.pdf")
        self.assertTrue(final.startswith("200 ready"), final)
        self.assertIn(b"PAGE: trailing", self.get(f, "RETR /Trailing /In it.pdf"))
        f.sendcmd("SITE VARIANT RESET")
        self.assertTrue(self.store(f, "/Trailing /New one .pdf", pdf("new"), 0).startswith("226"))
        self.assertTrue(os.path.isfile(os.path.join(self.root, "Trailing ", "New one .pdf")))

    def test_inside_root_only(self):
        os.symlink("/etc/hostname", os.path.join(self.root, "host.pdf"))
        f = self.ftp()
        for cmd in ("CWD /.aera", "CWD /.aera/variants", "RETR /.aera/trash/x", "SIZE /host.pdf",
                    "DELE /.aera/x", "MKD /.aera/y"):
            with self.assertRaises(ftplib.error_perm, msg=cmd):
                if cmd.startswith("RETR"):
                    self.get(f, cmd)
                else:
                    f.sendcmd(cmd)
        f.cwd("/../../..")
        self.assertEqual(f.pwd(), "/")

    # ---- searching
    def test_search(self):
        f = self.ftp()
        rows, resp = self.lines(f, "SITE SEARCH 0 50 sound chip")
        self.assertEqual(resp, "226 found 1")
        d = self.lib.doc("/Manuals/Atari ST Internals.pdf")
        self.assertEqual(rows, ["%d\t1\t2\t2\t/Manuals/Atari ST Internals.pdf\tthe \x02sound\x03 \x02chip\x03 yamaha"
                                % d["id"]])     # (the sixth field: the snippet, matches between STX and ETX)
        rows, resp = self.lines(f, "SITE SEARCH 0 50 the")
        self.assertEqual(resp, "226 found 2")
        rows, resp = self.lines(f, "SITE SEARCH 1 1 the")
        self.assertEqual((len(rows), resp), (1, "226 found 2"))
        f.cwd("/Manuals")
        rows, resp = self.lines(f, "SITE SEARCH 0 50 friend")              # (the folder and those under it)
        self.assertEqual(resp, "226 found 0")
        rows, resp = self.lines(f, "SITE SEARCH 0 50 Internals")           # (the title)
        self.assertEqual(resp, "226 found 1")
        rows, resp = self.lines(f, 'SITE SEARCH 0 50 in "OR NEAR(')        # (nothing of FTS5's from the Atari)
        self.assertTrue(resp.startswith("226"))
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE SEARCH sound chip")

    # ---- the variant
    def test_prepare_and_retr(self):
        f = self.ftp()
        self.assertEqual(self.get(f, "RETR /Letter.pdf"), pdf("dear friend"))      # (original: the master)
        self.assertEqual(f.sendcmd("SITE VARIANT pages=mono&page_width=640"), "200 variant set")
        with self.assertRaises(ftplib.error_temp) as e:
            self.get(f, "RETR /Letter.pdf")
        self.assertIn("SITE PREPARE first", str(e.exception))
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        d = self.lib.doc("/Letter.pdf")
        self.assertTrue(prelim and all(p.startswith("112 work") for p in prelim), prelim)
        self.assertIn("112 work 1 of 1", prelim)
        got = self.get(f, "RETR /Letter.pdf")
        self.assertEqual(final, "200 ready %d 1 %d" % (d["id"], len(got)))
        self.assertIn(b"\nVARIANT ", got)
        self.assertIn(b"--pages mono", got)
        self.assertIn(b"--page-width 640", got)
        # again: from the cache, at once
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertEqual(prelim, [])
        self.assertEqual(len(self.aerapdf_runs()), 1)
        # another document isn't prepared by this one
        with self.assertRaises(ftplib.error_temp):
            self.get(f, "RETR /Manuals/Profibuch.pdf")
        f.sendcmd("SITE VARIANT RESET")
        self.assertEqual(self.get(f, "RETR /Manuals/Profibuch.pdf"), pdf("ein Buch", "the GEMDOS calls"))

    def test_photos(self):
        """photos=indexed|jpeg, as pdfgate takes it (EPDF's Settings >
        Optimisation > Photos); anything else refused at PREPARE"""
        f = self.ftp()
        self.assertEqual(f.sendcmd("SITE VARIANT pages=mono&photos=jpeg"), "200 variant set")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("200 ready"))
        self.assertIn(b"--photos jpeg", self.get(f, "RETR /Letter.pdf"))
        f.sendcmd("SITE VARIANT RESET")
        f.sendcmd("SITE VARIANT photos=gif")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("501"))

    def test_variant_lines_join(self):
        f = self.ftp()
        pens = "000000ffffff" * 8
        f.sendcmd("SITE VARIANT pages=colour&column=600&aspect=16")
        f.sendcmd("SITE VARIANT pens=" + pens[:48])
        f.sendcmd("SITE VARIANT pens=" + pens[48:])
        self.ask(f, "SITE PREPARE /Letter.pdf")
        run = self.aerapdf_runs()[-1]
        self.assertEqual(run[run.index("--pens-hex") + 1], pens)
        f.sendcmd("SITE VARIANT RESET")
        f.sendcmd("SITE VARIANT pages=purple")
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertTrue(final.startswith("501"), final)

    def test_translated_variant(self):
        """translate=CODE (decided 7 Dec 2026, EPDF's request): the copy
        made with each page's text translated on the Pi (aerapdf's
        --translate, through translateclient), a variant of its own beside
        the plain one; a language that isn't one refused at PREPARE"""
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("200 ready"))
        self.assertNotIn(b"--translate", self.get(f, "RETR /Letter.pdf"))
        self.assertEqual(f.sendcmd("SITE VARIANT translate=el"), "200 variant set")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("200 ready"))
        run = self.aerapdf_runs()[-1]
        self.assertEqual(run[run.index("--translate") + 1], "el")
        self.assertTrue(run[run.index("--translator") + 1].endswith("translateclient.py"))
        self.assertEqual(len(self.aerapdf_runs()), 2)       # (two variants: the plain one and the translated)
        self.assertEqual(len(os.listdir(os.path.join(self.root, ".aera", "variants"))), 2)
        f.sendcmd("SITE VARIANT RESET")
        f.sendcmd("SITE VARIANT translate=Greek")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("501"))

    def test_truecolour_variant(self):
        """truecolour=1 (EPDF 2.60; decided 8 Dec 2026): a true-colour
        screen's copy (aerapdf's --true-colour), a variant of its own beside
        the plain one; any other value refused at PREPARE"""
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=colour")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("200 ready"))
        self.assertNotIn("--true-colour", self.aerapdf_runs()[-1])
        self.assertEqual(f.sendcmd("SITE VARIANT truecolour=1"), "200 variant set")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("200 ready"))
        self.assertIn("--true-colour", self.aerapdf_runs()[-1])
        self.assertEqual(len(os.listdir(os.path.join(self.root, ".aera", "variants"))), 2)
        f.sendcmd("SITE VARIANT RESET")
        f.sendcmd("SITE VARIANT truecolour=2")
        self.assertTrue(self.ask(f, "SITE PREPARE /Letter.pdf")[1].startswith("501"))

    def test_aerapdf_fails(self):
        os.environ["LIB_AERAPDF"] = "--fail"
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertEqual(final, "451 aerapdf: damaged: no page tree")
        self.assertEqual([n for n in os.listdir(os.path.join(self.root, ".aera", "variants"))], [])

    def test_a_protected_master(self):
        """a protected PDF (decided 1 Dec 2026): stored as it is and not
        indexed; its variant only with SITE VARIANT password=, for that
        PREPARE alone, through a pipe (the stand-in checks aerapdf's
        command line and environment), sent once and not kept; nothing of
        the password logged"""
        import base64
        self.put("Locked.pdf", pdf("the vault plan", extra="LOCKED: d\u00e9j\u00e0-vu\n"))
        said = []
        with unittest.mock.patch.object(eftpgate, "VERBOSE", True), \
                unittest.mock.patch.object(eftpgate.aeragate, "say", lambda *a: said.append(" ".join(map(str, a)))):
            f = self.ftp()
            self.lib.scan()
            self.lib.index_waiting()
            self.assertEqual(self.lib.doc("/Locked.pdf")["pages"], None)
            self.assertEqual(self.lib.doc("/Locked.pdf")["locked"], 1)
            listed, _ = self.lines(f, "MLSD /")
            self.assertTrue([l for l in listed if l.endswith(" Locked.pdf") and "AERA.locked=1;" in l], listed)
            self.assertFalse([l for l in listed if "AERA.locked" in l and not l.endswith(" Locked.pdf")], listed)
            out, resp = self.lines(f, "SITE SEARCH 0 10 vault")
            self.assertEqual((out, resp), ([], "226 found 0"))
            self.assertEqual(self.get(f, "RETR /Locked.pdf"), pdf("the vault plan", extra="LOCKED: d\u00e9j\u00e0-vu\n"))
            f.sendcmd("SITE VARIANT pages=mono")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            wrong = base64.b64encode(b"not-the-one").decode()
            right = base64.b64encode("d\u00e9j\u00e0-vu".encode()).decode()
            self.assertEqual(f.sendcmd("SITE VARIANT password=" + wrong), "200 variant set")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            # the password is for one PREPARE: the next without it is refused again
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            f.sendcmd("SITE VARIANT password=" + right)
            final = self.ask(f, "SITE PREPARE /Locked.pdf")[1]
            self.assertTrue(final.startswith("200 ready"), final)
            got = self.get(f, "RETR /Locked.pdf")
            self.assertIn(b"--password-fd", got)
            self.assertIn(b"--pages mono", got)
            # sent once, never kept: no variant of it in the cache, and RETR again needs a PREPARE
            self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "variants")), [])
            with self.assertRaises(ftplib.error_temp):
                self.get(f, "RETR /Locked.pdf")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            # in pieces, joined at PREPARE
            self.assertEqual(f.sendcmd("SITE VARIANT password=" + right[:4]), "200 variant set")
            self.assertEqual(f.sendcmd("SITE VARIANT password=" + right[4:]), "200 variant set")
            self.assertTrue(self.ask(f, "SITE PREPARE /Locked.pdf")[1].startswith("200 ready"))
            self.get(f, "RETR /Locked.pdf")
            # dropped at RESET
            f.sendcmd("SITE VARIANT password=" + right)
            f.sendcmd("SITE VARIANT RESET")
            f.sendcmd("SITE VARIANT pages=mono")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            f.sendcmd("SITE VARIANT password=*not*")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "501 the password isn't Base64")
            self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
            f.quit()
        log = "\n".join(said)
        self.assertIn("SITE", log)
        for x in (right, right[:4], right[4:], wrong, "d\u00e9j\u00e0", "not-the-one", "password=", "*not*"):
            self.assertNotIn(x, log)

    def test_the_longest_password_in_two_pieces(self):
        """a password of 384 bytes is 512 Base64 characters: sent as 480 and
        32 (EFTP's review), the pieces joined"""
        import base64
        secret = "Zq9" * 128
        self.put("Long.pdf", pdf("plan", extra="LOCKED: %s\n" % secret))
        self.lib.scan()
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        b64 = base64.b64encode(secret.encode()).decode()
        self.assertEqual(len(b64), 512)
        self.assertEqual(f.sendcmd("SITE VARIANT password=" + b64[:480]), "200 variant set")
        self.assertEqual(f.sendcmd("SITE VARIANT password=" + b64[480:]), "200 variant set")
        self.assertTrue(self.ask(f, "SITE PREPARE /Long.pdf")[1].startswith("200 ready"))

    def test_a_password_with_an_aerapdf_before_it(self):
        """an aerapdf without --password-fd (EPDF 2.51's): 450, as for a
        wrong password, and nothing left in the cache"""
        import base64
        self.put("Old.pdf", pdf("plan", extra="OLD\n"))
        self.lib.scan()
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        f.sendcmd("SITE VARIANT password=" + base64.b64encode(b"q7-zebra").decode())
        self.assertEqual(self.ask(f, "SITE PREPARE /Old.pdf")[1], "450 the PDF needs a password")
        self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "variants")), [])

    def test_a_protected_variant_left_unsent_is_removed(self):
        """a protected master's variant prepared and never sent goes with
        the session"""
        import base64
        self.put("Locked.pdf", pdf("plan", extra="LOCKED: q7-zebra\n"))
        self.lib.scan()
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        f.sendcmd("SITE VARIANT password=" + base64.b64encode(b"q7-zebra").decode())
        self.assertTrue(self.ask(f, "SITE PREPARE /Locked.pdf")[1].startswith("200 ready"))
        cache = os.path.join(self.root, ".aera", "variants")
        self.assertEqual(len(os.listdir(cache)), 1)
        f.quit()
        for _ in range(50):
            if not os.listdir(cache):
                break
            time.sleep(0.1)
        self.assertEqual(os.listdir(cache), [])

    # ---- files dropped in by other means (the share: decided 2 Dec 2026)
    def test_a_file_still_being_copied_waits(self):
        library.SETTLE = 5
        self.put("Copying.pdf", pdf("half"))
        self.lib.scan()
        self.assertIsNone(self.lib.doc("/Copying.pdf"))
        self.assertTrue(self.lib.unsettled)
        t = time.time() - 10            # (it has held still since)
        os.utime(os.path.join(self.root, "Copying.pdf"), (t, t))
        self.lib.scan()
        self.assertIsNotNone(self.lib.doc("/Copying.pdf"))
        self.assertFalse(self.lib.unsettled)

    def test_a_move_keeps_the_id(self):
        """moved or renamed by other means, the contents the same: the
        same id; by its contents even when the copy has a new time"""
        d = self.lib.doc("/Letter.pdf")
        self.lib.index_waiting()
        os.makedirs(os.path.join(self.root, "Old"))
        os.rename(os.path.join(self.root, "Letter.pdf"), os.path.join(self.root, "Old", "Brief.pdf"))
        self.lib.scan()
        self.assertIsNone(self.lib.doc("/Letter.pdf"))
        moved = self.lib.doc("/Old/Brief.pdf")
        self.assertEqual((moved["id"], moved["version"]), (d["id"], d["version"]))
        # a copy (a new time) and the old one deleted: the same id, by its contents
        src = os.path.join(self.root, "Old", "Brief.pdf")
        with open(src, "rb") as f:
            data = f.read()
        os.remove(src)
        self.put("New/Brief copy.pdf", data)
        t = time.time() - 3600
        os.utime(os.path.join(self.root, "New", "Brief copy.pdf"), (t, t))
        self.lib.scan()
        self.assertEqual(self.lib.doc("/New/Brief copy.pdf")["id"], d["id"])
        # other contents of the same size: a new document
        os.remove(os.path.join(self.root, "New", "Brief copy.pdf"))
        self.put("Other.pdf", data.replace(b"dear", b"Dear"))
        self.lib.scan()
        self.assertNotEqual(self.lib.doc("/Other.pdf")["id"], d["id"])

    def test_litter_isnt_a_document(self):
        """what a Mac or a PC leaves in a shared folder is neither indexed
        nor listed"""
        for n in (".DS_Store", "._Letter.pdf", "Thumbs.db", "desktop.ini", ".hidden/x.pdf"):
            self.put(n, b"x")
        self.lib.scan()
        f = self.ftp()
        out, _ = self.lines(f, "NLST /")
        self.assertFalse([n for n in out if n.startswith(".") or n in ("Thumbs.db", "desktop.ini")], out)
        self.assertIsNone(self.lib.doc("/._Letter.pdf"))
        self.assertIsNone(self.lib.doc("/.hidden/x.pdf"))

    @unittest.skipUnless(library.Watcher.make(), "no inotify here")
    def test_dropped_in_found_at_once(self):
        """the background notices a file dropped in within seconds
        (inotify), not at the next check minutes later"""
        stop = threading.Event()
        self.addCleanup(stop.set)
        threading.Thread(target=self.lib.indexer, args=(stop,), daemon=True).start()
        for _ in range(50):             # (its first check, at start)
            if self.lib.scanned:
                break
            time.sleep(0.1)
        self.put("Sub/Dropped.pdf", pdf("dropped in", title="Dropped"))
        found = None
        for _ in range(100):
            found = self.lib.doc("/Sub/Dropped.pdf")
            if found:
                break
            time.sleep(0.1)
        self.assertIsNotNone(found, "not found within 10 s")

    def test_names(self):
        """a new name (decided 2 Dec 2026): up to 127 characters of UTF-8,
        Hebrew too, kept as given; \\ : * ? " < > | and control characters
        refused, by STOR, MKD and RNTO"""
        f = self.ftp()
        long = "\u05e1" * 123 + ".pdf"                 # 127 characters
        self.assertEqual(len(long), 127)
        self.store(f, "/" + long, pdf("a long name"))
        self.assertTrue(os.path.exists(os.path.join(self.root, long)))
        f.sendcmd("MKD /\u05ea\u05d9\u05e7\u05d9\u05d4 (2026)")
        self.assertTrue(os.path.isdir(os.path.join(self.root, "\u05ea\u05d9\u05e7\u05d9\u05d4 (2026)")))
        refused = 'a name can\'t have \\ / : * ? " < > | or a control character'
        for bad in ("a:b.pdf", "a\\b.pdf", "a*.pdf", "a?.pdf", 'a".pdf', "a<.pdf", "a>.pdf", "a|.pdf",
                    "a\tb.pdf", "a\x7f.pdf"):
            with self.assertRaises(ftplib.error_perm) as e:
                self.store(f, "/" + bad, pdf("x"))
            self.assertEqual(str(e.exception), "553 " + refused, bad)
            with self.assertRaises(ftplib.error_perm):
                f.sendcmd("MKD /" + bad)
        with self.assertRaises(ftplib.error_perm) as e:
            self.store(f, "/" + "x" * 124 + ".pdf", pdf("x"))
        self.assertEqual(str(e.exception), "553 a name of 127 characters at most")
        # what the Library neither lists nor indexes can't go in either (EFTP's review)
        with self.assertRaises(ftplib.error_perm) as e:
            self.store(f, "/.hidden.pdf", pdf("x"))
        self.assertEqual(str(e.exception), "553 a name can't start with a dot")
        for n in ("Thumbs.db", "desktop.ini", "THUMBS.DB"):
            with self.assertRaises(ftplib.error_perm) as e:
                f.sendcmd("MKD /" + n)
            self.assertEqual(str(e.exception), "553 that name is the system's", n)
        f.sendcmd("RNFR /Letter.pdf")
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("RNTO /.Letter.pdf")
        f.sendcmd("RNFR /Letter.pdf")
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("RNTO /Letter:2.pdf")
        f.sendcmd("RNFR /Letter.pdf")
        self.assertEqual(f.sendcmd("RNTO /\u05de\u05db\u05ea\u05d1.pdf"), "250 renamed")
        self.assertFalse(any(":" in n or "*" in n for n in os.listdir(self.root)))

    def test_an_optimised_master_is_sent_as_it_is(self):
        self.put("Opt.pdf", pdf("small", extra="/AERA << >>\n"))
        f = self.ftp()
        self.lib.index_waiting()
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Opt.pdf")
        self.assertEqual(self.get(f, "RETR /Opt.pdf"), pdf("small", extra="/AERA << >>\n"))
        self.assertEqual(self.aerapdf_runs(), [])

    def test_cache_size(self):
        self.start(cache_mb=0)
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        self.ask(f, "SITE PREPARE /Letter.pdf")
        self.ask(f, "SITE PREPARE /Manuals/Profibuch.pdf")
        self.assertEqual(len(os.listdir(os.path.join(self.root, ".aera", "variants"))), 1)   # (the last kept)

    # ---- storing
    def test_store_with_base(self):
        f = self.ftp()
        self.assertRegex(self.store(f, "/Manuals/New.pdf", pdf("new"), 0), r"^226 stored \d+ 1 master$")
        d = self.lib.doc("/Manuals/New.pdf")
        self.assertEqual((d["version"], d["pages"]), (1, 1))
        with self.assertRaises(ftplib.error_temp) as e:
            self.store(f, "/Manuals/New.pdf", pdf("again"), 0)
        self.assertEqual(str(e.exception), "450 already there 1")
        self.assertEqual(self.store(f, "/Manuals/New.pdf", pdf("v2"), 1), "226 stored %d 2 master" % d["id"])
        with self.assertRaises(ftplib.error_temp) as e:
            self.store(f, "/Manuals/New.pdf", pdf("stale"), 1)
        self.assertEqual(str(e.exception), "450 changed elsewhere 2")
        self.assertEqual(self.store(f, "/Manuals/New.pdf", pdf("v3"), "ANY"), "226 stored %d 3 master" % d["id"])
        self.assertEqual(self.store(f, "/Manuals/New.pdf", pdf("v4")), "226 stored %d 4 master" % d["id"])  # (no BASE)
        self.assertEqual(self.get(f, "RETR /Manuals/New.pdf"), pdf("v4"))
        self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "incoming")), [])
        kept = self.store(f, "/Kept.pdf", pdf("x", extra="/AERA /Original\n"))
        self.assertTrue(kept.endswith(" 1 master-pages"), kept)

    def test_store_refused(self):
        self.start(other="refuse")
        f = self.ftp()
        f.sendcmd("REST 100")
        with self.assertRaises(ftplib.error_perm) as e:
            self.store(f, "/Letter.pdf", pdf("x"))
        self.assertIn("554 can't resume here", str(e.exception))
        with self.assertRaises(ftplib.error_perm) as e:
            f.storbinary("APPE /Letter.pdf", io.BytesIO(b"x"))
        self.assertIn("554", str(e.exception))
        with self.assertRaises(ftplib.error_perm) as e:
            self.store(f, "/notes.txt", b"plain words")
        self.assertEqual(str(e.exception), "553 the Library keeps PDFs")
        self.assertFalse(os.path.exists(os.path.join(self.root, "notes.txt")))
        self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "incoming")), [])
        with self.assertRaises(ftplib.error_perm):
            self.store(f, "/No such folder/x.pdf", pdf("x"))

    def test_other_files_kept(self):
        """a file that isn't a PDF is kept as a plain file (decided 1 Dec
        2026): listed as any file, without AERA facts, never indexed,
        searched or made into variants"""
        f = self.ftp()
        self.assertTrue(self.store(f, "/notes.txt", b"plain words").endswith(" plain"))
        self.assertEqual(self.get(f, "RETR /notes.txt"), b"plain words")
        self.lib.index_waiting()
        lines, _ = self.lines(f, "MLSD /")
        line = next(l for l in lines if l.endswith(" notes.txt"))
        self.assertNotIn("AERA.", line)
        self.assertIn("AERA.id=", next(l for l in lines if l.endswith(" Letter.pdf")))
        self.assertEqual(self.lib.search("/", "plain words", 0, 50)[0], 0)
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /notes.txt")
        self.assertTrue(final.startswith("200 ready"), final)
        self.assertEqual(self.get(f, "RETR /notes.txt"), b"plain words")   # (as it is)
        self.assertEqual(self.aerapdf_runs(), [])

    def test_a_jpeg_is_made_a_pdf(self):
        """a JPEG is a document of its own (decided 3 Dec 2026): listed with
        AERA.kind=picture and one page, found by its name, sent as it is
        without a variant and made a PDF by aerapdf with one; a store over
        it refused, so EPDF asks for another name. A .jpg that isn't a JPEG,
        and other pictures, stay plain files"""
        photo = b"\xff\xd8\xff\xe1" + bytes(range(256)) * 4
        self.put("Photos/Harbour at dusk.jpg", photo)
        self.put("Photos/Not one.jpg", b"some words")
        self.put("Photos/Drawing.png", b"\x89PNG\r\n\x1a\n")
        self.lib.scan()
        self.lib.index_waiting()
        f = self.ftp()
        self.assertIn("AERA.kind", f.sendcmd("FEAT"))
        rows, _ = self.lines(f, "MLSD /Photos")
        row = {r.split("; ", 1)[1]: r.split("; ", 1)[0] for r in rows}
        d = self.lib.doc("/Photos/Harbour at dusk.jpg")
        self.assertIn("AERA.id=%d;AERA.ver=1;AERA.kind=picture;AERA.pages=1" % d["id"], row["Harbour at dusk.jpg"])
        self.assertNotIn("AERA.", row["Not one.jpg"])
        self.assertNotIn("AERA.", row["Drawing.png"])
        self.assertNotIn("AERA.kind", self.lines(f, "MLSD /")[0][-1])          # (a PDF: no kind fact)
        rows, resp = self.lines(f, "SITE SEARCH 0 50 harbour")
        self.assertEqual((resp, rows), ("226 found 1", ["%d\t1\t1\t1\t/Photos/Harbour at dusk.jpg\t\x02Harbour\x03 at dusk.jpg"
                                                            % d["id"]]))
        self.assertEqual(self.get(f, "RETR /Photos/Harbour at dusk.jpg"), photo)
        f.sendcmd("SITE VARIANT pages=mono&photos=jpeg")
        prelim, final = self.ask(f, "SITE PREPARE /Photos/Harbour at dusk.jpg")
        self.assertIn("112 work 1 of 1", prelim)
        got = self.get(f, "RETR /Photos/Harbour at dusk.jpg")
        self.assertEqual(final, "200 ready %d 1 %d" % (d["id"], len(got)))
        self.assertTrue(got.startswith(photo + b"\nVARIANT "), got[-80:])
        self.assertIn(b"--photos jpeg", got)
        self.assertTrue(self.aerapdf_runs()[-1][-2].endswith("Harbour at dusk.jpg"))
        # ^S after an edit: refused before the data; Save as... stores a PDF
        f.sendcmd("SITE BASE 1")
        with self.assertRaises(ftplib.error_perm) as e:
            f.storbinary("STOR /Photos/Harbour at dusk.jpg", io.BytesIO(pdf("edited")))
        self.assertEqual(str(e.exception), "553 a picture: save it under another name")
        with open(os.path.join(self.root, "Photos", "Harbour at dusk.jpg"), "rb") as g:
            self.assertEqual(g.read(), photo)
        f.sendcmd("SITE EDIT BEGIN")
        self.assertTrue(self.store(f, "/Photos/Harbour at dusk.pdf", pdf("edited"), 0).endswith(" master"))
        # (the plain .jpg: replaced as any plain file)
        self.assertTrue(self.store(f, "/Photos/Not one.jpg", b"other words").endswith(" plain"))

    def test_a_jpeg_in_a_library_of_pdfs(self):
        """with --library-other refuse, a JPEG is still a document: found
        and listed, and one can be stored ("picture")"""
        self.put("Harbour.jpeg", b"\xff\xd8\xff\xdb" + b"x" * 100)
        self.start(other="refuse")
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /")
        self.assertIn("AERA.kind=picture", next(r for r in rows if r.endswith(" Harbour.jpeg")))
        self.assertTrue(self.store(f, "/Pier.JPG", b"\xff\xd8\xff\xe0" + b"y" * 50).endswith(" picture"))
        with self.assertRaises(ftplib.error_perm):
            self.store(f, "/Fake.jpg", b"not a picture")

    def test_a_jpeg_kept_as_plain_before(self):
        """a JPEG the Library kept as a plain file before 3 Dec 2026 is a
        picture once eftpgate starts again"""
        self.put("Harbour.jpg", b"\xff\xd8\xff\xe0" + b"z" * 100)
        self.lib.scan()
        self.lib.index_waiting()
        with self.lib.lock:
            self.lib.db.execute("UPDATE docs SET plain = 1, kind = 'master', pages = NULL WHERE path = ?",
                                ("/Harbour.jpg",))
            self.lib.db.commit()
        self.start()
        d = self.lib.doc("/Harbour.jpg")
        self.assertEqual((d["plain"], d["kind"], d["pages"]), (0, "picture", 1))

    def test_a_picture_inserted_in_an_edit(self):
        """L ID naming a picture in SITE EDIT's page list: its page is the
        PDF aerapdf makes of it, with the JPEG kept (decided 3 Dec 2026)"""
        self.put("Harbour.jpg", b"\xff\xd8\xff\xe0" + b"z" * 100)
        self.lib.scan()
        self.lib.index_waiting()
        pic = self.lib.doc("/Harbour.jpg")
        f = self.ftp()
        token = f.sendcmd("SITE EDIT BEGIN").split()[1]
        f.sendcmd("SITE BASE 1")
        conn = f.transfercmd("SITE EDIT %s /Letter.pdf" % token)
        conn.sendall(b"M 1\r\nL %d 1\r\n" % pic["id"])
        conn.close()
        while True:
            final = f.getline()
            if not final.startswith("112 "):        # (aerapdf at work)
                break
        self.assertEqual(final, "226 stored %d 2 master" % self.lib.doc("/Letter.pdf")["id"])
        with open(os.path.join(self.root, "Letter.pdf")) as g:
            pages = [l for l in g.read().splitlines() if l.startswith("PAGE: ")]
        self.assertEqual(pages[0], "PAGE: from Letter.pdf 1")
        self.assertRegex(pages[1], r"^PAGE: from %d-1-[0-9a-f]{16}\.pdf 1$" % pic["id"])
        self.assertIn("--keep-original", self.aerapdf_runs()[-1])
        with open(os.path.join(self.root, "Harbour.jpg"), "rb") as g:
            self.assertTrue(g.read().startswith(b"\xff\xd8\xff"))       # (the photo as it was)

    @unittest.skipUnless(os.environ.get("AERAPDF"), "the real aerapdf: AERAPDF=pdf/aerapdf (CI's Python 3.12)")
    def test_real_protected_copy_kept(self):
        """the real aerapdf and pdftext this release carries (EPDF 2.61): a
        protected master (tests/pdf/locked/) is indexed as locked, its copy
        made with the user's password is written under it (/Encrypt, and
        pdftext can't read it without), cached, and given again without
        the password and without being made again"""
        a = os.path.abspath(os.environ["AERAPDF"])
        t = os.path.join(os.path.dirname(a), "pdftext")
        fonts = os.path.abspath(os.environ.get("AERAPDF_FONTS", "/usr/share/fonts/truetype/liberation"))
        locked = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests", "pdf", "locked")
        shutil.copy(os.path.join(locked, "locked-aes-256.pdf"), os.path.join(self.root, "Vault.pdf"))
        import pdfgate
        self.lib = library.Library(self.root, self.state, library.Tools(a, t, a, fonts), other="keep",
                                   pdfgate=pdfgate)
        self.assertTrue(self.lib.tools.keeps_password())
        self.lib.scan()
        self.lib.index_waiting()
        d = self.lib.doc("/Vault.pdf")
        self.assertEqual(d["locked"], 1)
        with self.assertRaises(library.LibError) as e:
            self.lib.make_variant(d, {"pages": "mono"}, lambda *a: None, password=bytearray(b"wrong-one"))
        self.assertEqual(e.exception.code, 450)
        out, once = self.lib.make_variant(d, {"pages": "mono"}, lambda *a: None, password=bytearray(b"q7-zebra"))
        self.assertFalse(once)
        self.assertEqual(out, self.lib.variant_path(d, {"pages": "mono"}))
        with open(out, "rb") as f:
            got = f.read()
        self.assertTrue(got.startswith(b"%PDF"))
        self.assertIn(b"/Encrypt", got)                         # (under its password)
        r = subprocess.run([t, "--index", out], capture_output=True)
        self.assertEqual(r.returncode, 5)                       # (pdftext can't read it without)
        self.assertEqual(self.lib.make_variant(d, {"pages": "mono"}, lambda *a: None), (out, False))
        self.assertEqual(self.lib.state(d, {"pages": "mono"}), "ready")

    @unittest.skipUnless(os.environ.get("AERAPDF"), "the real aerapdf: AERAPDF=pdf/aerapdf (CI's Python 3.12)")
    def test_real_picture(self):
        """the real aerapdf this release carries makes a JPEG (made here,
        wider than tall) a one-page PDF, and pdfedit puts its page in an
        edit"""
        from PIL import Image
        Image.new("RGB", (400, 300), (200, 30, 30)).save(os.path.join(self.root, "Red.jpg"), quality=85)
        self.tools = None
        a = os.path.abspath(os.environ["AERAPDF"])
        fonts = os.path.abspath(os.environ.get("AERAPDF_FONTS", "/usr/share/fonts/truetype/liberation"))
        import pdfgate
        self.lib = library.Library(self.root, self.state, library.Tools(a, a, a, fonts), other="keep",
                                   pdfgate=pdfgate)
        self.lib.scan()
        self.lib.index_waiting()
        d = self.lib.doc("/Red.jpg")
        self.assertEqual((d["kind"], d["pages"]), ("picture", 1))
        out, once = self.lib.make_variant(d, {"pages": "mono", "photos": "jpeg"}, lambda *a: None)
        with open(out, "rb") as f:
            got = f.read()
        self.assertTrue(got.startswith(b"%PDF-"), got[:20])
        import re
        self.assertEqual(len(re.findall(rb"/Type\s*/Page(?![s\w])", got)), 1)
        box = [float(x) for x in re.search(rb"/MediaBox\s*\[([^\]]*)\]", got).group(1).split()]
        self.assertEqual((box[2] - box[0], box[3] > box[1]), (842, True))     # (its longer side 842 pt)
        self.assertLess(box[3] - box[1], 842)
        # inserted in an edit (pdfedit and pdftext beside aerapdf): the
        # photo's page after a document's, the JPEG kept in it
        tools = os.path.dirname(a)
        src, _ = self.lib.make_variant(d, {"keep": "1"}, lambda *a: None)
        with open(src, "rb") as f:
            self.assertIn(b"/DCTDecode", f.read())
        edited = os.path.join(self.d, "edited.pdf")
        subprocess.run([os.path.join(tools, "pdfedit"), edited, out, "1", src, "1"], check=True,
                       stdout=subprocess.DEVNULL)
        head = subprocess.run([os.path.join(tools, "pdftext"), "--index", edited], check=True,
                              capture_output=True).stdout.split(b"\n", 1)[0]
        self.assertTrue(head.startswith(b"pages 2 "), head)

    def word_on(self):
        """aera-word (a stand-in) on the test's sockets"""
        fg = test_word.StandIn(os.path.join(self.d, "word.sock"))
        bg = test_word.StandIn(os.path.join(self.d, "word-bg.sock"))
        self.addCleanup(fg.close)
        self.addCleanup(bg.close)
        return fg, bg

    def test_word_files(self):
        """with aera-word, a .docx or .doc is a document (decided 3 Dec 2026):
        kept as it is and listed AERA.kind=word, sent as it is without a
        variant; made a PDF only when EPDF asks for it (PREPARE), then its
        pages known and its text indexed (decided 19 Dec 2026), and through
        aerapdf from LibreOffice's PDF with a variant; a store or edit over
        it refused, and its pages taken into an edit"""
        fg, bg = self.word_on()
        self.put("Minutes.docx", test_word.docx(["the committee met", "the harbour wall"]))
        self.put("Old.doc", test_word.OLE + b"an old one")
        self.put("Not one.doc", b"some words")
        self.lib.scan()
        self.lib.index_waiting()
        d = self.lib.doc("/Minutes.docx")
        self.assertEqual((d["kind"], d["pages"], d["conv"]), ("word", None, 0))
        self.assertEqual((len(bg.seen), len(fg.seen)), (0, 0))             # (nothing made on its own)
        # a .docx is searchable as it was stored: its words read here, no PDF made
        hit = self.lib.search("/", "harbour wall", 0, 50)
        self.assertEqual((hit[0], hit[1][0][4]), (1, "/Minutes.docx"))
        self.assertIn("\x02harbour\x03", hit[1][0][5])
        self.assertFalse(os.path.exists(self.lib.word_pdf(self.lib.doc("/Minutes.docx"))))
        # a .doc only LibreOffice reads: once, in the background, and its PDF not kept
        body = lambda: self.lib.db.execute("SELECT count(*) FROM text WHERE doc = ? AND page = 1",
                                           (self.lib.doc("/Old.doc")["id"],)).fetchone()[0]
        self.assertEqual(body(), 0)
        self.lib.read_old_waiting(threading.Event())
        self.assertEqual((len(bg.seen), len(fg.seen)), (1, 0))
        old = self.lib.doc("/Old.doc")
        self.assertEqual((old["pages"], old["conv"]), (1, 1))
        self.assertFalse(os.path.exists(self.lib.word_pdf(old)))
        self.assertEqual(body(), 1)                                         # (its words in the index)
        self.lib.read_old_waiting(threading.Event())
        self.assertEqual(len(bg.seen), 1)                                   # (not again)
        bg.seen.clear()
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /")
        row = {r.split("; ", 1)[1]: r.split("; ", 1)[0] for r in rows}
        self.assertIn("AERA.id=%d;AERA.ver=1;AERA.kind=word;" % d["id"], row["Minutes.docx"])
        self.assertNotIn("AERA.pages", row["Minutes.docx"])     # (its pages known once it has been opened)
        self.assertNotIn("AERA.", row["Not one.doc"])
        with open(os.path.join(self.root, "Minutes.docx"), "rb") as g:
            self.assertEqual(self.get(f, "RETR /Minutes.docx"), g.read())
        self.assertEqual((len(bg.seen), len(fg.seen)), (0, 0))             # (a RETR of the file itself neither)
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Minutes.docx")
        self.assertEqual((len(bg.seen), len(fg.seen)), (0, 1))             # (asked for: made now)
        d = self.lib.doc("/Minutes.docx")
        self.assertEqual((d["pages"], d["conv"]), (2, 1))
        self.assertEqual(self.lib.search("/", "harbour wall", 0, 50)[1][0][4], "/Minutes.docx")
        got = self.get(f, "RETR /Minutes.docx")
        self.assertEqual(final, "200 ready %d 1 %d" % (d["id"], len(got)))
        self.assertTrue(got.startswith(b"%PDF-1.4\nPAGE: the committee met\nPAGE: the harbour wall\n\nVARIANT"))
        self.assertTrue(self.aerapdf_runs()[-1][-2].endswith("/%d-1-word.pdf" % d["id"]))
        self.assertEqual(len(fg.seen), 1)                                   # (made once, then the cache)
        f.sendcmd("SITE BASE 1")
        with self.assertRaises(ftplib.error_perm) as e:
            f.storbinary("STOR /Minutes.docx", io.BytesIO(pdf("edited")))
        self.assertEqual(str(e.exception), "553 a Word file: save it under another name")
        token = f.sendcmd("SITE EDIT BEGIN").split()[1]
        f.sendcmd("SITE BASE 1")
        conn = f.transfercmd("SITE EDIT %s /Letter.pdf" % token)
        conn.sendall(b"M 1\r\nL %d 2\r\n" % d["id"])
        conn.close()
        self.assertTrue(f.voidresp().startswith("226 stored"))
        with open(os.path.join(self.root, "Letter.pdf")) as g:
            self.assertIn("PAGE: from %d-1-word.pdf 2" % d["id"], g.read())

    def test_a_word_file_made_when_asked(self):
        """not made yet: PREPARE has it made at once (the waiting socket,
        112 lines), and nothing is left to make in the background"""
        fg, bg = self.word_on()
        self.put("Minutes.docx", test_word.docx(["one page"]))
        self.lib.scan()
        self.lib.index_waiting()
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Minutes.docx")
        self.assertTrue(final.startswith("200 ready"), final)
        self.assertEqual((len(fg.seen), len(bg.seen)), (1, 0))
        self.assertEqual(self.lib.doc("/Minutes.docx")["pages"], 1)

    def test_a_docx_has_its_pages_unopened(self):
        """the page count Word wrote is listed and the words found, though
        no PDF was made (decided 19 Dec 2026)"""
        fg, bg = self.word_on()
        self.put("Report.docx", test_word.docx(["the quarterly figures"], pages=7))
        self.lib.scan()
        self.lib.index_waiting()
        self.assertEqual((len(fg.seen), len(bg.seen)), (0, 0))
        hit = self.lib.search("/", "quarterly figures", 0, 50)
        self.assertEqual((hit[1][0][2], hit[1][0][3]), (7, 1))
        rows, _ = self.lines(self.ftp(), "MLSD /")
        self.assertIn("AERA.kind=word;AERA.pages=7", next(r for r in rows if r.endswith(" Report.docx")))

    def test_a_word_file_that_fails(self):
        """LibreOffice can't read it: PREPARE answers its words (451), and it
        isn't tried again until it changes"""
        fg, bg = self.word_on()
        fg.error = bg.error = "LibreOffice couldn't read it"
        self.put("Broken.docx", test_word.docx(["x"]))
        self.lib.scan()
        self.lib.index_waiting()
        self.assertEqual((self.lib.doc("/Broken.docx")["conv"], len(fg.seen)), (0, 0))   # (not tried on its own)
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Broken.docx")
        self.assertEqual(final, "451 LibreOffice couldn't read it")
        self.assertEqual(self.lib.doc("/Broken.docx")["conv"], 2)
        fg.error = bg.error = None
        time.sleep(0.01)
        self.put("Broken.docx", test_word.docx(["x", "now whole"]))
        self.lib.scan()
        self.lib.index_waiting()
        prelim, final = self.ask(f, "SITE PREPARE /Broken.docx")
        self.assertTrue(final.startswith("200 ready"), final)
        d = self.lib.doc("/Broken.docx")
        self.assertEqual((d["version"], d["conv"], d["pages"]), (2, 1, 2))

    def test_without_libreoffice_word_files_are_plain(self):
        """no aera-word: a Word file is a plain file (no AERA.id, so EPDF
        doesn't offer it), and becomes a document once aera-word is there"""
        self.put("Minutes.docx", test_word.docx(["x"]))
        self.lib.scan()
        self.lib.index_waiting()
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /")
        self.assertNotIn("AERA.", next(r for r in rows if r.endswith(" Minutes.docx")))
        self.word_on()
        self.start()
        d = self.lib.doc("/Minutes.docx")
        self.assertEqual((d["plain"], d["kind"]), (0, "word"))

    def test_an_edit_over_a_picture_is_refused(self):
        self.put("Harbour.jpg", b"\xff\xd8\xff\xe0" + b"z" * 100)
        self.lib.scan()
        self.lib.index_waiting()
        f = self.ftp()
        token = f.sendcmd("SITE EDIT BEGIN").split()[1]
        with self.assertRaises(ftplib.error_perm) as e:
            f.sendcmd("SITE EDIT %s /Harbour.jpg" % token)
        self.assertEqual(str(e.exception), "553 a picture: save it under another name")

    def test_a_store_drops_the_variants(self):
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        self.ask(f, "SITE PREPARE /Letter.pdf")
        self.store(f, "/Letter.pdf", pdf("dear friend, again"), 1)
        with self.assertRaises(ftplib.error_temp):
            self.get(f, "RETR /Letter.pdf")              # (prepared for version 1)
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertTrue(final.startswith("200 ready %d 2 " % self.lib.doc("/Letter.pdf")["id"]), final)
        self.assertEqual(len(self.aerapdf_runs()), 2)

    def test_copied_on_by_other_means(self):
        f = self.ftp()
        self.put("Manuals/Copied.pdf", pdf("found at login"))
        with open(os.path.join(self.root, "Letter.pdf"), "ab") as g:
            g.write(b"PAGE: changed elsewhere\n")
        f.quit()
        self.lib.scanned -= library.LOGIN_RESCAN + 1     # (a minute later)
        f = self.ftp()
        self.assertIsNotNone(self.lib.doc("/Manuals/Copied.pdf"))
        self.assertEqual(self.lib.doc("/Letter.pdf")["version"], 2)

    # ---- moving and the trash
    def test_rename_keeps_the_id(self):
        f = self.ftp()
        d = self.lib.doc("/Manuals/Profibuch.pdf")
        f.rename("/Manuals/Profibuch.pdf", "/Manuals/Das Profibuch.pdf")
        self.assertEqual(self.lib.doc("/Manuals/Das Profibuch.pdf")["id"], d["id"])
        f.rename("/Manuals", "/Books")
        self.assertEqual(self.lib.doc("/Books/Das Profibuch.pdf")["id"], d["id"])
        with self.assertRaises(ftplib.error_perm):
            f.rename("/Letter.pdf", "/.aera/Letter.pdf")
        with self.assertRaises(ftplib.error_perm):
            f.rename("/Letter.pdf", "/Books/Das Profibuch.pdf")

    def test_trash(self):
        f = self.ftp()
        f.delete("/Letter.pdf")
        self.assertIsNone(self.lib.doc("/Letter.pdf"))
        trash = os.path.join(self.root, ".aera", "trash")
        self.assertEqual(len(os.listdir(trash)), 1)
        f.rmd("/Manuals")                                   # (not empty: the whole folder to the trash)
        self.assertEqual(len(os.listdir(trash)), 2)
        self.assertEqual(self.lib.count(), 0)
        self.put("Letter.pdf", pdf("dear friend"))
        f.delete("/Letter.pdf")
        self.assertEqual(len(os.listdir(trash)), 3)         # (a name of its own)

    def test_a_replaced_master_goes_to_the_trash(self):
        """a STOR or SITE EDIT over a master keeps the one it replaced in the
        trash, the document's last 5 (decided 3 Dec 2026); older ones are
        removed for good, and a deleted document's stay"""
        f = self.ftp()
        trash = os.path.join(self.root, ".aera", "trash")
        d = self.lib.doc("/Letter.pdf")
        for n in range(2, 8):
            self.store(f, "/Letter.pdf", pdf("dear friend, take %d" % n), n - 1)
        token = f.sendcmd("SITE EDIT BEGIN").split()[1]
        f.sendcmd("SITE BASE 7")
        conn = f.transfercmd("SITE EDIT %s /Letter.pdf" % token)
        conn.sendall(b"M 1\r\n")
        conn.close()
        self.assertEqual(f.voidresp(), "226 stored %d 8 master" % d["id"])
        kept = sorted(os.listdir(trash))
        self.assertEqual(len(kept), 5)
        self.assertTrue(all(n.endswith(" Letter.pdf") for n in kept), kept)
        got = set()
        for n in kept:
            with open(os.path.join(trash, n), "rb") as g:
                got.add(g.read())
        self.assertEqual(got, {pdf("dear friend, take %d" % n) for n in range(3, 8)})     # (1 and 2 gone)
        with open(os.path.join(self.root, "Letter.pdf"), "rb") as g:
            self.assertIn(b"TITLE: edited", g.read())
        f.delete("/Letter.pdf")
        self.assertEqual(len(os.listdir(trash)), 6)
        self.store(f, "/Letter.pdf", pdf("a new letter"), 0)                # (a new document: its own count)
        self.store(f, "/Letter.pdf", pdf("a new letter, again"), 1)
        self.assertEqual(len(os.listdir(trash)), 7)
        self.store(f, "/New.pdf", pdf("new"), 0)                           # (nothing replaced: nothing kept)
        self.assertEqual(len(os.listdir(trash)), 7)

    def test_a_protected_masters_copy_kept_under_its_password(self):
        """with an aerapdf that has --keep-password (EPDF 2.61; LIBRARY.md
        "The protected copy", decided 3 Dec 2026): the copy is written
        under the password and cached as any variant, so it opens again
        without being made; AERA.state ready once made; a wrong password
        caches nothing"""
        import base64
        os.environ["LIB_AERAPDF"] = "--keeps"
        self.addCleanup(os.environ.pop, "LIB_AERAPDF", None)
        self.lib.tools.keeps.clear()
        self.put("Locked.pdf", pdf("the vault plan", extra="LOCKED: kept-vault-7\n"))
        self.lib.scan()
        self.lib.index_waiting()
        variants = os.path.join(self.root, ".aera", "variants")
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        self.assertIn("AERA.state=locked", f.sendcmd("MLST /Locked.pdf"))
        f.sendcmd("SITE VARIANT password=" + base64.b64encode(b"wrong").decode())
        self.assertEqual(self.ask(f, "SITE PREPARE /Locked.pdf")[1], "450 the PDF needs a password")
        self.assertEqual(os.listdir(variants), [])
        f.sendcmd("SITE VARIANT password=" + base64.b64encode(b"kept-vault-7").decode())
        r = self.ask(f, "SITE PREPARE /Locked.pdf")[1]
        self.assertTrue(r.startswith("200 ready"), r)
        got = self.get(f, "RETR /Locked.pdf")
        self.assertIn(b"--keep-password --password-fd", got)
        self.assertEqual(len(os.listdir(variants)), 1)              # (cached, not once)
        self.assertEqual(self.get(f, "RETR /Locked.pdf"), got)      # (and kept for this session)
        self.assertIn("AERA.state=ready", f.sendcmd("MLST /Locked.pdf"))
        f.quit()
        runs = len(self.aerapdf_runs())
        g = self.ftp()                                              # another session, no password:
        g.sendcmd("SITE VARIANT pages=mono")
        self.assertTrue(self.ask(g, "SITE PREPARE /Locked.pdf")[1].startswith("200 ready"))
        self.assertEqual(self.get(g, "RETR /Locked.pdf"), got)      # the copy as it was made
        self.assertEqual(len(self.aerapdf_runs()), runs)            # (not made again)

    def test_an_older_aerapdf_keeps_the_copy_once(self):
        """an aerapdf without --keep-password: asked once, and the copy is
        made for one RETR as before"""
        self.lib.tools.keeps.clear()
        self.assertFalse(self.lib.tools.keeps_password())
        self.assertFalse(self.lib.tools.keeps_password())
        self.assertEqual(len(self.lib.tools.keeps), 1)

    # ---- the Library window (EPDF's LIBRARY.md, option B)
    def facts(self, line):
        return dict(kv.split("=", 1) for kv in line.split("; ", 1)[0].split(";") if kv)

    def test_window_facts_and_sort(self):
        f = self.ftp()
        rows, _ = self.lines(f, "MLSD /Manuals")
        self.assertEqual(len(rows), 2)
        for r in rows:
            facts = self.facts(r)
            self.assertRegex(facts["AERA.added"], r"^\d{14}$")
            self.assertEqual(facts["AERA.state"], "ready")          # (the variant original: the master)
            self.assertTrue(r.split("; ", 1)[0].endswith(";AERA.added=%s;AERA.state=ready" % facts["AERA.added"]),
                            r)                                      # (new facts at the end)
        self.assertIn("AERA.added*;AERA.state*;", f.sendcmd("FEAT"))
        f.sendcmd("SITE VARIANT pages=mono")
        rows, _ = self.lines(f, "MLSD /Manuals")
        self.assertNotIn("AERA.state", rows[0])                     # (not made for this variant yet)
        self.ask(f, "SITE PREPARE /Manuals/Profibuch.pdf")
        rows, _ = self.lines(f, "MLSD /Manuals")
        self.assertEqual([self.facts(r).get("AERA.state") for r in rows], [None, "ready"])
        f.sendcmd("SITE SORT state")
        self.assertEqual([r.split("; ", 1)[1] for r in self.lines(f, "MLSD /Manuals")[0]],
                         ["Profibuch.pdf", "Atari ST Internals.pdf"])
        self.put("Manuals/Big.pdf", pdf("1", "2", "3"))
        self.lib.scan()
        self.lib.index_waiting()
        self.assertEqual(f.sendcmd("SITE SORT pages desc"), "200 sorted by pages")
        self.assertEqual([r.split("; ", 1)[1] for r in self.lines(f, "MLSD /Manuals")[0]],
                         ["Big.pdf", "Atari ST Internals.pdf", "Profibuch.pdf"])
        f.sendcmd("SITE SORT added desc")
        self.assertEqual(self.lines(f, "MLSD /Manuals")[0][0].split("; ", 1)[1], "Big.pdf")
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE SORT colour")

    def test_find_title(self):
        f = self.ftp()
        self.put("Manuals/Café manual.pdf", pdf("coffee"))
        self.put("Notes.txt", b"not a document")
        self.lib.scan()
        self.lib.index_waiting()
        rows, resp = self.lines(f, "SITE FIND TITLE 0 50")              # (All documents)
        self.assertEqual(resp, "226 found 4 ready 4")
        self.assertEqual(sorted(r.split("; ", 1)[1] for r in rows),
                         ["Letter.pdf", "Manuals/Atari ST Internals.pdf", "Manuals/Café manual.pdf",
                          "Manuals/Profibuch.pdf"])
        rows, resp = self.lines(f, "SITE FIND TITLE 0 50 atari int")    # (the last word a prefix)
        self.assertEqual((resp, [r.split("; ", 1)[1] for r in rows]),
                         ("226 found 1 ready 1", ["Manuals/Atari ST Internals.pdf"]))
        self.assertEqual(self.lines(f, "SITE FIND TITLE 0 50 in atari")[1], "226 found 0 ready 0")  # (only the last)
        self.assertEqual(self.lines(f, "SITE FIND TITLE 0 50 CAFE MAN")[1], "226 found 1 ready 1")  # (case, accents)
        f.cwd("/Manuals")
        rows, resp = self.lines(f, "SITE FIND TITLE 1 1")
        self.assertEqual((resp, len(rows)), ("226 found 3 ready 3", 1))
        self.assertNotIn("/", rows[0].split("; ", 1)[1])                # (the path from here)
        f.sendcmd("SITE VARIANT pages=mono")
        self.assertEqual(self.lines(f, "SITE FIND TITLE 0 50")[1], "226 found 3 ready 0")
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE FIND TITLE x 50")

    def test_find_recent(self):
        f = self.ftp()
        self.assertEqual(self.lines(f, "SITE FIND RECENT 0 50"), ([], "226 found 0"))
        self.get(f, "RETR /Letter.pdf")
        time.sleep(0.01)
        self.get(f, "RETR /Manuals/Profibuch.pdf")
        rows, resp = self.lines(f, "SITE FIND RECENT 0 50")
        self.assertEqual((resp, [r.split("; ", 1)[1] for r in rows]),
                         ("226 found 2", ["Manuals/Profibuch.pdf", "Letter.pdf"]))
        f.cwd("/Manuals")
        self.assertEqual(self.lines(f, "SITE FIND RECENT 0 50")[1], "226 found 1")

    def test_prepare_later(self):
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        self.assertEqual(f.sendcmd("SITE PREPARE LATER /Manuals/Profibuch.pdf"), "200 queued")   # (at once)
        self.assertEqual(self.facts(f.sendcmd("MLST /Manuals/Profibuch.pdf").splitlines()[1])["AERA.state"],
                         "making")
        for _ in range(100):
            if "AERA.state=ready" in f.sendcmd("MLST /Manuals/Profibuch.pdf"):
                break
            time.sleep(0.1)
        self.assertIn("AERA.state=ready", f.sendcmd("MLST /Manuals/Profibuch.pdf"))
        self.assertEqual(len(self.aerapdf_runs()), 1)
        self.assertRegex(self.ask(f, "SITE PREPARE /Manuals/Profibuch.pdf")[1], r"^200 ready")   # (from the cache)
        self.assertEqual(len(self.aerapdf_runs()), 1)
        self.put("Locked.pdf", pdf("the vault plan", extra="LOCKED: pw\n"))
        self.lib.scan()
        self.lib.index_waiting()
        self.assertIn("AERA.state=locked", f.sendcmd("MLST /Locked.pdf"))
        with self.assertRaises(ftplib.error_temp) as e:
            f.sendcmd("SITE PREPARE LATER /Locked.pdf")
        self.assertEqual(str(e.exception), "450 protected: the password comes with PREPARE")
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE PREPARE LATER /Nothing.pdf")

    def trash(self, f):
        return [r.split("\t") for r in self.lines(f, "SITE TRASH LIST 0 50")[0]]

    def test_trash_list_restore_empty(self):
        f = self.ftp()
        letter = self.lib.doc("/Letter.pdf")
        f.delete("/Letter.pdf")
        (row,), resp = self.trash(f), self.lines(f, "SITE TRASH LIST 0 50")[1]
        self.assertEqual(resp, "226 found 1")
        self.assertEqual(row[1:3] + row[4:], [str(letter["id"]), "1", "1", str(len(pdf("dear friend"))),
                                              "/Letter.pdf"])
        self.assertRegex(row[3], r"^\d{14}$")
        self.assertEqual(self.get(f, "RETR /.aera/trash/" + row[0]), pdf("dear friend"))    # (looked at first)
        with self.assertRaises(ftplib.error_perm):
            self.get(f, "RETR /.aera/trash/../library.db")
        self.store(f, "/Letter.pdf", pdf("another letter"), 0)              # (a new document there meanwhile)
        self.assertEqual(f.sendcmd("SITE TRASH RESTORE " + row[0]),
                         "226 restored %d 2 /Letter 2.pdf" % letter["id"])  # (its id, a new version)
        self.assertEqual(self.lib.doc("/Letter 2.pdf")["id"], letter["id"])
        self.assertNotEqual(self.lib.doc("/Letter.pdf")["id"], letter["id"])   # (a new id, never the deleted one's)
        self.assertEqual(self.lines(f, "SITE SEARCH 0 50 dear")[1], "226 found 1")    # (indexed again)
        # a replaced master: restored over the one there, which goes to the trash in its turn
        d = self.lib.doc("/Manuals/Profibuch.pdf")
        self.store(f, "/Manuals/Profibuch.pdf", pdf("ein neues Buch"), 1)
        (row,) = self.trash(f)
        self.assertEqual(row[1:3] + row[6:], [str(d["id"]), "1", "/Manuals/Profibuch.pdf"])
        self.assertEqual(f.sendcmd("SITE TRASH RESTORE " + row[0]),
                         "226 restored %d 3 /Manuals/Profibuch.pdf" % d["id"])
        with open(os.path.join(self.root, "Manuals", "Profibuch.pdf"), "rb") as g:
            self.assertEqual(g.read(), pdf("ein Buch", "the GEMDOS calls"))
        (row,) = self.trash(f)
        self.assertEqual(row[1:3], [str(d["id"]), "2"])
        # a folder
        f.rmd("/Manuals")
        self.assertEqual(len(self.trash(f)), 2)
        name = [r[0] for r in self.trash(f) if r[6] == "/Manuals"][0]
        self.assertEqual(f.sendcmd("SITE TRASH RESTORE " + name), "226 restored 0 0 /Manuals")
        self.assertIsNotNone(self.lib.doc("/Manuals/Atari ST Internals.pdf"))
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE TRASH RESTORE nothing like it")
        self.assertEqual(f.sendcmd("SITE TRASH EMPTY"), "226 emptied 1")
        self.assertEqual(self.lines(f, "SITE TRASH LIST 0 50"), ([], "226 found 0"))
        self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "trash")), [])

    # ---- editing
    def test_edit(self):
        f = self.ftp()
        d = self.lib.doc("/Manuals/Atari ST Internals.pdf")
        other = self.lib.doc("/Letter.pdf")
        token = f.sendcmd("SITE EDIT BEGIN")[4:]
        self.assertRegex(token, r"^[0-9a-f]{16}$")
        self.assertTrue(self.store(f, "/.aera/edit/%s-1.pdf" % token, pdf("inserted")).startswith("226"))
        with self.assertRaises(ftplib.error_perm):
            self.store(f, "/.aera/edit/%s-1.pdf" % ("0" * 16), pdf("not this session's"))
        with self.assertRaises(ftplib.error_perm):
            self.store(f, "/.aera/variants/x.pdf", pdf("no"))
        f.sendcmd("SITE BASE 1")
        conn = f.transfercmd("SITE EDIT %s /Manuals/Atari ST Internals.pdf" % token)
        conn.sendall(b"M 1-1\r\nA1 1-1\r\nL %d 1\r\nM 2-2\r\n" % other["id"])
        conn.close()
        final = f.voidresp()
        self.assertEqual(final, "226 stored %d 2 master" % d["id"])
        got = self.get(f, "RETR /Manuals/Atari ST Internals.pdf").decode()
        self.assertIn("PAGE: from Atari ST Internals.pdf 1", got)
        self.assertIn("PAGE: from %s-1.pdf 1" % token, got)
        self.assertIn("PAGE: from Letter.pdf 1", got)
        self.assertIn("PAGE: from Atari ST Internals.pdf 2", got)
        self.assertEqual([n for n in os.listdir(os.path.join(self.root, ".aera", "edit"))], [])

    def test_edit_as_a_new_document(self):
        """an edit saved under a new name (decided 2 Dec 2026): SITE EDIT to
        a path with no document, with BASE 0, builds a new master from the
        list's masters on the Pi (never the Atari's variant): version 1, a
        new id, the original unchanged; M has no master there (501); a name
        taken is 450 already there, as STOR; without BASE 0, 550"""
        f = self.ftp()
        d = self.lib.doc("/Manuals/Atari ST Internals.pdf")
        original = open(os.path.join(self.root, "Manuals", "Atari ST Internals.pdf"), "rb").read()
        token = f.sendcmd("SITE EDIT BEGIN")[4:]
        self.store(f, "/.aera/edit/%s-1.pdf" % token, pdf("inserted"))
        f.sendcmd("SITE BASE 0")
        conn = f.transfercmd("SITE EDIT %s /Manuals/Atari ST Internals 2.pdf" % token)
        conn.sendall(b"L %d 1-1\r\nA1 1-1\r\nL %d 2-\r\n" % (d["id"], d["id"]))
        conn.close()
        final = f.voidresp()
        new = self.lib.doc("/Manuals/Atari ST Internals 2.pdf")
        self.assertEqual(final, "226 stored %d 1 master" % new["id"])
        self.assertNotEqual(new["id"], d["id"])
        got = self.get(f, "RETR /Manuals/Atari ST Internals 2.pdf").decode()
        self.assertIn("PAGE: from Atari ST Internals.pdf 1", got)          # (from the master itself)
        self.assertIn("PAGE: from %s-1.pdf 1" % token, got)
        self.assertIn("PAGE: from Atari ST Internals.pdf 2-", got)
        self.assertEqual(open(os.path.join(self.root, "Manuals", "Atari ST Internals.pdf"), "rb").read(), original)
        self.assertEqual(self.lib.doc("/Manuals/Atari ST Internals.pdf")["version"], d["version"])
        # M: no master there
        token = f.sendcmd("SITE EDIT BEGIN")[4:]
        f.sendcmd("SITE BASE 0")
        conn = f.transfercmd("SITE EDIT %s /Manuals/Third.pdf" % token)
        conn.sendall(b"M 1-1\r\n")
        conn.close()
        with self.assertRaises(ftplib.error_perm) as e:
            f.voidresp()
        self.assertTrue(str(e.exception).startswith("501"), e.exception)
        self.assertIsNone(self.lib.doc("/Manuals/Third.pdf"))
        # a name taken: 450 already there, as STOR
        f.sendcmd("SITE BASE 0")
        with self.assertRaises(ftplib.error_temp) as e:
            f.transfercmd("SITE EDIT %s /Manuals/Atari ST Internals 2.pdf" % token)
        self.assertEqual(str(e.exception), "450 already there 1")
        # without BASE 0: no such document
        with self.assertRaises(ftplib.error_perm) as e:
            f.transfercmd("SITE EDIT %s /Manuals/Fourth.pdf" % token)
        self.assertEqual(str(e.exception), "550 no such document")
        # a name the Library refuses
        f.sendcmd("SITE BASE 0")
        with self.assertRaises(ftplib.error_perm) as e:
            f.transfercmd("SITE EDIT %s /Manuals/Fifth?.pdf" % token)
        self.assertTrue(str(e.exception).startswith("553"), e.exception)

    def test_edit_refused(self):
        f = self.ftp()
        token = f.sendcmd("SITE EDIT BEGIN")[4:]
        f.sendcmd("SITE BASE 7")
        with self.assertRaises(ftplib.error_temp) as e:
            f.transfercmd("SITE EDIT %s /Letter.pdf" % token)
        self.assertEqual(str(e.exception), "450 changed elsewhere 1")
        conn = f.transfercmd("SITE EDIT %s /Letter.pdf" % token)
        conn.sendall(b"M 1-1\r\nA9 1\r\n")
        conn.close()
        with self.assertRaises(ftplib.error_perm):
            f.voidresp()
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE EDIT %s /Letter.pdf" % ("f" * 16))

    def test_edit_files_go_with_the_session(self):
        f = self.ftp()
        token = f.sendcmd("SITE EDIT BEGIN")[4:]
        self.store(f, "/.aera/edit/%s-1.pdf" % token, pdf("inserted"))
        f.quit()
        for _ in range(50):
            if not os.listdir(os.path.join(self.root, ".aera", "edit")):
                break
            time.sleep(0.05)
        self.assertEqual(os.listdir(os.path.join(self.root, ".aera", "edit")), [])

    # ---- the log (7.3)
    def test_the_log_names_no_document(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), contextlib.redirect_stdout(err):
            f = self.ftp()
            self.lines(f, "SITE SEARCH 0 50 blitter")
            f.sendcmd("SITE VARIANT pages=mono")
            self.ask(f, "SITE PREPARE /Manuals/Atari ST Internals.pdf")
            self.store(f, "/Manuals/Secret Plans.pdf", pdf("x"), 0)
            f.delete("/Manuals/Secret Plans.pdf")
            f.quit()
            time.sleep(0.2)
        log = err.getvalue()
        self.assertIn("logged in to the Library", log)
        for word in ("Internals", "Secret", "Manuals", "blitter"):
            self.assertNotIn(word, log)


if __name__ == "__main__":
    unittest.main()
