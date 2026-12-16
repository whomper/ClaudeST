# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Real-world cases (AERA-Atari guidelines 1.7, decided 10 Dec 2026): the
gateways with traffic of a real size and shape beside the small fixtures of
each service's own tests. Everything is made here, from fixed seeds: no
one's mail, files or documents, and nothing fetched, except the real sites,
which run only with AERA_REAL_SITES=1 (they need the internet).

    python3 -m unittest discover -s gateway -p 'test_*.py'

docs/TESTING.md lists the cases and what each stands for.
"""

import base64
import email.policy
import gzip
import hashlib
import http.client
import io
import os
import random
import shutil
import socket
import sys
import tempfile
import threading
import time
import unittest
import zlib
from email.message import EmailMessage
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import quote

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import aeragate  # noqa: E402
import backupgate  # noqa: E402
import emailgate  # noqa: E402
import pdfgate  # noqa: E402
import test_emailgate as mailtest  # noqa: E402
import test_library as libtest  # noqa: E402
import test_pdfgate as pdftest  # noqa: E402
import webgate  # noqa: E402

try:
    from PIL import Image
except ImportError:
    Image = None

WORDS = ("the Atari Falcon reads its mail over the home network while the Gateway on the Pi speaks TLS "
         "to the world a page of the manual shows the blitter chip and the sound chip with the DSP "
         "beside them every letter of the budget is kept for the year and the backup runs at night").split()


def prose(rnd, n):
    return " ".join(rnd.choice(WORDS) for _ in range(n))


def photo(rnd, w, h, quality=85):
    """a JPEG with a photo's detail (noise over gradients), not a flat test card"""
    im = Image.effect_noise((w, h), 64).convert("RGB")
    grad = Image.linear_gradient("L").resize((w, h)).convert("RGB")
    im = Image.blend(im, grad, 0.5)
    out = io.BytesIO()
    im.save(out, "JPEG", quality=quality)
    return out.getvalue()


# ---- mail: a real-sized message, both ways, over TLS
def real_mail(rnd):
    """a message as a mail client sends one: a dozen Received lines, a
    DKIM signature, text and HTML, a 7 MB PDF and a photo as attachments,
    base64 in lines of 76, CR LF (about 12 MB on the wire)"""
    m = EmailMessage(policy=email.policy.SMTP)
    for i in range(12):
        m["Received"] = ("from relay%d.mail.example (relay%d.mail.example [192.0.2.%d]) by mx.example with ESMTPS "
                         "id %08x; Thu, 10 Dec 2026 06:%02d:00 +0000" % (i, i, i + 10, rnd.getrandbits(32), i))
    m["DKIM-Signature"] = "v=1; a=rsa-sha256; d=mail.example; s=s1; b=" + base64.b64encode(
        rnd.randbytes(256)).decode()
    m["From"] = "Dana Example <dana@mail.example>"
    m["To"] = "Atari Owner <owner@mail.example>"
    m["Subject"] = "The quarterly accounts, with the scans \u2013 r\u00e9sum\u00e9 attached"
    m["Date"] = "Thu, 10 Dec 2026 06:12:00 +0000"
    m["Message-ID"] = "<%032x@mail.example>" % rnd.getrandbits(128)
    m.set_content("\n\n".join(prose(rnd, 120) for _ in range(20)))
    m.add_alternative("<html><body>%s</body></html>" % "".join("<p>%s</p>" % prose(rnd, 120) for _ in range(20)),
                      subtype="html")
    m.add_attachment(b"%PDF-1.4\n" + rnd.randbytes(7 << 20), maintype="application", subtype="pdf",
                     filename="Accounts 2026.pdf")
    if Image is not None:
        m.add_attachment(photo(rnd, 2400, 1600), maintype="image", subtype="jpeg", filename="IMG_0042.JPG")
    return m.as_bytes()


class MailTest(unittest.TestCase):
    """emailgate: a 12 MB message fetched over IMAPS and sent over SMTP with
    STARTTLS, byte for byte, as EMail fetches and sends one"""

    @classmethod
    def setUpClass(cls):
        cls.msg = real_mail(random.Random(1))
        os.makedirs(mailtest.TMP, exist_ok=True)     # (test_emailgate removes it when it ends)
        cls.addClassCleanup(shutil.rmtree, mailtest.TMP, True)
        cls.cert, cls.key = mailtest.make_cert("real", "localhost", "DNS:localhost")
        cls.env = os.environ.get("SSL_CERT_FILE")
        os.environ["SSL_CERT_FILE"] = cls.cert
        good = mailtest.server_ctx(cls.cert, cls.key)
        msg = cls.msg
        cls.got = {}

        def imaps(c):
            with good.wrap_socket(c, server_side=True) as t:
                f = t.makefile("rb")
                t.sendall(b"* OK IMAP4rev1 ready\r\n")
                for line in iter(f.readline, b""):
                    tag, cmd = line.split(b" ", 2)[:2]
                    if cmd == b"FETCH":
                        t.sendall(b"* 1 FETCH (BODY[] {%d}\r\n" % len(msg) + msg + b")\r\n" + tag + b" OK done\r\n")
                    elif cmd == b"APPEND":
                        n = int(line.rsplit(b"{", 1)[1].split(b"}")[0])
                        t.sendall(b"+ go ahead\r\n")
                        data = f.read(n)
                        f.readline()
                        cls.got["append"] = data
                        t.sendall(tag + b" OK APPEND " + hashlib.sha256(data).hexdigest().encode() + b"\r\n")
                    else:
                        t.sendall(tag + b" OK\r\n")

        def smtp587(c):
            f = c.makefile("rb")
            c.sendall(b"220 mx.example ESMTP\r\n")
            f.readline()
            c.sendall(b"250-mx.example\r\n250-SIZE 52428800\r\n250 STARTTLS\r\n")
            f.readline()
            c.sendall(b"220 go ahead\r\n")
            with good.wrap_socket(c, server_side=True) as t:
                g = t.makefile("rb")
                for line in iter(g.readline, b""):
                    if line.startswith(b"EHLO"):
                        t.sendall(b"250-mx.example\r\n250-SIZE 52428800\r\n250 AUTH PLAIN\r\n")
                    elif line == b"DATA\r\n":
                        t.sendall(b"354 go on\r\n")
                        data = []
                        for l in iter(g.readline, b""):
                            if l == b".\r\n":
                                break
                            data.append(l[1:] if l.startswith(b"..") else l)
                        cls.got["data"] = b"".join(data)
                        t.sendall(b"250 2.0.0 queued\r\n")
                    elif line == b"QUIT\r\n":
                        t.sendall(b"221 bye\r\n")
                        return
                    else:
                        t.sendall(b"250 ok\r\n")

        cls.imap, cls.smtp = mailtest.Server(imaps), mailtest.Server(smtp587)
        cls.gates = []

    @classmethod
    def tearDownClass(cls):
        for s in [cls.imap, cls.smtp] + cls.gates:
            s.close()
        if cls.env is None:
            os.environ.pop("SSL_CERT_FILE", None)
        else:
            os.environ["SSL_CERT_FILE"] = cls.env

    def setUp(self):
        emailgate.Config.allow = []
        emailgate.Config.timeout = 30

    def gate(self, proto, port, starttls=False):
        s, _ = emailgate.listen(proto, "127.0.0.1", 0, (("localhost", port, starttls)))
        self.gates.append(s)
        c = socket.create_connection(("127.0.0.1", s.getsockname()[1]), timeout=30)
        self.addCleanup(c.close)
        return c, c.makefile("rb")

    def test_a_12_mb_message_fetched_and_appended(self):
        self.assertGreater(len(self.msg), 9 << 20)
        c, f = self.gate("imap", self.imap.port)
        self.assertEqual(f.readline(), b"* OK IMAP4rev1 ready\r\n")
        t0 = time.monotonic()
        c.sendall(b"a1 FETCH 1 BODY[]\r\n")
        self.assertEqual(f.readline(), b"* 1 FETCH (BODY[] {%d}\r\n" % len(self.msg))
        self.assertEqual(f.read(len(self.msg)), self.msg)
        self.assertEqual(f.readline() + f.readline(), b")\r\na1 OK done\r\n")
        c.sendall(b"a2 APPEND Sent {%d}\r\n" % len(self.msg))
        self.assertEqual(f.readline(), b"+ go ahead\r\n")
        c.sendall(self.msg + b"\r\n")
        self.assertEqual(f.readline(), b"a2 OK APPEND " + hashlib.sha256(self.msg).hexdigest().encode() + b"\r\n")
        self.assertLess(time.monotonic() - t0, 20)

    def test_a_12_mb_message_sent(self):
        c, f = self.gate("smtp", self.smtp.port, starttls=True)
        self.assertEqual(f.readline(), b"220 mx.example ESMTP\r\n")
        c.sendall(b"EHLO falcon\r\n")
        while not f.readline().startswith(b"250 "):
            pass
        for cmd in (b"MAIL FROM:<owner@mail.example> SIZE=%d" % len(self.msg), b"RCPT TO:<dana@mail.example>"):
            c.sendall(cmd + b"\r\n")
            self.assertEqual(f.readline(), b"250 ok\r\n")
        c.sendall(b"DATA\r\n")
        self.assertEqual(f.readline(), b"354 go on\r\n")
        stuffed = b"".join(b"." + l if l.startswith(b".") else l for l in self.msg.splitlines(True))
        c.sendall(stuffed + b".\r\n")
        self.assertEqual(f.readline(), b"250 2.0.0 queued\r\n")
        self.assertEqual(self.got["data"], self.msg)
        c.sendall(b"QUIT\r\n")
        self.assertEqual(f.readline(), b"221 bye\r\n")


# ---- PDF: a big document, 120 pages with photos
def big_pdf(rnd, pages=120, photos=40):
    """a scanned-and-typed manual's shape: text on every page, a photo on
    one page in three (JPEG, DCTDecode), about 20 MB"""
    objs = [b"<< /Type /Catalog /Pages 2 0 R >>", None,
            b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]
    pics = []
    for i in range(photos if Image is not None else 0):
        data = photo(rnd, 1200, 900)
        objs.append(b"<< /Type /XObject /Subtype /Image /Width 1200 /Height 900 /ColorSpace /DeviceRGB "
                    b"/BitsPerComponent 8 /Filter /DCTDecode /Length %d >>\nstream\n" % len(data) + data +
                    b"\nendstream")
        pics.append(len(objs))
    kids = []
    for n in range(1, pages + 1):
        lines = ["BT /F1 18 Tf 72 740 Td (Chapter %d) Tj ET" % n]
        y = 710
        for _ in range(40):
            lines.append("BT /F1 10 Tf 72 %d Td (%s) Tj ET" % (y, prose(rnd, 14)))
            y -= 15
        res = b"/Font << /F1 3 0 R >>"
        if pics and n % 3 == 0:
            p = pics[(n // 3) % len(pics)]
            lines.append("q 300 0 0 225 156 300 cm /Im1 Do Q")
            res += b" /XObject << /Im1 %d 0 R >>" % p
        body = "\n".join(lines).encode()
        objs.append(b"<< /Length %d >>\nstream\n" % len(body) + body + b"\nendstream")
        objs.append(b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents %d 0 R /Resources << %s >> >>"
                    % (len(objs), res))
        kids.append(len(objs))
    objs[1] = b"<< /Type /Pages /Kids [%s] /Count %d >>" % (b" ".join(b"%d 0 R" % k for k in kids), pages)
    out, offs = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n"), []
    for i, o in enumerate(objs, 1):
        offs.append(len(out))
        out += b"%d 0 obj\n" % i + o + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    out += b"".join(b"%010d 00000 n \n" % o for o in offs)
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, x)
    return bytes(out)


@unittest.skipIf(Image is None, "Pillow (python3-pil) for the photos")
class PdfTest(pdftest.Gate):
    """pdfgate: a 20 MB, 120-page PDF with 40 photos, as EPDF sends a big
    manual; with AERAPDF, through the real aerapdf (CI's Python 3.12)"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.pdf = big_pdf(random.Random(2))

    def test_a_big_pdf_whole(self):
        self.assertGreater(len(self.pdf), 12 << 20)
        t0 = time.monotonic()
        status, head, body = pdftest.final(pdftest.post(self.port, "?pages=mono&name=manual.pdf", self.pdf))
        self.assertEqual(status, 200)
        self.assertTrue(body.startswith(b"%PDF-converted"))
        self.assertLess(time.monotonic() - t0, 30)

    @unittest.skipUnless(os.environ.get("AERAPDF"), "AERAPDF names no real aerapdf")
    def test_a_big_pdf_through_the_real_aerapdf(self):
        real = os.path.abspath(os.environ["AERAPDF"])
        pdfgate.Config.aerapdf = real
        pdfgate.Config.fonts = os.path.abspath(os.environ.get("AERAPDF_FONTS", "/usr/share/fonts/truetype/liberation"))
        old, pdfgate.Config.seconds = pdfgate.Config.seconds, 600
        self.addCleanup(setattr, pdfgate.Config, "seconds", old)
        t0 = time.monotonic()
        status, head, body = pdftest.final(pdftest.post(self.port, "?pages=mono&page_width=640&name=manual.pdf",
                                                        self.pdf))
        self.assertEqual(status, 200, body[:200])
        self.assertTrue(body.startswith(b"%PDF"))
        self.assertGreaterEqual(body.count(b"/Type /Page") + body.count(b"/Type/Page"), 120)
        sys.stderr.write("\n  a 120-page manual through aerapdf: %.0f s, %d KB to %d KB\n"
                         % (time.monotonic() - t0, len(self.pdf) >> 10, len(body) >> 10))


# test_pdfgate's own cases aren't run twice: PdfTest keeps only its own
for _n in [n for n in dir(pdftest.Gate) if n.startswith("test_")]:
    if _n not in PdfTest.__dict__:
        setattr(PdfTest, _n, None)


# ---- the web: a real front page's size and shape
@unittest.skipIf(Image is None, "Pillow (python3-pil) for the photos")
class WebTest(unittest.TestCase):
    """webgate: a news front page as big sites make them (380 KB of HTML,
    gzipped, 40 KB of CSS, 24 photos up to 3000x2000 and a logo with
    alpha), each picture asked as EWeb asks for it"""

    @classmethod
    def setUpClass(cls):
        rnd = random.Random(3)
        pics = {}
        for i in range(24):
            w, h = [(3000, 2000), (1200, 800), (640, 360)][i % 3]
            pics["p%d.jpg" % i] = (photo(rnd, w, h), "image/jpeg")
        logo = Image.new("RGBA", (600, 200), (0, 0, 0, 0))
        logo.paste((200, 30, 30, 255), (20, 20, 580, 180))
        out = io.BytesIO()
        logo.save(out, "PNG")
        pics["logo.png"] = (out.getvalue(), "image/png")
        css = "".join(".c%d{margin:%dpx;color:#%06x;font:14px/1.4 sans-serif}\n" % (i, i % 20, rnd.getrandbits(24))
                      for i in range(800)).encode()
        art = "".join('<article class="c%d"><h2><a href="/a/%d">%s</a></h2><img src="/pic/p%d.jpg" '
                      'width="300"><p>%s</p></article>\n' % (i % 800, i, prose(rnd, 10), i % 24, prose(rnd, 300))
                      for i in range(240))
        page = ('<!doctype html><html lang="en"><head><meta charset="utf-8"><title>Front page</title>'
                '<link rel="stylesheet" href="/site.css"></head><body><img src="/pic/logo.png">%s</body></html>'
                % art).encode()
        cls.page, cls.css, cls.pics = page, css, pics

        class Site(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *a):
                pass

            def do_GET(self):
                if self.path == "/":
                    data, ctype = gzip.compress(page), "text/html; charset=utf-8"
                elif self.path == "/site.css":
                    data, ctype = gzip.compress(css), "text/css"
                elif self.path.startswith("/pic/") and self.path[5:] in pics:
                    data, ctype = pics[self.path[5:]]
                else:
                    data, ctype = b"none", "text/plain"
                self.send_response(200 if data != b"none" else 404)
                self.send_header("Content-Type", ctype)
                if ctype.startswith("text/") and data != b"none":
                    self.send_header("Content-Encoding", "gzip")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

        cls.site = ThreadingHTTPServer(("127.0.0.1", 0), Site)
        threading.Thread(target=cls.site.serve_forever, daemon=True).start()
        cls.allow_local = webgate.Config.allow_local
        webgate.Config.allow_local = True
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()
        cls.base = "http://127.0.0.1:%d" % cls.site.server_address[1]

    @classmethod
    def tearDownClass(cls):
        for s in (cls.site, cls.gw):
            s.shutdown()
            s.server_close()
        webgate.Config.allow_local = cls.allow_local

    def test_a_front_page_and_its_pictures(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=60)
        self.addCleanup(c.close)
        t0 = time.monotonic()
        c.request("GET", self.base + "/", headers={"Accept-Encoding": "gzip"})
        r = c.getresponse()
        data = r.read()
        self.assertEqual(r.status, 200)
        if r.getheader("Content-Encoding") == "gzip":
            data = gzip.decompress(data)
        self.assertEqual(data, self.page)
        self.assertGreater(len(self.page), 300 << 10)
        c.request("GET", self.base + "/site.css", headers={"Accept-Encoding": "gzip"})
        r = c.getresponse()
        self.assertEqual((r.status, gzip.decompress(r.read())), (200, self.css))
        sent = got = 0
        for name, (raw, _) in sorted(self.pics.items()):
            c.request("GET", self.base + "/pic/" + name, headers={"X-Gateway-Picture": "fit=300"})
            r = c.getresponse()
            out = r.read()
            self.assertEqual(r.status, 200, name)
            im = Image.open(io.BytesIO(out))
            self.assertLessEqual(im.size[0], 300, name)
            sent, got = sent + len(raw), got + len(out)
        self.assertLess(got * 10, sent)         # (what the Atari is sent: a tenth of the site's at most)
        self.assertLess(time.monotonic() - t0, 60)


@unittest.skipUnless(os.environ.get("AERA_REAL_SITES"), "AERA_REAL_SITES=1: real sites, over the internet")
class RealSitesTest(unittest.TestCase):
    """webgate with real sites: each page whole, as EWeb asks for it (with a
    User-Agent, as Wikipedia wants one)"""

    SITES = ("https://en.wikipedia.org/wiki/Atari_ST", "https://www.gov.uk/", "https://www.bbc.co.uk/news",
             "https://www.theguardian.com/uk", "https://www.python.org/", "https://news.ycombinator.com/")

    @classmethod
    def setUpClass(cls):
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.gw.shutdown()
        cls.gw.server_close()

    def test_real_sites(self):
        for url in self.SITES:
            with self.subTest(url=url):
                c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=60)
                try:
                    c.request("GET", url, headers={"Accept-Encoding": "gzip", "User-Agent": "Mozilla/5.0 (Atari Falcon; EWeb)"})
                    r = c.getresponse()
                    data = r.read()
                finally:
                    c.close()
                if r.getheader("Content-Encoding") == "gzip":
                    data = gzip.decompress(data)
                self.assertEqual(r.status, 200, url)
                self.assertIn(b"<html", data[:4096].lower(), url)
                self.assertGreater(len(data), 10 << 10, url)


# ---- backups: a real disk's worth
PIECE = 32768                   # EBackup's piece to the Gateway (8 KB only on a 1 MB machine)
def real_disk(rnd):
    """an Atari's C: and D: as they are: GEM and AUTO, a few programs,
    thousands of small documents and pictures, some MOD files and two
    big archives (about 30 MB, 2,000 files)"""
    files = {}
    for i in range(12):
        files["C:\\AUTO\\PROG%02d.PRG" % i] = rnd.randbytes(rnd.randint(2000, 60000))
    for i in range(30):
        files["C:\\GEMSYS\\GEM%02d.RSC" % i] = rnd.randbytes(rnd.randint(500, 20000))
    for d in range(40):
        for i in range(40):
            name = "D:\\DOCS\\Y%04d\\LETTER%02d.TXT" % (1990 + d, i)
            files[name] = prose(rnd, rnd.randint(40, 900)).encode("latin-1")
    for i in range(300):
        files["D:\\PICTURES\\PIC%03d.PI1" % i] = rnd.randbytes(32034)
    for i in range(60):
        files["D:\\MUSIC\\SONG%02d.MOD" % i] = rnd.randbytes(rnd.randint(40000, 300000))
    for i in range(2):
        files["D:\\ARCHIVE\\OLD%d.ZIP" % i] = rnd.randbytes(rnd.randint(2 << 20, 4 << 20))
    return {p: (data, 0x5588, 0x9000) for p, data in files.items()}


class BackupTest(unittest.TestCase):
    """backupgate: a whole disk backed up as EBackup does it (the last
    version's manifest first, 32 KB pieces, the list in parts of 32 KB at
    most; EBackup's review), then a night's changes, and files restored
    byte for byte from both versions"""

    @classmethod
    def setUpClass(cls):
        cls.store = tempfile.mkdtemp(prefix="backupgate-real-")
        cls.saved = (backupgate.Config.store, backupgate.Config.reserve, backupgate.Config.allow,
                     aeragate.DASH_SOCKET, aeragate.say)
        backupgate.Config.store, backupgate.Config.reserve, backupgate.Config.allow = cls.store, 0, []
        aeragate.DASH_SOCKET, aeragate.say = "", lambda *w: None
        cls.srv = ThreadingHTTPServer(("127.0.0.1", 0), backupgate.Handler)
        cls.srv.daemon_threads = True
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.srv.server_close()
        (backupgate.Config.store, backupgate.Config.reserve, backupgate.Config.allow,
         aeragate.DASH_SOCKET, aeragate.say) = cls.saved
        shutil.rmtree(cls.store, ignore_errors=True)

    def setUp(self):
        self.c = http.client.HTTPConnection("127.0.0.1", self.srv.server_address[1], timeout=30)
        self.addCleanup(self.c.close)

    def req(self, method, path, body=None):
        self.c.request(method, path, body=body)
        r = self.c.getresponse()
        return r.status, r.read()

    def q(self, **kw):
        return "&".join("%s=%s" % (k, quote(str(v), safe="", encoding="latin-1")) for k, v in kw.items())

    def backup(self, files, send, whole=False, s="Whole disk"):
        a = "Falcon"
        st, _ = self.req("GET", "/v1/manifest?" + self.q(a=a, s=s))     # (the last version's list first)
        self.assertIn(st, (200, 404))
        self.assertEqual(self.req("POST", "/v1/begin?" + self.q(a=a, s=s), b"")[0], 200)
        for p in send:
            data, date, tm = files[p]
            off = 0
            if whole:
                # EBackup 0.9 to backupgate 1.3: the file in one put, the
                # Gateway's own CRC (over 1 MB: to the disk as it comes)
                args = dict(a=a, s=s, p=p, off=0, size=len(data), date=date, time=tm, attr=0x20)
                st, out = self.req("POST", "/v1/put?" + self.q(**args), data)
                self.assertEqual((st, out), (200, b"safe\n"), p)
                continue
            while True:
                b = data[off:off + PIECE]
                args = dict(a=a, s=s, p=p, off=off, size=len(data), date=date, time=tm, attr=0x20)
                last = off + len(b) >= len(data)
                if last:
                    args["crc"] = "%08x" % (zlib.crc32(data) & 0xFFFFFFFF)
                st, out = self.req("POST", "/v1/put?" + self.q(**args), b)
                self.assertEqual(st, 200, out)
                if last:
                    self.assertEqual(out, b"safe\n")
                    break
                off += len(b)
        # the list after the puts, in parts of at most 32 KB cut at a line,
        # first=1 on the first part alone (as EBackup sends a whole disk's)
        lst = "".join("%d\t%d\t%d\t%d\t%s\n" % (len(d), date, tm, 0x20, p)
                      for p, (d, date, tm) in files.items()).encode("latin-1")
        parts = 0
        while lst:
            cut = len(lst) if len(lst) <= 32768 - 600 else lst.rindex(b"\n", 0, 32768 - 600) + 1
            args = dict(a=a, s=s, first=1) if not parts else dict(a=a, s=s)
            st, out = self.req("POST", "/v1/list?" + self.q(**args), lst[:cut])
            self.assertEqual(st, 200, out)
            lst, parts = lst[cut:], parts + 1
        self.parts = parts
        st, out = self.req("POST", "/v1/commit?" + self.q(a=a, s=s, keep=5), b"")
        self.assertEqual(st, 200, out)
        return out.decode().split()[0]

    def restored(self, v, p, s="Whole disk"):
        st, out = self.req("GET", "/v1/file?" + self.q(a="Falcon", s=s, v=v, p=p))
        self.assertEqual(st, 200, p)
        return out

    def test_a_whole_disk_then_a_nights_changes(self):
        rnd = random.Random(4)
        one = real_disk(rnd)
        self.assertGreater(len(one), 1900)
        self.assertGreater(sum(len(d) for d, _, _ in one.values()), 25 << 20)
        t0 = time.monotonic()
        v1 = self.backup(one, list(one))
        self.assertGreaterEqual(self.parts, 3)              # (a whole disk's list comes in parts)
        first = time.monotonic() - t0
        two = dict(one)
        changed = sorted(rnd.sample(sorted(one), 25))
        for p in changed:
            two[p] = (rnd.randbytes(len(one[p][0]) + 100), 0x5589, 0x9100)
        for p in sorted(rnd.sample(sorted(set(one) - set(changed)), 3)):
            del two[p]
        for i in range(3):
            two["D:\\DOCS\\Y2026\\NEW%d.TXT" % i] = (prose(rnd, 200).encode(), 0x5589, 0x9100)
        new = changed + ["D:\\DOCS\\Y2026\\NEW%d.TXT" % i for i in range(3)]
        t0 = time.monotonic()
        v2 = self.backup(two, new)
        self.assertLess(time.monotonic() - t0, first)       # (only what changed went over)
        for p in changed[:5] + ["D:\\ARCHIVE\\OLD0.ZIP", "C:\\AUTO\\PROG00.PRG"]:
            self.assertEqual(self.restored(v1, p), one[p][0], p)
            self.assertEqual(self.restored(v2, p), two[p][0], p)

    def test_a_whole_disk_each_file_whole(self):
        """EBackup 0.9's way with backupgate 1.3: each file in one put,
        without its CRC (the Gateway takes its own); the big archives go to
        the disk as they come; every file restored byte for byte"""
        one = real_disk(random.Random(7))
        v = self.backup(one, list(one), whole=True, s="Sent whole")
        for p in ("D:\\ARCHIVE\\OLD0.ZIP", "D:\\ARCHIVE\\OLD1.ZIP", "D:\\MUSIC\\SONG00.MOD",
                  "D:\\DOCS\\Y1990\\LETTER00.TXT"):
            self.assertEqual(self.restored(v, p, s="Sent whole"), one[p][0], p)


# ---- the Library: a real shelf of documents
class LibraryShelfTest(libtest.LibraryTest):
    """the Library with 400 documents in 20 folders, each of 10 to 60 pages
    of text: the window's lists, the search and a 40 MB document stored and
    sent back"""

    def setUp(self):
        super().setUp()
        rnd = random.Random(5)
        for i in range(400):
            pages = [prose(rnd, 120) for _ in range(rnd.randint(10, 60))]
            self.put("Shelf %02d/%s %03d.pdf" % (i % 20, rnd.choice(("Manual", "Letter", "Magazine", "Notes")), i),
                     libtest.pdf(*pages, title="Document %d" % i))
        self.lib.scan()
        self.lib.index_waiting()

    def test_the_shelf(self):
        f = self.ftp()
        self.assertGreaterEqual(self.lib.count(), 403)
        for cmd, want in (("SITE FIND TITLE 0 50", "226 found 403 ready 403"),
                          ("SITE FIND TITLE 0 50 manu", None),
                          ("SITE SEARCH 0 50 blitter chip", None),
                          ("MLSD /Shelf 07", None)):
            t0 = time.monotonic()
            rows, resp = self.lines(f, cmd)
            took = time.monotonic() - t0
            self.assertTrue(rows, cmd)
            if want:
                self.assertEqual(resp, want)
            self.assertLess(took, 3, cmd)
        big = libtest.pdf(*[prose(random.Random(6), 40)] * 10, extra="x" * (40 << 20))
        t0 = time.monotonic()
        self.assertTrue(self.store(f, "/Shelf 01/Big scan.pdf", big, 0).startswith("226 stored"))
        self.assertEqual(hashlib.sha256(self.get(f, "RETR /Shelf 01/Big scan.pdf")).digest(),
                         hashlib.sha256(big).digest())
        self.assertLess(time.monotonic() - t0, 60)


# test_library's own cases aren't run twice: the shelf keeps only its own
for _n in [n for n in dir(libtest.LibraryTest) if n.startswith("test_")]:
    if _n not in LibraryShelfTest.__dict__:
        setattr(LibraryShelfTest, _n, None)

if __name__ == "__main__":
    unittest.main()
