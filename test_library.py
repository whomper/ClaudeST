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
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import eftpgate  # noqa: E402
import library  # noqa: E402

# the stand-ins: a "PDF" here is %PDF- and lines "TITLE: ..." and "PAGE: ..."
PDFTEXT = r'''#!/usr/bin/env python3
import sys
data = open(sys.argv[2], "rb").read().decode("utf-8", "replace")
pages = [l[6:] for l in data.splitlines() if l.startswith("PAGE: ")]
title = next((l[7:] for l in data.splitlines() if l.startswith("TITLE: ")), "")
kind = "master-pages" if "/Original" in data else "optimised" if "/AERA" in data else "master"
sys.stdout.write("pages %d kind %s title %s\n" % (len(pages), kind, title) + "".join("\f" + p for p in pages))
'''
AERAPDF = r'''#!/usr/bin/env python3
import json, os, sys, time
a = sys.argv[1:]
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
                               pdfedit=os.path.join(self.tools, "pdfedit"), pdf_fonts=self.d)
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

        def slow():
            go.wait(20)
            return walk()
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
        self.assertEqual(rows, ["%d\t1\t2\t2\t/Manuals/Atari ST Internals.pdf" % d["id"]])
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

    def test_variant_lines_join(self):
        f = self.ftp()
        pens = "000000ffffff" * 8
        f.sendcmd("SITE VARIANT pages=colour&column=600&aspect=16")
        f.sendcmd("SITE VARIANT pens=" + pens[:48])
        f.sendcmd("SITE VARIANT pens=" + pens[48:])
        self.ask(f, "SITE PREPARE /Letter.pdf")
        run = self.aerapdf_runs()[-1]
        self.assertEqual(run[run.index("--pens-hex") + 1], pens)
        with self.assertRaises(ftplib.error_perm):
            f.sendcmd("SITE VARIANT translate=de")
        f.sendcmd("SITE VARIANT RESET")
        f.sendcmd("SITE VARIANT pages=purple")
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertTrue(final.startswith("501"), final)

    def test_aerapdf_fails(self):
        os.environ["LIB_AERAPDF"] = "--fail"
        f = self.ftp()
        f.sendcmd("SITE VARIANT pages=mono")
        prelim, final = self.ask(f, "SITE PREPARE /Letter.pdf")
        self.assertEqual(final, "451 aerapdf: damaged: no page tree")
        self.assertEqual([n for n in os.listdir(os.path.join(self.root, ".aera", "variants"))], [])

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
