# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Word files made PDFs (decided 3 Dec 2026): which files are Word
documents, word.Converter against a stand-in aera-word on a socket (one
at a time, a waiting document before background work, which gives way),
and wordconv.py, aera-word itself, with the real LibreOffice where there
is one (AERA_SOFFICE, or soffice on the PATH)."""

import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import word  # noqa: E402
import wordconv  # noqa: E402

OLE = word.OLE


def docx(paragraphs, pages=None):
    """a .docx made here: one paragraph each (and the page count Word wrote, if given)"""
    import io
    body = "".join("<w:p><w:r><w:t>%s</w:t></w:r></w:p>" % p for p in paragraphs)
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        z.writestr("[Content_Types].xml",
                   '<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/'
                   '2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-'
                   'package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Override '
                   'PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.'
                   'wordprocessingml.document.main+xml"/></Types>')
        z.writestr("_rels/.rels",
                   '<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/'
                   'package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/'
                   'officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>')
        z.writestr("word/document.xml",
                   '<?xml version="1.0" encoding="UTF-8"?><w:document xmlns:w="http://schemas.openxmlformats.org/'
                   'wordprocessingml/2006/main"><w:body>%s</w:body></w:document>' % body)
        if pages:
            z.writestr("docProps/app.xml", "<Properties><Pages>%d</Pages></Properties>" % pages)
    return out.getvalue()


class StandIn:
    """aera-word on a socket: a .docx's paragraphs made the Library tests'
    stand-in PDF ("PAGE: ..." a paragraph), a .doc one page "PAGE: old";
    answers "error ..." for anything else, or as told (self.error), after
    self.delay seconds; notes each document and whether it went to the
    end (self.done) or was given up (self.gone)"""

    def __init__(self, path):
        self.path = path
        self.delay, self.error = 0, None
        self.seen, self.done, self.gone = [], 0, 0
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(path)
        self.srv.listen(4)
        threading.Thread(target=self.serve, daemon=True).start()

    def close(self):
        self.srv.close()
        try:
            os.remove(self.path)
        except OSError:
            pass

    def serve(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()

    def one(self, c):
        data = b""
        while True:
            b = c.recv(65536)
            if not b:
                break
            data += b
        self.seen.append(data)
        end = time.monotonic() + self.delay
        while time.monotonic() < end:
            if wordconv.hung_up(c.fileno()):      # (as aera-word: the one who asked gone)
                self.gone += 1
                c.close()
                return
            time.sleep(0.05)
        try:
            if self.error:
                c.sendall(b"error " + self.error.encode() + b"\n")
            elif data.startswith(OLE):
                c.sendall(b"ok\n%PDF-1.4\nPAGE: old\n")
            elif word.word_bytes(data):
                with zipfile.ZipFile(__import__("io").BytesIO(data)) as z:
                    paras = re.findall(r"<w:t>(.*?)</w:t>", z.read("word/document.xml").decode())
                c.sendall(b"ok\n%PDF-1.4\n" + "".join("PAGE: %s\n" % p for p in paras).encode())
            else:
                c.sendall(b"error LibreOffice couldn't read it\n")
            self.done += 1
        except OSError:
            self.gone += 1
        finally:
            c.close()


class Kinds(unittest.TestCase):
    def test_which_files_are_word(self):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)

        def put(name, data):
            p = os.path.join(d, name)
            with open(p, "wb") as f:
                f.write(data)
            return p
        self.assertTrue(word.is_word(put("a.docx", docx(["x"]))))
        self.assertTrue(word.is_word(put("B.DOC", OLE + b"rest")))
        self.assertFalse(word.is_word(put("c.docx", b"PK\x03\x04 not a zip")))
        z = os.path.join(d, "d.docx")
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("xl/workbook.xml", "<x/>")             # (a zip, but not Word's)
        self.assertFalse(word.is_word(z))
        self.assertFalse(word.is_word(put("e.doc", b"plain words")))
        self.assertFalse(word.is_word(put("f.txt", docx(["x"]))))          # (by its name too)
        self.assertTrue(word.word_bytes(docx(["x"])))
        self.assertTrue(word.word_bytes(OLE))
        self.assertFalse(word.word_bytes(b"%PDF-1.4"))


class Converting(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d, True)
        self.fg = StandIn(os.path.join(self.d, "fg.sock"))
        self.bg = StandIn(os.path.join(self.d, "bg.sock"))
        self.addCleanup(self.fg.close)
        self.addCleanup(self.bg.close)
        self.conv = word.Converter(self.fg.path, self.bg.path, seconds=30)
        self.src = os.path.join(self.d, "in.docx")
        with open(self.src, "wb") as f:
            f.write(docx(["first", "second"]))

    def test_made(self):
        out = os.path.join(self.d, "out.pdf")
        self.conv.to_pdf(self.src, out)
        with open(out, "rb") as f:
            self.assertEqual(f.read(), b"%PDF-1.4\nPAGE: first\nPAGE: second\n")
        self.assertEqual(len(self.fg.seen), 1)
        self.assertEqual(self.bg.seen, [])

    def test_refused_and_missing(self):
        self.fg.error = "LibreOffice couldn't read it"
        with self.assertRaises(word.WordError) as e:
            self.conv.to_pdf(self.src, os.path.join(self.d, "out.pdf"))
        self.assertEqual(str(e.exception), "LibreOffice couldn't read it")
        self.assertFalse(os.path.exists(os.path.join(self.d, "out.pdf")))
        none = word.Converter(os.path.join(self.d, "none.sock"), os.path.join(self.d, "none-bg.sock"))
        self.assertFalse(none.available())
        with self.assertRaises(word.WordError) as e:
            none.to_pdf(self.src, os.path.join(self.d, "out.pdf"))
        self.assertEqual(str(e.exception), "no LibreOffice on the Gateway")

    def test_a_waiting_document_goes_first(self):
        """background work under way gives way at once to a document
        someone waits for (its connection closed), which is made first"""
        self.bg.delay = 20
        put_off = []

        def background():
            try:
                self.conv.to_pdf(self.src, os.path.join(self.d, "bg.pdf"), background=True)
            except word.PutOff:
                put_off.append(True)
        t = threading.Thread(target=background)
        t.start()
        while not self.bg.seen:
            time.sleep(0.05)
        t0 = time.monotonic()
        self.conv.to_pdf(self.src, os.path.join(self.d, "fg.pdf"))
        self.assertLess(time.monotonic() - t0, 5)
        t.join(10)
        self.assertEqual(put_off, [True])
        self.assertTrue(os.path.exists(os.path.join(self.d, "fg.pdf")))
        self.assertFalse(os.path.exists(os.path.join(self.d, "bg.pdf")))
        deadline = time.monotonic() + 5
        while not self.bg.gone and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertEqual((self.bg.gone, self.bg.done), (1, 0))       # (aera-word saw the close)

    def test_background_waits_for_one_waiting(self):
        self.fg.delay = 1.5
        order = []

        def waiting():
            self.conv.to_pdf(self.src, os.path.join(self.d, "fg.pdf"))
            order.append("fg")
        t = threading.Thread(target=waiting)
        t.start()
        while not self.fg.seen:
            time.sleep(0.05)
        self.conv.to_pdf(self.src, os.path.join(self.d, "bg.pdf"), background=True)
        order.append("bg")
        t.join()
        self.assertEqual(order, ["fg", "bg"])


SOFFICE = os.environ.get("AERA_SOFFICE") or shutil.which("soffice")


@unittest.skipUnless(SOFFICE, "LibreOffice (soffice) isn't here")
class RealLibreOffice(unittest.TestCase):
    """wordconv.py, aera-word, with the real LibreOffice: a .docx made here
    becomes a PDF, its profile kept for the next; anything else refused"""

    def test_a_docx(self):
        state = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, state)
        old = wordconv.SOFFICE
        wordconv.SOFFICE = SOFFICE
        self.addCleanup(setattr, wordconv, "SOFFICE", old)
        made, why = wordconv.convert(docx(["The harbour at dusk", "a second line"]), state)
        self.assertIsNone(why)
        self.assertTrue(made.startswith(b"%PDF-"))
        self.assertEqual(len(re.findall(rb"/Type\s*/Page(?![s\w])", made)), 1)
        self.assertTrue(os.path.isdir(os.path.join(state, "profile")))
        made, why = wordconv.convert(docx(["again"]), state)
        self.assertIsNone(why)
        self.assertEqual(wordconv.convert(b"plain words", state), (None, "LibreOffice couldn't read it"))
        self.assertEqual(wordconv.convert(b"x" * (wordconv.MOST + 1), state)[1],
                         "the Word file is too big (100 MB at most)")

    def test_through_its_socket(self):
        """wordconv.py as systemd runs it: the document on stdin, the answer
        on stdout, a socket both"""
        a, b = socket.socketpair()
        env = dict(os.environ, AERA_SOFFICE=SOFFICE, STATE_DIRECTORY=tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, env["STATE_DIRECTORY"])
        p = subprocess.Popen([sys.executable, wordconv.__file__], stdin=b, stdout=b, env=env)
        b.close()
        a.sendall(docx(["through the socket"]))
        a.shutdown(socket.SHUT_WR)
        got = b""
        while True:
            buf = a.recv(65536)
            if not buf:
                break
            got += buf
        a.close()
        p.wait(150)
        self.assertTrue(got.startswith(b"ok\n%PDF-"), got[:40])


if __name__ == "__main__":
    unittest.main()


class DocxTextTest(unittest.TestCase):
    def test_words_read_as_they_stand(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "a.docx")
            with open(p, "wb") as f:
                f.write(docx(["the committee met", "Tom &amp; Jerry"]))
            self.assertEqual(word.docx_text(p), "the committee met\nTom & Jerry")
            self.assertIsNone(word.docx_pages(p))
            import zipfile as zf
            with zf.ZipFile(p, "a") as z:
                z.writestr("docProps/app.xml", "<Properties><Pages>3</Pages></Properties>")
            self.assertEqual(word.docx_pages(p), 3)
            with open(p, "wb") as f:
                f.write(b"not a zip")
            self.assertIsNone(word.docx_text(p))
