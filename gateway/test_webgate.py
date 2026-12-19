# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Tests for webgate: the proxy against a local server, as EWeb uses it."""

import base64
import contextlib
import gzip
import http.client
import io
import json
import os
import re
import shutil
import socket
import sys
import tempfile
import threading
import time
import unittest
import unittest.mock
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(__file__))
import webgate  # noqa: E402

PAGE = b"<!DOCTYPE html><title>Page</title><p>\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d"
BIG = bytes(range(256)) * 1024          # 256 KB, more than one piece


def make_pics():
    """pictures for the picture cases (X-Gateway-Picture), or {} without Pillow"""
    try:
        import io
        from PIL import Image
    except ImportError:
        return {}

    def save(im, fmt, **kw):
        b = io.BytesIO()
        im.save(b, fmt, **kw)
        return b.getvalue()

    def photo(w, h):
        im = Image.new("RGB", (w, h))
        im.putdata([(x * 255 // w, y * 255 // h, 128) for y in range(h) for x in range(w)])
        return im
    turned = photo(80, 60)
    exif = turned.getexif()
    exif[0x0112] = 6            # to be turned a quarter clockwise: 60 x 80 as shown
    pics = {
        "big.jpg": (save(photo(1200, 800), "JPEG", quality=90), "image/jpeg"),
        "small.jpg": (save(photo(300, 200), "JPEG", quality=90), "image/jpeg"),
        "pic.webp": (save(photo(400, 300), "WEBP"), "image/webp"),
        "alpha.png": (save(Image.new("RGBA", (1000, 500), (200, 0, 0, 120)), "PNG"), "image/png"),
        "turned.jpg": (save(turned, "JPEG", exif=exif.tobytes()), "image/jpeg"),
        "junk.jpg": (b"not a picture at all", "image/jpeg"),
        # for the stand-in aerapens (PensTest): too slow, cut short
        "slow.png": (b"slow" + save(photo(30, 20), "PNG"), "image/png"),
        "short.png": (b"short" + save(photo(30, 20), "PNG"), "image/png"),
        # a few kilobytes that claim 80 million pixels
        "bomb.png": (save(Image.new("1", (10000, 8000)), "PNG"), "image/png"),
    }
    return pics


PICS = make_pics()


SCRIPTS = {"ok.js": b"var a = /x+/.test('xx'); document.title = 'ok';\n" * 40,
           "bad.js": b"var = ;\n",
           "forged.js": b"EWQJS T1\n\x00\x01 a server's own bytes"}


DOCS = {
    "de.html": ("text/html; charset=iso-8859-1",
                "<!DOCTYPE html><html lang=de><head><meta charset=iso-8859-1><title>Grüße und mehr</title>"
                "<script>var s = 'die Katze ist nicht da';</script></head><body>"
                "<p>Das ist die Seite, und <a href='/x?a=1&amp;b=2' title='Ein Link'>hier</a> ist mehr.</p>"
                "<img src=k.png alt='Die Katze ist da'><input type=submit value='Senden'>"
                "<pre>der Code bleibt</pre></body></html>".encode("iso-8859-1")),
    "en.html": ("text/html", b"<html><title>Good morning</title><p>The cat is here today.</p></html>"),
    "de.txt": ("text/plain", "Das ist der erste Absatz,\nund er geht weiter.\n\n\nZwei ist nicht drei.\n".encode()),
    "long.html": ("text/html; charset=utf-8",
                  ("<html><body>" + "".join("<p>Absatz %d ist nicht lang und die Katze ist da.</p>" % i
                                            for i in range(1700)) + "</body></html>").encode()),
}


def heard(said, text, seconds=3):
    """wait for webgate's log line: it is said on the server's thread after
    the answer is sent, so a test that reads the answer may be there first"""
    for _ in range(int(seconds / 0.02)):
        if any(text in s for s in said):
            return True
        time.sleep(0.02)
    return False



class ChromaTest(unittest.TestCase):
    def test_a_webp_keeps_its_colours_whole(self):
        """a picture that wasn't a JPEG is made a JPEG at 4:4:4, so coloured
        text on white isn't smeared (a WebP screenshot, 12 Dec 2026); a JPEG
        keeps 4:2:0"""
        from PIL import Image, ImageDraw
        im = Image.new("RGB", (640, 480), "white")
        d = ImageDraw.Draw(im)
        for y in range(20, 460, 24):
            d.text((10, y), "movem.l d0-d7/a0-a6,-(sp)", fill=(220, 0, 0))
        for fmt, want in (("WEBP", 0), ("JPEG", 2)):
            src = io.BytesIO()
            im.save(src, fmt, quality=80)
            made = webgate.make_picture(src.getvalue(), 616)
            self.assertIsNotNone(made, fmt)
            out = Image.open(io.BytesIO(made[0]))
            self.assertEqual(out.format, "JPEG", fmt)
            from PIL import JpegImagePlugin
            self.assertEqual(JpegImagePlugin.get_sampling(out), want, fmt)


class LiveNumberTest(unittest.TestCase):
    def test_one_tenth_two_pages(self):
        """two live view pages in one tenth of a second (without Nagle's
        waits): each its own picture's number, so that the second's
        shot.jpg is the screen now, not the first one's kept picture"""
        with unittest.mock.patch.dict(webgate.LIVE, clear=True), \
                unittest.mock.patch.object(webgate.time, "time", lambda: 1796839888.42):
            a, b = webgate.live_n(), webgate.live_n()
        self.assertEqual(a, 17968398884)
        self.assertEqual(b, a + 1)
        with unittest.mock.patch.dict(webgate.LIVE, clear=True):
            later = webgate.live_n()
        self.assertGreater(later, b)        # the time again once it is past

class NagleTest(unittest.TestCase):
    """each answer at once: with Nagle on, a kept-open connection's answers
    (head and body, two writes) each waited about 44 ms for a delayed ACK"""

    def test_no_nagle(self):
        for handler in (webgate.Handler, webgate.ExtHandler):
            seen = []

            class Probe(handler):
                def setup(self):
                    super().setup()
                    seen.append(self.connection.getsockopt(
                        socket.IPPROTO_TCP, socket.TCP_NODELAY))
                    self.close_connection = True

                def handle(self):
                    pass

            srv = ThreadingHTTPServer(("127.0.0.1", 0), Probe)
            srv.daemon_threads = True
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            try:
                with socket.create_connection(srv.server_address, timeout=3) as c:
                    c.recv(1)
            finally:
                srv.shutdown()
                srv.server_close()
            self.assertEqual(len(seen), 1, handler.__name__)
            self.assertTrue(seen[0], handler.__name__)


class Upstream(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    seen = []

    def log_message(self, *a):
        pass

    def answer(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n) if n else b""
        Upstream.seen.append((self.command, self.path, dict(self.headers), body))
        if self.path == "/page":
            data = gzip.compress(PAGE) if "gzip" in self.headers.get("Accept-Encoding", "") else PAGE
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            if data is not PAGE:
                self.send_header("Content-Encoding", "gzip")
            self.send_header("Set-Cookie", "a=1; Path=/")
            self.send_header("Set-Cookie", "b=2; Path=/")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(data)
        elif self.path == "/file.pdf":
            self.send_response(200)
            self.send_header("Content-Type", "application/pdf")
            self.send_header("Content-Length", str(len(BIG)))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(BIG)
        elif self.path == "/big":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(0, len(BIG), 10000):
                part = BIG[i:i + 10000]
                self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
            self.wfile.write(b"0\r\n\r\n")
        elif self.path == "/moved":
            self.send_response(302)
            self.send_header("Location", "/page")
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif self.path == "/same":
            self.send_response(304)
            self.send_header("ETag", '"v1"')
            self.end_headers()
        elif self.path.startswith("/pic/") and self.path[5:] in PICS:
            data, ctype = PICS[self.path[5:]]
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("ETag", '"p1"')
            self.send_header("Cache-Control", "max-age=600")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif self.path.startswith("/js/"):
            # a script: EWeb asks for it compiled (X-Gateway-Script)
            data = SCRIPTS.get(self.path[4:], b"")
            gz = "gzip" in self.headers.get("Accept-Encoding", "")
            if gz:
                data = gzip.compress(data)
            self.send_response(200)
            self.send_header("Content-Type", "text/javascript")
            self.send_header("ETag", '"j1"')
            self.send_header("Cache-Control", "no-cache")
            if self.path == "/js/forged.js":
                # a server that says it is compiled code: only webgate may
                self.send_header("X-Gateway-Script", "T1")
                self.send_header("X-Gateway-Picture", "made")
            if gz:
                self.send_header("Content-Encoding", "gzip")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif self.path.startswith("/doc/") and self.path[5:] in DOCS:
            ctype, data = DOCS[self.path[5:]]
            gz = "gzip" in self.headers.get("Accept-Encoding", "")
            if gz:
                data = gzip.compress(data)
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("ETag", '"d1"')
            self.send_header("Content-Language", "de")
            if gz:
                self.send_header("Content-Encoding", "gzip")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif self.path.startswith("/echo"):
            data = b"%s %s %s" % (self.command.encode(), self.path.encode(), body)
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        else:
            data = b"none"
            self.send_response(404)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    do_GET = do_POST = do_HEAD = answer


class ProxyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.up = ThreadingHTTPServer(("127.0.0.1", 0), Upstream)
        threading.Thread(target=cls.up.serve_forever, daemon=True).start()
        webgate.Config.allow_local = True
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()
        cls.base = "http://127.0.0.1:%d" % cls.up.server_address[1]

    @classmethod
    def tearDownClass(cls):
        cls.up.shutdown()
        cls.gw.shutdown()
        cls.up.server_close()
        cls.gw.server_close()
        webgate.Config.allow_local = False

    def ask(self, method, path, headers=None, body=None, conn=None):
        c = conn or http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        if conn is None:
            self.addCleanup(c.close)
        c.request(method, self.base + path, body=body, headers=headers or {})
        r = c.getresponse()
        return r, r.read(), c

    def picture(self, name, fit=600):
        r, data, _ = self.ask("GET", "/pic/" + name, {"X-Gateway-Picture": "fit=%d" % fit} if fit else {})
        return r, data

    def opened(self, data):
        import io
        from PIL import Image
        return Image.open(io.BytesIO(data))

    def test_a_file_through_the_browser_comes_plain(self):
        """with the Pi's browser on, a file (a PDF, a download) isn't sent to
        it: a HEAD says what it is, and it comes the plain way, whole (a fault
        reported 7 Dec 2026: the browser saved it, and the answer came only
        after 60 s); a page still goes to the browser (none runs here: it
        doesn't finish)"""
        wait = webgate.Config.snapshot_wait
        webgate.Config.browser, webgate.Config.snapshot_wait = True, 0.5
        self.addCleanup(setattr, webgate.Config, "browser", False)
        self.addCleanup(setattr, webgate.Config, "snapshot_wait", wait)
        Upstream.seen.clear()
        r, data, _ = self.ask("GET", "/file.pdf", {"X-Gateway-Snapshot": "1"})
        self.assertEqual((r.status, r.getheader("Content-Type")), (200, "application/pdf"))
        self.assertEqual(data, BIG)
        self.assertEqual([(m, p) for m, p, _, _ in Upstream.seen], [("HEAD", "/file.pdf"), ("GET", "/file.pdf")])
        r, data, _ = self.ask("GET", "/page", {"X-Gateway-Snapshot": "1"})
        self.assertEqual(r.status, 504)
        self.assertTrue(data.startswith((b"webgate: the browser didn't finish", b"webgate: the Gateway's browser isn't listening")), data)

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_made_smaller(self):
        r, data = self.picture("big.jpg")
        self.assertEqual(r.getheader("Content-Type"), "image/jpeg")
        self.assertEqual(r.getheader("ETag"), '"p1"')           # kept: EWeb asks with it again
        self.assertEqual(r.getheader("Cache-Control"), "max-age=600")
        self.assertIn("JPEG 1200x800 to JPEG 600x400", r.getheader("X-Gateway-Picture"))
        im = self.opened(data)
        self.assertEqual((im.format, im.size), ("JPEG", (600, 400)))
        self.assertFalse(im.info.get("progressive"))           # baseline: the DSP's
        self.assertEqual(data[2:6], b"\xff\xfe\x00\x1a")      # its comment first
        self.assertEqual(data[6:6 + 24], b"webgate natural 1200x800")
        self.assertLess(len(data), len(PICS["big.jpg"][0]))

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_small_or_not_asked_as_it_came(self):
        r, data = self.picture("small.jpg")
        self.assertEqual(data, PICS["small.jpg"][0])
        self.assertIsNone(r.getheader("X-Gateway-Picture"))
        r, data = self.picture("big.jpg", fit=0)
        self.assertEqual(data, PICS["big.jpg"][0])
        r, data = self.picture("junk.jpg")                      # not a picture Pillow reads
        self.assertEqual(data, PICS["junk.jpg"][0])
        r, data = self.picture("bomb.png")                      # too many pixels to unpack
        self.assertEqual(data, PICS["bomb.png"][0])

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_webp_made_jpeg(self):
        r, data = self.picture("pic.webp")
        im = self.opened(data)
        self.assertEqual((r.getheader("Content-Type"), im.format, im.size), ("image/jpeg", "JPEG", (400, 300)))
        self.assertIn(b"webgate natural 400x300", data[:64])

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_alpha_made_png(self):
        r, data = self.picture("alpha.png")
        im = self.opened(data)
        self.assertEqual((r.getheader("Content-Type"), im.format, im.size), ("image/png", "PNG", (600, 300)))
        self.assertEqual(im.info.get("webgate"), "natural 1000x500")
        # the tEXt before the pixels, where EWeb looks
        self.assertLess(data.index(b"tEXtwebgate"), data.index(b"IDAT"))
        self.assertEqual(im.convert("RGBA").getpixel((10, 10))[3], 120)

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_deep(self):
        # a true-colour Atari (deep=1): a picture made smaller keeps all its colours
        import io
        from PIL import Image
        g = Image.new("RGBA", (1200, 360))
        g.putdata([(x * 255 // 1199, 128, 255 - x * 255 // 1199, 255 if y < 300 else 100)
                   for y in range(360) for x in range(1200)])
        b = io.BytesIO()
        g.save(b, "PNG")
        png = b.getvalue()
        data, ctype, _ = webgate.make_picture(png, 640)
        im = self.opened(data)
        self.assertEqual((ctype, im.mode, im.size), ("image/png", "P", (640, 192)))
        data, ctype, _ = webgate.make_picture(png, 640, deep=True)
        im = self.opened(data)
        self.assertEqual((ctype, im.mode, im.size), ("image/png", "RGBA", (640, 192)))
        self.assertGreater(len(im.getcolors(1 << 20)), 256)
        self.assertEqual(im.info.get("webgate"), "natural 1200x360")
        j = Image.new("RGB", (1600, 900))
        j.putdata([(x % 256, y % 256, (x + y) % 256) for y in range(900) for x in range(1600)])
        b = io.BytesIO()
        j.save(b, "JPEG", quality=95)
        flat, _, _ = webgate.make_picture(b.getvalue(), 640)
        deep, ctype, _ = webgate.make_picture(b.getvalue(), 640, deep=True)
        self.assertEqual((ctype, self.opened(deep).size), ("image/jpeg", (640, 360)))
        self.assertGreater(len(deep), len(flat))                # quality 90 against 80
        self.assertTrue(webgate.picture_want("fit=640; deep=1")["deep"])
        self.assertFalse(webgate.picture_want("fit=640")["deep"])
        self.assertFalse(webgate.picture_want("fit=640; deep=0")["deep"])

    def test_picture_want_soft(self):
        # soft=N, EWeb's exact form last (decided 22 Nov 2026): 1 to 15, else the whole dither
        ask = "fit=608; size=192x128; pens=16; pal=1a2b3c4d; ed=lj; soft=%s"
        self.assertEqual(webgate.picture_want(ask % "12")["soft"], 12)
        self.assertEqual(webgate.picture_want(ask % "8")["soft"], 8)
        for v in ("0", "16", "x", "-3", ""):
            self.assertEqual(webgate.picture_want(ask % v)["soft"], 0, v)
        self.assertEqual(webgate.picture_want("fit=608; pens=16; pal=1a2b3c4d")["soft"], 0)
        self.assertEqual(webgate.pens_request("l", 16, 1, 1, soft=12)[7], 12)
        self.assertEqual(webgate.pens_request("l", 16, 1, 1)[7], 0)

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_turned_upright(self):
        r, data = self.picture("turned.jpg", fit=64)
        im = self.opened(data)
        self.assertEqual(im.size, (60, 80))
        self.assertIn(b"webgate natural 60x80", data[:64])

    def test_page_gzip_passed_through(self):
        r, data, _ = self.ask("GET", "/page", {"Accept-Encoding": "gzip, deflate, br"})
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("Content-Encoding"), "gzip")
        self.assertEqual(gzip.decompress(data), PAGE)
        # only what the Atari unpacks was asked for
        self.assertEqual(Upstream.seen[-1][2]["Accept-Encoding"], "gzip, deflate")
        self.assertIsNone(r.getheader("X-Gateway-TLS"))       # plain HTTP upstream

    def test_identity_and_cookies(self):
        r, data, _ = self.ask("GET", "/page")
        self.assertEqual(data, PAGE)
        self.assertEqual(Upstream.seen[-1][2]["Accept-Encoding"], "identity")
        self.assertEqual([v for k, v in r.getheaders() if k.lower() == "set-cookie"], ["a=1; Path=/", "b=2; Path=/"])

    def test_chunked_big(self):
        r, data, _ = self.ask("GET", "/big")
        self.assertEqual(r.getheader("Transfer-Encoding"), "chunked")
        self.assertEqual(data, BIG)

    def test_redirect_and_304_and_404_as_they_came(self):
        r, data, c = self.ask("GET", "/moved")
        self.assertEqual((r.status, r.getheader("Location")), (302, "/page"))
        r, data, c = self.ask("GET", "/same", {"If-None-Match": '"v1"'}, conn=c)
        self.assertEqual((r.status, data), (304, b""))
        self.assertEqual(Upstream.seen[-1][2]["If-None-Match"], '"v1"')
        r, data, c = self.ask("GET", "/nothing", conn=c)
        self.assertEqual((r.status, data), (404, b"none"))

    def test_post_and_head_kept_connection(self):
        r, data, c = self.ask("POST", "/echo?x=1", {"Content-Type": "application/x-www-form-urlencoded"},
                              b"q=atari")
        self.assertEqual(data, b"POST /echo?x=1 q=atari")
        r, data, c = self.ask("HEAD", "/page", conn=c)
        self.assertEqual((r.status, data), (200, b""))
        r, data, c = self.ask("GET", "/echo", conn=c)
        self.assertEqual(data, b"GET /echo ")

    def test_status_page_and_bad_requests(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "/")
        r = c.getresponse()
        self.assertEqual(r.status, 200)
        self.assertIn(b"webgate", r.read())
        c.request("GET", "ftp://example.com/x")
        r = c.getresponse()
        self.assertEqual(r.status, 400)
        self.assertTrue(r.read().startswith(b"webgate: "))

    def test_unknown_host(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=20)
        self.addCleanup(c.close)
        c.request("GET", "http://no-such-host.invalid/")
        r = c.getresponse()
        self.assertEqual(r.status, 502)
        self.assertIn(b"webgate: can't find no-such-host.invalid", r.read())

    def test_home_network_refused(self):
        webgate.Config.allow_local = False
        try:
            r, data, _ = self.ask("GET", "/page")
        finally:
            webgate.Config.allow_local = True
        self.assertEqual(r.status, 403)
        self.assertIn(b"webgate: won't connect to the local network", data)


class PrefetchTest(ProxyTest):
    """a page's pictures made ahead (POST http://webgate/prefetch)"""

    def prefetch(self, lines, more=()):
        body = "\n".join(list(more) + lines).encode()
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("POST", "http://webgate/prefetch", body=body,
                  headers={"Content-Type": "text/plain", "User-Agent": "EWeb/test"})
        r = c.getresponse()
        r.read()
        return r

    def fetched(self, path):
        return [s for s in Upstream.seen if s[1] == path]

    def wait_for(self, path, n=1):
        for _ in range(100):
            if len(self.fetched(path)) >= n:
                return
            time.sleep(0.05)

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_made_ahead_once(self):
        Upstream.seen = []
        r = self.prefetch([self.base + "/pic/big.jpg\tfit=600", self.base + "/pic/pic.webp\tfit=600"],
                          ["Referer: http://example.org/page"])
        self.assertEqual((r.status, r.getheader("X-Gateway-Prefetch")), (204, "2"))
        self.wait_for("/pic/big.jpg")
        self.wait_for("/pic/pic.webp")
        time.sleep(0.3)        # (made: the pictures, after they came)
        r, data = self.picture("big.jpg")
        self.assertEqual((r.status, r.getheader("Content-Type")), (200, "image/jpeg"))
        self.assertIn("JPEG 1200x800 to JPEG 600x400", r.getheader("X-Gateway-Picture"))
        self.assertEqual(self.opened(data).size, (600, 400))
        r, data = self.picture("pic.webp")
        self.assertEqual(r.getheader("Content-Type"), "image/jpeg")
        # each fetched once: the requests were answered with what was made
        self.assertEqual((len(self.fetched("/pic/big.jpg")), len(self.fetched("/pic/pic.webp"))), (1, 1))
        h = self.fetched("/pic/big.jpg")[0][2]
        self.assertEqual((h.get("Referer"), h.get("User-Agent")), ("http://example.org/page", "EWeb/test"))
        # once only: asked again, it is fetched again
        self.picture("big.jpg")
        self.assertEqual(len(self.fetched("/pic/big.jpg")), 2)

    def test_cookie_and_other_answers(self):
        Upstream.seen = []
        self.prefetch([self.base + "/echo/x\tfit=600\ta=1; b=2", self.base + "/nothere\tfit=600"])
        self.wait_for("/echo/x")
        self.wait_for("/nothere")
        time.sleep(0.2)
        self.assertEqual(self.fetched("/echo/x")[0][2].get("Cookie"), "a=1; b=2")
        r, data, _ = self.ask("GET", "/nothere", {"X-Gateway-Picture": "fit=600"})    # (an error page, as it came)
        self.assertEqual((r.status, data), (404, b"none"))
        self.assertEqual(len(self.fetched("/nothere")), 1)

    def test_conditional_not_from_the_store(self):
        Upstream.seen = []
        self.prefetch([self.base + "/pic/small.jpg\tfit=600"])
        self.wait_for("/pic/small.jpg")
        r, data, _ = self.ask("GET", "/pic/small.jpg", {"X-Gateway-Picture": "fit=600", "If-None-Match": '"p1"'})
        self.assertEqual(len(self.fetched("/pic/small.jpg")), 2)

    def test_bad_lists(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "http://webgate/prefetch")
        r = c.getresponse()
        r.read()
        self.assertEqual(r.status, 400)
        r = self.prefetch(["ftp://x/y\tfit=600", "http://x/y", "http://x/y\tnofit", "junk"])
        self.assertEqual((r.status, r.getheader("X-Gateway-Prefetch")), (204, "0"))
        r = self.prefetch([self.base + "/pic/big.jpg\tfit=600; size=60x40; pens=16; pal=0badc0de; ed=lj"])
        self.assertEqual((r.status, r.getheader("X-Gateway-Palette")), (409, "need"))


class FakePens(threading.Thread):
    """a stand-in for aerapens behind its socket (AERA-Atari's
    common/tools/pens; systemd starts one a connection): the pens of
    W x H (W wide when H is 0, as tall as wide) all pen 1, for a JPEG,
    PNG or GIF only; "slow" pictures answered too late, "short" ones cut
    short. The last request is kept."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.path = path
        self.last = None
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(path)
        self.srv.listen(4)

    def run(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            with c:
                req = b""
                while True:
                    b = c.recv(65536)
                    if not b:
                        break
                    req += b
                self.last = req
                try:
                    c.sendall(self.answer(req))
                except OSError:
                    pass        # webgate gave up waiting (the slow one)

    def answer(self, req):
        import time
        import zlib
        if req[:5] != b"AEPQ\1" or len(req) < 16:
            return b""
        if req[5:6] == b"v":
            return b"aerapens 0123456789ab test\n"
        n, w, h = req[6] + 1, int.from_bytes(req[8:10], "big"), int.from_bytes(req[10:12], "big")
        pic = req[16 + 3 * n:]
        if pic.startswith(b"slow"):
            time.sleep(2)
        if not pic.startswith((b"\xff\xd8", b"\x89PNG", b"GIF8")):
            return b""          # as aerapens: not a JPEG, PNG or GIF (exit 2, nothing written)
        h = h or w
        depth = 1 if n <= 2 else 2 if n <= 4 else 4 if n <= 16 else 8
        row = (w * depth + 7) // 8
        out = (b"aerapens 0123456789ab test\n" + b"EWPN" + bytes([1, depth, 0, n - 1]) + w.to_bytes(2, "big") +
               h.to_bytes(2, "big") + (999).to_bytes(2, "big") + (777).to_bytes(2, "big") +
               zlib.crc32(req[16:16 + 3 * n]).to_bytes(4, "big") + bytes([0x11]) * (row * h))
        return out[:-5] if pic.startswith(b"short") else out

    def stop(self):
        self.srv.close()


ST16 = bytes([255, 255, 255, 255, 0, 0, 0, 255, 0, 255, 255, 0, 0, 0, 255, 255, 0, 255, 0, 255, 255, 170, 170, 170,
              85, 85, 85, 170, 0, 0, 0, 170, 0, 170, 170, 0, 0, 0, 170, 170, 0, 170, 0, 170, 170, 0, 0, 0])


class PensTest(ProxyTest):
    """pictures as the Atari's pens (EWeb's protocol): the colours sent
    once, then each picture asked for with them, made by aerapens on its
    socket"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.dir = tempfile.mkdtemp()
        cls.fake = FakePens(os.path.join(cls.dir, "pens.sock"))
        cls.fake.start()
        webgate.Config.pens_socket = cls.fake.path

    @classmethod
    def tearDownClass(cls):
        cls.fake.stop()
        webgate.Config.pens_socket = "/run/webgate-pens.sock"
        shutil.rmtree(cls.dir)
        super().tearDownClass()

    def colours(self, rgb=ST16):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("POST", "http://webgate/palette", body=rgb, headers={"Content-Type": "application/octet-stream"})
        r = c.getresponse()
        r.read()
        return r

    def pens(self, name, ask):
        r, data, _ = self.ask("GET", "/pic/" + name, {"X-Gateway-Picture": ask})
        return r, data

    def test_which(self):
        self.assertEqual(webgate.pens_which(), "aerapens 0123456789ab test")
        webgate.Config.pens_socket = "/nowhere/pens.sock"
        try:
            self.assertIsNone(webgate.pens_which())
        finally:
            webgate.Config.pens_socket = self.fake.path

    def test_colours_first(self):
        crc = "%08x" % (__import__("zlib").crc32(bytes(range(48))) & 0xFFFFFFFF)
        seen = len(Upstream.seen)
        r, data = self.pens("big.jpg", "fit=600; size=300x200; pens=16; pal=%s; ed=lj" % crc)
        self.assertEqual((r.status, r.getheader("X-Gateway-Palette")), (409, "need"))
        self.assertEqual(len(Upstream.seen), seen)             # nothing fetched for it
        r = self.colours(bytes(range(48)))
        self.assertEqual((r.status, r.getheader("X-Gateway-Palette")), (204, crc))

    def test_colours_refused(self):
        for rgb in (b"", b"\0\0\0", bytes(769), bytes(10)):
            self.assertEqual(self.colours(rgb).status, 400)

    def test_colours_kept_sixteen(self):
        crcs = [self.colours(bytes([k]) * 6).getheader("X-Gateway-Palette") for k in range(17)]
        self.assertIsNone(webgate.PALETTES.get(int(crcs[0], 16)))           # the oldest went
        self.assertEqual(webgate.PALETTES.get(int(crcs[16], 16)), bytes([16]) * 6)

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_pens(self):
        crc = self.colours().getheader("X-Gateway-Palette")
        r, data = self.pens("big.jpg", "fit=600; size=300x200; pens=16; pal=%s; ed=lj" % crc)
        self.assertEqual((r.status, r.getheader("Content-Type")), (200, "application/x-aera-pens"))
        self.assertEqual(r.getheader("X-Gateway-Pens"), "aerapens 0123456789ab test")
        self.assertEqual(r.getheader("ETag"), '"p1"')           # kept: EWeb asks with it again
        self.assertEqual(r.getheader("Cache-Control"), "max-age=600")
        self.assertIn("pens 300x200, 4 bits", r.getheader("X-Gateway-Picture"))
        self.assertEqual(len(data), 20 + 150 * 200)             # the line taken off
        self.assertEqual((data[:4], data[16:20]), (b"EWPN", bytes.fromhex(crc)))
        q = self.fake.last          # the request: the colours, then the file as it came
        self.assertEqual(q[:16], b"AEPQ\1l\x0f\0" + (300).to_bytes(2, "big") + (200).to_bytes(2, "big") +
                         len(PICS["big.jpg"][0]).to_bytes(4, "big"))
        self.assertEqual(q[16:], ST16 + PICS["big.jpg"][0])
        self.assertIsNone(r.getheader("X-Gateway-Soft"))       # the whole dither: byte 7 is 0
        # soft=12: the share in byte 7, and the answer says so
        r, data = self.pens("big.jpg", "fit=600; size=300x200; pens=16; pal=%s; ed=lj; soft=12" % crc)
        self.assertEqual((r.getheader("Content-Type"), r.getheader("X-Gateway-Soft")),
                         ("application/x-aera-pens", "12"))
        self.assertEqual(self.fake.last[7], 12)
        # without size=: fit wide at most; EWEBST.PRG's decoders
        r, data = self.pens("big.jpg", "fit=96; pens=16; pal=%s; ed=tj" % crc)
        self.assertEqual((data[8:12], self.fake.last[5:6], self.fake.last[8:12]),
                         (bytes([0, 96, 0, 96]), b"t", bytes([0, 96, 0, 0])))

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_pens_of_a_kind_the_atari_cant_read(self):
        crc = self.colours().getheader("X-Gateway-Palette")
        for name in ("pic.webp", "turned.jpg"):
            r, data = self.pens(name, "fit=600; pens=16; pal=%s; ed=lj" % crc)
            self.assertEqual(r.getheader("Content-Type"), "application/x-aera-pens")
            given = self.fake.last[16 + 48:]
            self.assertEqual(given[:8], b"\x89PNG\r\n\x1a\n")   # made a PNG first
            im = self.opened(given)
            self.assertEqual(im.size, (400, 300) if name == "pic.webp" else (60, 80))   # upright

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_pens_not_had(self):
        crc = self.colours().getheader("X-Gateway-Palette")
        # aerapens can't (junk), too slow, cut short; the count doesn't match
        # the colours; no socket: each as without pens
        r, data = self.pens("junk.jpg", "fit=600; pens=16; pal=%s; ed=lj" % crc)
        self.assertEqual(data, PICS["junk.jpg"][0])
        was = webgate.PENS_TIME
        webgate.PENS_TIME = 1
        try:
            for name in ("slow.png", "short.png"):
                r, data = self.pens(name, "fit=600; pens=16; pal=%s; ed=lj" % crc)
                self.assertEqual((r.status, r.getheader("Content-Type"), r.getheader("X-Gateway-Pens")),
                                 (200, "image/png", None), name)
        finally:
            webgate.PENS_TIME = was
        r, data = self.pens("big.jpg", "fit=600; pens=256; pal=%s; ed=lj" % crc)
        self.assertEqual(r.getheader("Content-Type"), "image/jpeg")
        webgate.Config.pens_socket = "/nowhere/pens.sock"
        try:
            r, data = self.pens("big.jpg", "fit=600; pens=16; pal=%s; ed=lj" % crc)
        finally:
            webgate.Config.pens_socket = self.fake.path
        self.assertEqual(r.getheader("Content-Type"), "image/jpeg")
        self.assertIn(b"webgate natural 1200x800", data[:64])


class FakeJsc(threading.Thread):
    """a stand-in for aerajsc behind its socket (EWeb's tools/jsc; systemd
    starts one a connection), its tag "T1": a script "compiled" to EWQJS
    and its line, then "code:" and the source; "error ..." for one with
    "var = ;" in it. The last request is kept."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.path = path
        self.last = None
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(path)
        self.srv.listen(4)

    def run(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            with c:
                req = b""
                while True:
                    b = c.recv(65536)
                    if not b:
                        break
                    req += b
                self.last = req
                src = req[9:]
                out = b"aerajsc T1\n"
                if req[:5] == b"EWJQ\1" and len(src) == int.from_bytes(req[5:9], "big") and src:
                    out += b"error SyntaxError\n" if b"var = ;" in src else b"EWQJS T1\ncode:" + src
                try:
                    c.sendall(out)
                except OSError:
                    pass

    def stop(self):
        self.srv.close()


class ScriptTest(ProxyTest):
    """scripts compiled for EWeb (EWeb's protocol): asked for with
    X-Gateway-Script and the tag of EWeb's QuickJS, compiled by aerajsc on
    its socket when it has the same tag, else as they came"""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.dir = tempfile.mkdtemp()
        cls.fake = FakeJsc(os.path.join(cls.dir, "js.sock"))
        cls.fake.start()
        webgate.Config.js_socket = cls.fake.path

    @classmethod
    def tearDownClass(cls):
        cls.fake.stop()
        webgate.Config.js_socket = "/run/webgate-js.sock"
        shutil.rmtree(cls.dir)
        super().tearDownClass()

    def script(self, name, tag="T1", more=None):
        h = {"Accept-Encoding": "gzip"}
        if tag:
            h["X-Gateway-Script"] = tag
        h.update(more or {})
        r, data, _ = self.ask("GET", "/js/" + name, h)
        return r, data

    def test_which(self):
        self.assertEqual(webgate.js_which(), "aerajsc T1")
        webgate.Config.js_socket = "/nowhere/js.sock"
        try:
            self.assertIsNone(webgate.js_which())
        finally:
            webgate.Config.js_socket = self.fake.path

    def ask_scripts(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "http://webgate/scripts")
        r = c.getresponse()
        return r, r.read()

    def test_scripts_answered(self):
        # what EWeb asks first: only a webgate that compiles them answers
        r, data = self.ask_scripts()
        self.assertEqual((r.status, data, r.getheader("Cache-Control")), (200, b"aerajsc T1\n", "no-store"))
        webgate.Config.js_socket = "/nowhere/js.sock"
        try:
            r, data = self.ask_scripts()
        finally:
            webgate.Config.js_socket = self.fake.path
        self.assertEqual(r.status, 404)

    def test_compiled(self):
        r, data = self.script("ok.js")
        self.assertEqual((r.status, r.getheader("Content-Type"), r.getheader("X-Gateway-Script")),
                         (200, "application/x-eweb-qjs", "T1"))
        self.assertEqual(data, b"EWQJS T1\ncode:" + SCRIPTS["ok.js"])    # aerajsc's line taken off
        self.assertEqual(r.getheader("ETag"), '"j1"')           # kept: EWeb asks with it again
        self.assertEqual(r.getheader("Cache-Control"), "no-cache")
        self.assertIsNone(r.getheader("Content-Encoding"))
        self.assertEqual(self.fake.last, b"EWJQ\1" + len(SCRIPTS["ok.js"]).to_bytes(4, "big") + SCRIPTS["ok.js"])
        sent = Upstream.seen[-1][2]
        self.assertEqual(sent.get("Accept-Encoding"), "identity")      # unpacked, to compile it
        self.assertNotIn("X-Gateway-Script", sent)              # (not the server's business)

    def test_as_it_came(self):
        # another tag (another EWeb), a script that doesn't compile, no
        # aerajsc, not asked: each as the server sent it
        for name, tag in (("ok.js", "T2"), ("bad.js", "T1")):
            r, data = self.script(name, tag)
            self.assertEqual((r.status, r.getheader("Content-Type"), r.getheader("X-Gateway-Script")),
                             (200, "text/javascript", None), name)
            self.assertEqual((data, r.getheader("ETag")), (SCRIPTS[name], '"j1"'), name)
        webgate.Config.js_socket = "/nowhere/js.sock"
        try:
            r, data = self.script("ok.js")
        finally:
            webgate.Config.js_socket = self.fake.path
        self.assertEqual((r.getheader("Content-Type"), data), ("text/javascript", SCRIPTS["ok.js"]))
        r, data = self.script("ok.js", tag=None)
        self.assertEqual((r.getheader("Content-Encoding"), gzip.decompress(data)), ("gzip", SCRIPTS["ok.js"]))

    def test_forged(self):
        # a server's own X-Gateway- headers never reach EWeb, which runs
        # compiled code only with webgate's X-Gateway-Script
        for tag in (None, "T2"):
            r, data = self.script("forged.js", tag)
            self.assertIsNone(r.getheader("X-Gateway-Script"), tag)
            self.assertIsNone(r.getheader("X-Gateway-Picture"), tag)
        r, data = self.script("forged.js", "T1")        # compiled as any other script: aerajsc's own code
        self.assertEqual((r.getheader("X-Gateway-Script"), data[:14]), ("T1", b"EWQJS T1\ncode:"))

    def test_too_big(self):
        was = webgate.SCRIPT_MAX
        webgate.SCRIPT_MAX = 100
        try:
            r, data = self.script("ok.js")
        finally:
            webgate.SCRIPT_MAX = was
        self.assertEqual((r.getheader("Content-Type"), data), ("text/javascript", SCRIPTS["ok.js"]))

    def test_unchanged(self):
        r, data, _ = self.ask("GET", "/same", {"X-Gateway-Script": "T1", "If-None-Match": '"v1"'})
        self.assertEqual((r.status, data), (304, b""))


class TranslateTest(ProxyTest):
    """pages translated for EWeb (X-Gateway-Translate: to=CODE) by
    translategate's local socket, its stand-in engine"""

    @classmethod
    def setUpClass(cls):
        import translategate as tg
        super().setUpClass()
        cls.tg = tg
        cls.dir = tempfile.mkdtemp()
        tg.Config.engine = tg.StandIn()
        tg.LANES = tg.Lanes(2)
        cls.log = io.StringIO()
        with contextlib.redirect_stderr(cls.log):
            cls.tgs = tg.serve_local(os.path.join(cls.dir, "local.sock"))
        webgate.Config.translate_socket = os.path.join(cls.dir, "local.sock")

    @classmethod
    def tearDownClass(cls):
        cls.tgs.shutdown()
        cls.tgs.server_close()
        webgate.Config.translate_socket = webgate.translateclient.SOCKET
        shutil.rmtree(cls.dir)
        super().tearDownClass()

    def doc(self, name, to="en", more=None):
        h = {"Accept-Encoding": "gzip"}
        if to:
            h["X-Gateway-Translate"] = "to=" + to
        h.update(more or {})
        with contextlib.redirect_stderr(self.log):
            r, data, _ = self.ask("GET", "/doc/" + name, h)
        return r, data

    def test_page(self):
        r, data = self.doc("de.html", more={"If-None-Match": '"d1"'})
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("Content-Type"), "text/html; charset=utf-8")
        self.assertEqual((r.getheader("X-Translate-From"), r.getheader("X-Translate-Same")), ("de", None))
        self.assertEqual(r.getheader("Cache-Control"), "no-store")
        self.assertIsNone(r.getheader("ETag"))
        self.assertIsNone(r.getheader("Content-Language"))
        self.assertIsNone(r.getheader("X-Translate-Partial"))
        self.assertIsNone(r.getheader("Content-Encoding"))
        page = data.decode("utf-8")
        self.assertIn('<html lang="en" dir="ltr">', page)
        self.assertIn('<meta charset="utf-8">', page)
        self.assertIn("<title>en: GRÜSSE UND MEHR</title>", page)
        self.assertIn("<script>var s = 'die Katze ist nicht da';</script>", page)     # scripts kept
        self.assertIn("<p>en: DAS IST DIE SEITE, UND <a href='/x?a=1&amp;b=2' title=\"en: EIN LINK\">en: HIER</a>"
                      " en: IST MEHR.</p>", page)
        self.assertIn('alt="en: DIE KATZE IST DA"', page)
        self.assertIn('value="en: SENDEN"', page)
        self.assertIn("<pre>der Code bleibt</pre>", page)
        sent = Upstream.seen[-1][2]
        self.assertEqual(sent.get("Accept-Encoding"), "identity")      # unpacked, to translate it
        self.assertNotIn("X-Gateway-Translate", sent)           # (not the server's business)
        self.assertNotIn("If-None-Match", sent)                 # the page whole
        self.assertIn("translategate: local de>en 200,", self.log.getvalue())
        self.assertNotIn("katze", self.log.getvalue().lower())  # no word of it logged

    def test_translate_no(self):
        """translate="no" (HTML's attribute): the element and what is in it
        as they were, as EWeb's Direct path keeps them"""
        page = ('<p>Die Katze ist da, <span translate="no">EWeb <b>bleibt</b> <span>so</span></span> und hier.</p>'
                '<img alt="Ein Bild" translate=no><p translate="no" title="Kein Titel">Das bleibt</p><p>Ende ist gut</p>')
        sl = webgate.html_slots(page, "en")
        self.assertEqual(sl.parts(), ["Die Katze ist da,", "und hier.", "Ende ist gut"])

    def test_rtl(self):
        r, data = self.doc("de.html", "he")
        self.assertEqual(r.status, 200)
        self.assertIn(b'<html lang="he" dir="rtl">', data)

    def test_text(self):
        r, data = self.doc("de.txt")       # (its short lines kept, as translategate keeps them)
        self.assertEqual((r.status, r.getheader("Content-Type")), (200, "text/plain; charset=utf-8"))
        self.assertEqual(data, "en: DAS IST DER ERSTE ABSATZ,\nen: UND ER GEHT WEITER.\n\n\nen: ZWEI IST NICHT DREI.\n"
                         .encode())

    def test_same(self):
        r, data = self.doc("en.html")
        self.assertEqual((r.getheader("X-Translate-From"), r.getheader("X-Translate-Same")), ("en", "1"))
        self.assertEqual(data, DOCS["en.html"][1])
        self.assertEqual(r.getheader("ETag"), '"d1"')

    def test_refused(self):
        r, data = self.doc("de.html", "fr")
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("X-Translate-Refused"), "422 translategate: that pair of languages isn't installed")
        self.assertEqual((data, r.getheader("Content-Type")), DOCS["de.html"][::-1])
        r, data = self.doc("de.html", "EN")
        self.assertEqual(r.getheader("X-Translate-Refused"), "400 webgate: X-Gateway-Translate: to=EN?")
        webgate.Config.translate_socket = os.path.join(self.dir, "none.sock")
        try:
            r, data = self.doc("de.html")
        finally:
            webgate.Config.translate_socket = os.path.join(self.dir, "local.sock")
        self.assertEqual(r.getheader("X-Translate-Refused"), "503 webgate: the translation service isn't running")
        self.assertEqual(data, DOCS["de.html"][1])

    def test_first_64k(self):
        r, data = self.doc("long.html")
        self.assertEqual(r.getheader("X-Translate-Partial"), "64K")
        page = data.decode()
        self.assertIn("<p>en: ABSATZ 0 IST NICHT LANG UND DIE KATZE IST DA.</p>", page)
        self.assertIn("<p>Absatz 1699 ist nicht lang und die Katze ist da.</p>", page)
        done = page.count("en: ABSATZ")
        self.assertTrue(1000 < done < 1700, done)

    def test_announced(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "http://webgate/")
        r = c.getresponse()
        self.assertEqual((r.status, r.read(), r.getheader("X-Gateway-Translate")),
                         (200, b"webgate %s\n" % webgate.VERSION.encode(), "1"))

    def test_not_asked(self):
        r, data = self.doc("de.html", None)
        self.assertEqual(gzip.decompress(data), DOCS["de.html"][1])
        self.assertIsNone(r.getheader("X-Translate-From"))
        r, data, _ = self.ask("GET", "/pic/none", {"X-Gateway-Translate": "to=en"})     # not a document
        self.assertEqual((r.status, r.getheader("X-Translate-From")), (404, None))
        r, data, _ = self.ask("GET", "/js/ok.js", {"X-Gateway-Translate": "to=en"})
        self.assertEqual((data, r.getheader("X-Translate-From")), (SCRIPTS["ok.js"], None))


class LiveTest(unittest.TestCase):
    """live view: http://webgate/live, its picture from the extension, its
    clicks and keys as xdotool commands (a stand-in that writes them down)"""

    @classmethod
    def setUpClass(cls):
        webgate.Config.browser = True
        webgate.Config.allow_local = True       # example.com without a name server here
        webgate.Config.snapshot_wait = 5
        webgate.Config.live_settle = 0
        cls.tmp = tempfile.mkdtemp()
        cls.log = os.path.join(cls.tmp, "xdo.log")
        xdo = os.path.join(cls.tmp, "xdotool")
        with open(xdo, "w") as f:
            f.write("#!/bin/sh\necho \"$*\" >> %s\n" % cls.log)
        os.chmod(xdo, 0o755)
        cls.path = os.environ.get("PATH", "")
        os.environ["PATH"] = cls.tmp + os.pathsep + cls.path
        cls.ext = ThreadingHTTPServer(("127.0.0.1", 0), webgate.ExtHandler)
        cls.ext.daemon_threads = True
        threading.Thread(target=cls.ext.serve_forever, daemon=True).start()
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        for s in (cls.ext, cls.gw):
            s.shutdown()
            s.server_close()
        os.environ["PATH"] = cls.path
        shutil.rmtree(cls.tmp)
        webgate.Config.browser = False
        webgate.Config.allow_local = False
        webgate.Config.snapshot_wait = 60
        webgate.Config.live_settle = 1.0

    shot_q = "w=1216"       # what the stand-in extension says of its picture
    shot_body = None        # and the picture (None: JPEG)
    shot_areas = None       # and the page's links and fields (X-Live-Areas), or none

    def setUp(self):
        if os.path.exists(self.log):
            os.remove(self.log)
        webgate.LIVE.clear()
        self.shot_q, self.shot_body, self.shot_areas = LiveTest.shot_q, LiveTest.shot_body, LiveTest.shot_areas

    def extension(self):
        """one turn of webgate-ext, as background.js answers each kind"""
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=30)
        c.request("GET", "/next")
        w = json.loads(c.getresponse().read())
        if w.get("shot"):
            c.request("POST", "/shot?id=%s&%s" % (w["id"], self.shot_q), body=self.shot_body or JPEG,
                      headers={"X-Live-Areas": self.shot_areas if isinstance(self.shot_areas, str)
                               else json.dumps(self.shot_areas)} if self.shot_areas else {})
        else:
            body = json.dumps({"url": w["url"] or "https://example.com/now", "title": "Now",
                               "html": "<!DOCTYPE html><title>Now</title><p>shown"}).encode()
            c.request("POST", "/snapshot?id=" + w["id"], body=body)
        c.getresponse().read()
        c.close()
        return w

    def ask(self, url, turn=True):
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension()))
        if turn:
            t.start()
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        c.request("GET", url)
        r = c.getresponse()
        data = r.read()
        if turn:
            t.join()
        return r, data, seen[0] if seen else None

    def typed(self):
        with open(self.log) as f:
            return f.read().splitlines()

    def test_page(self):
        r, data, w = self.ask("http://webgate/live?url=https%3A%2F%2Fexample.com%2Flogin")
        self.assertEqual(w["url"], "https://example.com/login")
        self.assertEqual(r.status, 200)
        page = data.decode("utf-8")
        self.assertIn("<title>Live: Now</title>", page)
        self.assertIn('<input type=image name=at', page)
        self.assertIn('action="http://webgate/live/click"', page)

    def test_browser_gone(self):
        # no /next for a while (Chromium stopped webgate-ext's background):
        # live view says so after GONE seconds, not after the whole wait
        webgate.BRIDGE.shown = "https://example.com/"
        gone, wait = webgate.Bridge.GONE, webgate.Config.snapshot_wait
        webgate.Bridge.GONE, webgate.Config.snapshot_wait = 0.5, 30
        webgate.BRIDGE.polled = time.monotonic() - 60
        try:
            t = time.monotonic()
            r, data, _ = self.ask("http://webgate/live?url=https%3A%2F%2Fexample.com%2F", turn=False)
            self.assertLess(time.monotonic() - t, 5)
            self.assertEqual(r.status, 200)
            self.assertIn("<b>The Gateway's browser isn't listening", data.decode("utf-8"))
            self.assertIn("systemctl restart webgate-browser", data.decode("utf-8"))
            self.assertNotIn("shot.jpg", data.decode("utf-8"))
            r, data, _ = self.ask("http://webgate/live/shot.jpg?n=1", turn=False)
            self.assertEqual(r.status, 504)
            self.assertIn(b"isn't listening", data)
            self.assertIsNone(webgate.BRIDGE.wanted)
            # the extension back: answered as before
            r, data, w = self.ask("http://webgate/live/shot.jpg?n=2")
            self.assertEqual((r.status, data), (200, JPEG))
        finally:
            webgate.Bridge.GONE, webgate.Config.snapshot_wait = gone, wait

    def test_browser_listening_while_idle(self):
        # the extension's /next waits up to 25 s for an address: an idle
        # browser in the middle of that wait is listening, not gone
        webgate.BRIDGE.shown = "https://example.com/"
        gone = webgate.Bridge.GONE
        webgate.Bridge.GONE = 0.2
        t = threading.Thread(target=webgate.BRIDGE.next, args=(1.5,))
        t.start()
        try:
            time.sleep(0.6)
            self.assertFalse(webgate.BRIDGE.gone())
            r, data, _ = self.ask("http://webgate/live", turn=False)
            self.assertIn("<input type=image name=at", data.decode("utf-8"))
            t.join()
            time.sleep(0.4)
            self.assertTrue(webgate.BRIDGE.gone())      # and once it stops asking, gone
        finally:
            t.join()
            webgate.Bridge.GONE = gone

    def test_nothing_open_yet(self):
        # live view before the browser has opened anything: Go to, not a
        # picture the extension can't take of a blank tab
        webgate.BRIDGE.shown = None
        r, data, w = self.ask("http://webgate/live", turn=False)
        self.assertEqual(r.status, 200)
        page = data.decode("utf-8")
        self.assertIn("has no page open yet", page)
        self.assertNotIn("<input type=image", page)
        self.assertIn('<form action="http://webgate/live"><input name=url', page)

    def test_go_to_without_scheme(self):
        r, data, w = self.ask("http://webgate/live?url=example.com%2Fstart")
        self.assertEqual(w["url"], "https://example.com/start")
        page = data.decode("utf-8")
        self.assertIn("<input type=image name=at", page)
        self.assertIn('value="https://example.com/start"', page)   # what the browser shows, in Go to
        r, data, w = self.ask("http://webgate/live", turn=False)  # and after: still its screen
        self.assertIn("<input type=image name=at", data.decode("utf-8"))

    def test_live_refuses_files_and_home(self):
        r, data, w = self.ask("http://webgate/live?url=file%3A%2F%2F%2Fetc%2F", turn=False)
        self.assertEqual(r.status, 400)
        webgate.Config.allow_local = False
        try:
            r, data, w = self.ask("http://webgate/live?url=http%3A%2F%2F10.0.0.1%2F", turn=False)
        finally:
            webgate.Config.allow_local = True
        self.assertEqual(r.status, 403)

    def test_config_for_the_extension(self):
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "/config")
        self.assertEqual(json.loads(c.getresponse().read()), {"allow_local": True})

    def test_shot(self):
        r, data, w = self.ask("http://webgate/live/shot.jpg?n=1")
        self.assertEqual(w["shot"], webgate.Config.live_width)
        self.assertEqual(r.getheader("Content-Type"), "image/jpeg")
        self.assertEqual(data, JPEG)

    def test_click(self):
        self.ask("http://webgate/live/shot.jpg?n=2")          # the screen is 1216 wide: twice the picture
        r, data, w = self.ask("http://webgate/live/click?at.x=100&at.y=40", turn=False)
        self.assertEqual(r.status, 303)
        self.assertTrue(r.getheader("Location").startswith("http://webgate/live?n="))
        self.assertEqual(self.typed(), ["mousemove 200 80 click 1"])

    def test_click_without_a_size(self):
        # an EWeb that gives no size: today's 1024x768 view, made 608 wide
        r, data, w = self.ask("http://webgate/live/shot.jpg?n=2")
        self.assertEqual((w["shot"], w["w"], w["h"]), (608, 1024, 768))
        r, data, _ = self.ask("http://webgate/live", turn=False)
        self.assertIn("width=608", data.decode("utf-8"))

    def test_sized_one_to_one(self):
        # EWeb's page 800x600: the picture 790 wide, the view three screens
        # (560 each) less the Go to row, at 1:1; clicks at the view's place
        webgate.BRIDGE.shown = "https://example.com/"
        r, data, _ = self.ask("http://webgate/live?w=800&h=600", turn=False)
        self.assertIn("width=790", data.decode("utf-8"))
        self.shot_q = "w=790&ox=0&oy=87"
        r, data, w = self.ask("http://webgate/live/shot.jpg?n=3")
        self.assertEqual((w["shot"], w["w"], w["h"]), (790, 790, 3 * 560 - 30))
        r, data, _ = self.ask("http://webgate/live/click?at.x=100&at.y=1200", turn=False)
        self.assertEqual(self.typed(), ["mousemove 100 1287 click 1"])
        # kept: the 303's /live and the next picture ask the same, unsent
        r, data, _ = self.ask("http://webgate/live?n=4", turn=False)
        self.assertIn("width=790", data.decode("utf-8"))
        r, data, w = self.ask("http://webgate/live/shot.jpg?n=5")
        self.assertEqual((w["w"], w["h"]), (790, 1650))

    def test_links_and_typing(self):
        # pic=1 (EWeb's live view, the 303 after a click): the page made
        # with its picture, the browser's links over it as an image map (a
        # click on one at its middle) and a field with the keyboard said, so
        # that EWeb shows the pointing hand and sends what is typed there;
        # the picture the page was made with is the one shot.jpg gives
        # (decided 21 Nov 2026)
        webgate.BRIDGE.shown = "https://example.com/"
        self.shot_areas = {"areas": [[100, 50, 300, 60], [0, 0, 1, 1]], "typing": True, "dpr": 2}
        r, data, w = self.ask("http://webgate/live?pic=1")
        self.assertTrue(w["shot"])
        page = data.decode("utf-8")
        # the view 1216 px wide at 2 px a CSS px (608 CSS px), made 608 wide: 1 to 1
        self.assertIn('<area shape=rect coords="100,50,400,110" '
                      'href="http://webgate/live/click?at.x=250&amp;at.y=80" alt="">', page)
        self.assertNotIn('coords="0,0,1,1"', page)      # (too small to point at)
        self.assertIn('usemap="#live"', page)
        self.assertIn('<meta name="aera-live" content="typing">', page)
        n = re.search(r"shot\.jpg\?n=(\d+)", page).group(1)
        r, data, w = self.ask("http://webgate/live/shot.jpg?n=%s" % n, turn=False)
        self.assertEqual((r.status, data), (200, JPEG))  # (kept: not taken again)
        # without pic=1, as before: no picture taken, no map, nothing said
        r, data, _ = self.ask("http://webgate/live", turn=False)
        self.assertNotIn("<area", data.decode("utf-8"))
        self.assertNotIn("aera-live", data.decode("utf-8"))
        # a click's 303 asks for the next page made so
        r, data, _ = self.ask("http://webgate/live/click?at.x=250&at.y=80", turn=False)
        self.assertIn("&pic=1", r.getheader("Location"))

    def test_areas_bounded(self):
        # X-Live-Areas from the extension, checked: a pixel ratio out of all
        # reason (1e400 is inf to JSON) or boxes that aren't boxes give the
        # page without them, never an error
        webgate.BRIDGE.shown = "https://example.com/"
        for more in ('{"areas": [[1, 1, 50, 50]], "dpr": 1e400}', '{"areas": [["a", 1, 2, 3], 5], "dpr": "x"}',
                     '[1, 2]', '{"areas": 7}', 'not json'):
            self.shot_areas = more
            r, data, w = self.ask("http://webgate/live?pic=1")
            self.assertEqual(r.status, 200, more)

    def test_picture_height(self):
        # the picture button's height as well: EWeb knows the size it shows
        # it at before it comes (and asks for its pens at that size once)
        webgate.BRIDGE.shown = "https://example.com/"
        r, data, _ = self.ask("http://webgate/live", turn=False)
        self.assertIn("width=608\n height=456 ", data.decode("utf-8"))        # 1024x768 made 608 wide
        r, data, _ = self.ask("http://webgate/live?w=1000&h=750", turn=False)
        self.assertIn("width=990\n height=2100 ", data.decode("utf-8"))       # 1:1

    @unittest.skipUnless(PICS, "needs Pillow")
    def test_picture_as_pens(self):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        fake = FakePens(os.path.join(d, "pens.sock"))
        fake.start()
        self.addCleanup(fake.stop)
        webgate.Config.pens_socket = fake.path
        self.addCleanup(setattr, webgate.Config, "pens_socket", "/run/webgate-pens.sock")
        self.shot_body = PICS["big.jpg"][0]
        rgb = ST16
        crc = "%08x" % (__import__("zlib").crc32(rgb) & 0xFFFFFFFF)
        ask = "fit=600; size=300x200; pens=16; pal=%s; ed=lj" % crc
        def shot(turn=True):
            seen = []
            t = threading.Thread(target=lambda: seen.append(self.extension()))
            if turn:
                t.start()
            c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
            self.addCleanup(c.close)
            c.request("GET", "http://webgate/live/shot.jpg?n=7", headers={"X-Gateway-Picture": ask})
            r = c.getresponse()
            data = r.read()
            if turn:
                t.join()
            return r, data
        with webgate.PALETTES.lock:
            webgate.PALETTES.kept.pop(int(crc, 16), None)
        # colours not sent yet: 409, and the browser not asked
        r, data = shot(turn=False)
        self.assertEqual((r.status, r.getheader("X-Gateway-Palette")), (409, "need"))
        self.assertIsNone(webgate.BRIDGE.wanted)
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("POST", "http://webgate/palette", body=rgb)
        self.assertEqual(c.getresponse().status, 204)
        r, data = shot()
        self.assertEqual((r.status, r.getheader("Content-Type")), (200, "application/x-aera-pens"))
        self.assertIn("pens 300x200", r.getheader("X-Gateway-Picture"))
        self.assertEqual(r.getheader("X-Gateway-Pens"), "aerapens 0123456789ab test")
        self.assertEqual(data[:4], b"EWPN")
        self.assertIsNone(r.getheader("X-Gateway-Soft"))
        # soft=8: the share passed on, and said
        ask += "; soft=8"
        r, data = shot()
        self.assertEqual((r.getheader("X-Gateway-Soft"), fake.last[7]), ("8", 8))
        # no pens asked for: the JPEG as it came
        r, data, _ = self.ask("http://webgate/live/shot.jpg?n=8")
        self.assertEqual((r.status, r.getheader("Content-Type"), data), (200, "image/jpeg", PICS["big.jpg"][0]))

    def test_sizes_clamped(self):
        for q, want in (("w=200&h=100", (320, 570, 320)), ("w=4000&h=4000", (1260, 2970, 1260)),
                        ("w=640&h=400", (630, 1050, 630)), ("w=x&h=1", None)):
            webgate.LIVE.clear()
            self.ask("http://webgate/live?" + q, turn=False)
            self.assertEqual(webgate.live_size(), want or (1024, 768, 608))

    def test_type_and_keys(self):
        self.ask("http://webgate/live/type?t=hello+%D7%A9&enter=Type+and+Enter", turn=False)
        self.ask("http://webgate/live/key?k=back", turn=False)
        self.ask("http://webgate/live/key?k=rm+-rf", turn=False)       # not a key: nothing
        self.assertEqual(self.typed(), ["type --delay 40 -- hello \u05e9", "key Return", "key alt+Left"])

    def test_as_a_page(self):
        r, data, w = self.ask("http://webgate/live/page")
        self.assertEqual(w.get("snap"), 1)
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("X-Gateway-Snapshot-URL"), "https://example.com/now")
        self.assertIn("<p>shown", data.decode("utf-8"))


JPEG = b"\xff\xd8\xff\xe0" + b"stand-in"


class SnapshotTest(unittest.TestCase):
    """--browser: the address to the extension (here a stand-in that does
    what webgate-ext does over the same port), its snapshot to EWeb"""

    @classmethod
    def setUpClass(cls):
        webgate.Config.browser = True
        webgate.Config.allow_local = True       # example.com without a name server here
        webgate.Config.snapshot_wait = 5
        cls.ext = ThreadingHTTPServer(("127.0.0.1", 0), webgate.ExtHandler)
        cls.ext.daemon_threads = True
        threading.Thread(target=cls.ext.serve_forever, daemon=True).start()
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        for s in (cls.ext, cls.gw):
            s.shutdown()
            s.server_close()
        webgate.Config.browser = False
        webgate.Config.allow_local = False
        webgate.Config.snapshot_wait = 60

    def extension(self, answer=True):
        """one turn of webgate-ext: the next address, then its page"""
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=30)
        c.request("GET", "/next")
        r = c.getresponse()
        w = json.loads(r.read())
        if answer:
            body = json.dumps({"url": w["url"] + "#after", "title": "T",
                               "html": "<!DOCTYPE html><title>T</title><p>made by script \u05e9"}).encode()
            c.request("POST", "/snapshot?id=" + w["id"], body=body, headers={"Content-Type": "application/json"})
            c.getresponse().read()
        c.close()
        return w

    def ask(self, url, headers):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        c.request("GET", url, headers=headers)
        r = c.getresponse()
        return r, r.read()

    def test_snapshot(self):
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension()))
        t.start()
        r, data = self.ask("https://example.com/app", {"X-Gateway-Snapshot": "1", "Accept-Encoding": "gzip"})
        t.join()
        self.assertEqual(seen[0]["url"], "https://example.com/app")
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("Content-Encoding"), "gzip")
        self.assertEqual(r.getheader("X-Gateway-Snapshot-URL"), "https://example.com/app#after")
        self.assertIn("made by script \u05e9", gzip.decompress(data).decode("utf-8"))

    def test_ewebs_cookies_go_to_the_browser(self):
        """a snapshot request's cookies go to the browser with its address,
        Cloudflare's own left out (decided 2 Dec 2026)"""
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension()))
        t.start()
        r, _ = self.ask("https://example.com/forum", {
            "X-Gateway-Snapshot": "1",
            "Cookie": "member=7; cf_clearance=abc; pass=x=y; __cf_bm=1; __cflb=2; cf_chl_rc_m=3; ;bare"})
        t.join()
        self.assertEqual(r.status, 200)
        self.assertEqual(seen[0]["cookies"], [{"name": "member", "value": "7"},
                                              {"name": "pass", "value": "x=y"}])

    def test_no_cookie_no_cookies(self):
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension()))
        t.start()
        r, _ = self.ask("https://example.com/plain", {"X-Gateway-Snapshot": "1",
                                                       "Cookie": "cf_clearance=abc"})
        t.join()
        self.assertEqual(r.status, 200)
        self.assertNotIn("cookies", seen[0])

    def post(self, url, body, headers):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        c.request("POST", url, body=body, headers=headers)
        r = c.getresponse()
        return r, r.read()

    def test_a_form_through_the_browser(self):
        """a form (urlencoded) goes to the browser with its fields, in
        order and repeats kept, and the page it is on; nothing of it is
        logged (decided 2 Dec 2026)"""
        seen, said = [], []
        t = threading.Thread(target=lambda: seen.append(self.extension()))
        t.start()
        with unittest.mock.patch.object(webgate.Config, "verbose", True), \
                unittest.mock.patch.object(webgate.aeragate, "say", said.append):
            r, _ = self.post("https://example.com/login?next=%2Fforum",
                             "user=a&pass=tea+at+four&tag=x%26y&tag=%C3%A9&empty=",
                             {"X-Gateway-Snapshot": "1", "Referer": "https://example.com/forum/",
                              "Content-Type": "application/x-www-form-urlencoded; charset=utf-8",
                              "Cookie": "member=7; cf_clearance=abc"})
            self.assertTrue(heard(said, "a form, through the browser"))
        t.join()
        self.assertEqual(r.status, 200)
        w = seen[0]
        self.assertEqual(w["url"], "https://example.com/login?next=%2Fforum")
        self.assertEqual(w["from"], "https://example.com/forum/")
        self.assertEqual(w["form"], [{"name": "user", "value": "a"}, {"name": "pass", "value": "tea at four"},
                                     {"name": "tag", "value": "x&y"}, {"name": "tag", "value": "\u00e9"},
                                     {"name": "empty", "value": ""}])
        self.assertEqual(w["cookies"], [{"name": "member", "value": "7"}])
        log = "\n".join(said)
        self.assertIn("a form, through the browser", log)
        for secret in ("tea", "four", "user", "login", "forum", "member", "7;"):
            self.assertNotIn(secret, log)

    def test_other_posts_go_the_plain_way(self):
        """multipart, or a form without the page it is on: not to the
        browser (here nothing listens on port 1: the plain way's 502)"""
        for kind, referer in (("multipart/form-data; boundary=x", "http://127.0.0.1:1/"),
                              ("application/x-www-form-urlencoded", None)):
            h = {"X-Gateway-Snapshot": "1", "Content-Type": kind}
            if referer:
                h["Referer"] = referer
            r, _ = self.post("http://127.0.0.1:1/send", "a=1", h)
            self.assertIsNone(r.getheader("X-Gateway-Snapshot-URL"))
            self.assertEqual(r.status, 502)
            self.assertIsNone(webgate.BRIDGE.wanted)

    def test_a_form_from_home_refused(self):
        """7.3: the page a form is on is a page the browser opens, so the
        home network is refused there too"""
        webgate.Config.allow_local = False
        try:
            r, data = self.post("https://203.0.113.9/login", "a=1",
                                {"X-Gateway-Snapshot": "1", "Referer": "http://192.168.1.1/",
                                 "Content-Type": "application/x-www-form-urlencoded"})
        finally:
            webgate.Config.allow_local = True
        self.assertEqual(r.status, 403)
        self.assertTrue(data.startswith(b"webgate: won't connect to the local network (192.168.1.1)"))
        self.assertIsNone(webgate.BRIDGE.wanted)

    def test_browser_too_slow(self):
        t = threading.Thread(target=lambda: self.extension(answer=False))
        t.start()
        r, data = self.ask("https://example.com/slow", {"X-Gateway-Snapshot": "1"})
        t.join()
        self.assertEqual(r.status, 504)
        self.assertTrue(data.startswith(b"webgate: the browser didn't finish example.com"))

    def test_home_network_refused(self):
        """7.3 holds for the browser: an address in the home network is
        refused before the browser sees it (no extension turn here)"""
        webgate.Config.allow_local = False
        try:
            r, data = self.ask("http://192.168.1.1/", {"X-Gateway-Snapshot": "1"})
        finally:
            webgate.Config.allow_local = True
        self.assertEqual(r.status, 403)
        self.assertTrue(data.startswith(b"webgate: won't connect to the local network (192.168.1.1)"))

    def test_no_browser(self):
        webgate.Config.browser = False
        try:
            r, data = self.ask("https://example.com/", {"X-Gateway-Snapshot": "1"})
        finally:
            webgate.Config.browser = True
        self.assertEqual(r.status, 501)
        self.assertTrue(data.startswith(b"webgate: snapshots need the Gateway's browser"))


CF_CHECK = (b'<!DOCTYPE html><html><head><title>Just a moment...</title></head><body><noscript>Enable '
            b'JavaScript and cookies to continue</noscript><script>(function(){window._cf_chl_opt={cType: '
            b'"managed"};})();</script></body></html>')


class CheckSite(BaseHTTPRequestHandler):
    """a site behind Cloudflare's check: /forum and /next answer every
    request webgate makes itself with the check (only a browser that has
    passed it gets in, and the pass stays in the browser); an older check
    says so only in its page (/old, a 503 gzip'd); /refused is a plain 403
    from Cloudflare"""
    protocol_version = "HTTP/1.1"
    seen = []

    def log_message(self, *a):
        pass

    def version_string(self):
        return "cloudflare"

    def do_GET(self):
        CheckSite.seen.append((self.path, self.headers.get("Cookie"), self.headers.get("User-Agent")))
        extra = []
        if self.path in ("/forum", "/next", "/smiley.gif"):
            status, body, extra = 403, CF_CHECK, [("cf-mitigated", "challenge")]
        elif self.path == "/old":
            status, body, extra = 503, gzip.compress(CF_CHECK), [("Content-Encoding", "gzip")]
        else:
            status, body = 403, b"<!DOCTYPE html><title>Forbidden</title><p>no"
        self.send_response(status)
        self.send_header("Content-Type", "text/html")
        for k, v in extra:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class PressTest(unittest.TestCase):
    """presses in a snapshot (EWeb's protocol, decided 7 Dec 2026): the
    snapshot names its page (X-Gateway-Press-Page), POST
    http://webgate/press hands the press to the extension (a stand-in
    here), and its answer goes to EWeb as what changed, GO and the page it
    went to (kept for that Atari's next snapshot request of it), 409 or 404"""

    @classmethod
    def setUpClass(cls):
        webgate.Config.browser = True
        webgate.Config.allow_local = True       # example.com without a name server here
        webgate.Config.snapshot_wait = 5
        cls.ext = ThreadingHTTPServer(("127.0.0.1", 0), webgate.ExtHandler)
        cls.ext.daemon_threads = True
        threading.Thread(target=cls.ext.serve_forever, daemon=True).start()
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        cls.gw.daemon_threads = True
        threading.Thread(target=cls.gw.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        for s in (cls.ext, cls.gw):
            s.shutdown()
            s.server_close()
        webgate.Config.browser = False
        webgate.Config.allow_local = False
        webgate.Config.snapshot_wait = 60

    def extension(self, answer):
        """one turn of webgate-ext: what it is asked, then answer (a dict)"""
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=30)
        c.request("GET", "/next")
        w = json.loads(c.getresponse().read())
        c.request("POST", "/snapshot?id=" + w["id"], body=json.dumps(answer).encode(),
                  headers={"Content-Type": "application/json"})
        c.getresponse().read()
        c.close()
        return w

    def send(self, method, url, body=None, headers=None):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        c.request(method, url, body=body, headers=headers or {})
        r = c.getresponse()
        return r, r.read()

    def press(self, answer, body="page=ab12-cd&el=3", headers=None):
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension(answer)))
        t.start()
        h = {"Content-Type": "application/x-www-form-urlencoded"}
        h.update(headers or {})
        r, data = self.send("POST", "http://webgate/press", body, h)
        t.join()
        return seen[0], r, data

    def test_the_snapshot_names_its_page(self):
        for token, header in (("ab12-cd", "ab12-cd"), ("not a token!", None), ("", None)):
            t = threading.Thread(target=lambda: self.extension(
                {"url": "https://example.com/forum", "title": "T", "html": "<p>x", "press": token}))
            t.start()
            r, _ = self.send("GET", "https://example.com/forum", headers={"X-Gateway-Snapshot": "1"})
            t.join()
            self.assertEqual(r.status, 200)
            self.assertEqual(r.getheader("X-Gateway-Press-Page"), header)

    def test_what_changed(self):
        html = '<div id=nav class=open><a href="#" data-gw-press=9>Quick links \u05e9</a></div>'
        said = []
        with unittest.mock.patch.object(webgate.Config, "verbose", True), \
                unittest.mock.patch.object(webgate.aeragate, "say", said.append):
            w, r, data = self.press({"url": "https://example.com/forum", "changes": [
                {"path": "1.0", "tag": "DIV", "html": html},
                {"path": "1.x", "tag": "p", "html": "<p>a bad path</p>"},
                {"path": "1.2", "tag": "<script>", "html": "<p>a bad name</p>"},
                {"path": "1.3.1", "tag": "li", "html": "<li>two</li>"}]},
                headers={"Cookie": "member=7; cf_clearance=abc"})
            self.assertTrue(heard(said, "a press:"))
        self.assertEqual(w["press"], {"page": "ab12-cd", "el": 3})
        self.assertEqual(w["url"], "")
        self.assertEqual(w["cookies"], [{"name": "member", "value": "7"}])
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("Content-Type"), "application/x-gateway-changes")
        b = html.encode("utf-8")
        self.assertEqual(data, b"EWEB-CHANGES 1\nR 1.0 div %d\n%s\nR 1.3.1 li 12\n<li>two</li>\n" % (len(b), b))
        log = "\n".join(said)
        self.assertIn("example.com", log)
        self.assertIn("a press: 2 changed", log)
        for secret in ("ab12", "1.0", "Quick", "nav", "member"):
            self.assertNotIn(secret, log)

    def test_gzip(self):
        _, r, data = self.press({"url": "https://example.com/", "changes": [{"path": "1", "tag": "body",
                                                                            "html": "<body>x</body>"}]},
                                headers={"Accept-Encoding": "gzip"})
        self.assertEqual(r.getheader("Content-Encoding"), "gzip")
        self.assertEqual(gzip.decompress(data), b"EWEB-CHANGES 1\nR 1 body 14\n<body>x</body>\n")

    def test_another_page_nothing_there(self):
        _, r, _ = self.press({"gone": True, "url": "https://example.com/other"})
        self.assertEqual(r.status, 409)
        _, r, _ = self.press({"none": True, "url": "https://example.com/forum"})
        self.assertEqual(r.status, 404)
        _, r, _ = self.press({"url": "https://example.com/forum", "changes": []})
        self.assertEqual(r.status, 404)

    def test_asked_wrongly(self):
        for body in ("page=ab12&el=x", "page=no+token!&el=1", "el=1", "page=ab12&el=1234567890"):
            r, _ = self.send("POST", "http://webgate/press", body,
                             {"Content-Type": "application/x-www-form-urlencoded"})
            self.assertEqual(r.status, 400, body)
            self.assertIsNone(webgate.BRIDGE.wanted)

    def test_went_to_a_page(self):
        """GO: the page it went to, kept for this Atari's next snapshot
        request of that address (the browser not asked again), once"""
        _, r, data = self.press({"url": "https://example.com/next", "title": "N",
                                 "html": "<!DOCTYPE html><title>N</title><p>next", "press": "ef56"})
        self.assertEqual(r.status, 200)
        self.assertEqual(data, b"EWEB-CHANGES 1\nGO https://example.com/next\n")
        r, data = self.send("GET", "https://example.com/next", headers={"X-Gateway-Snapshot": "1"})
        self.assertEqual(r.status, 200)
        self.assertIn(b"<p>next", data)
        self.assertEqual(r.getheader("X-Gateway-Press-Page"), "ef56")
        self.assertEqual(r.getheader("X-Gateway-Snapshot-URL"), "https://example.com/next")
        self.assertIsNone(webgate.PRESSED.take("127.0.0.1", "https://example.com/next"))

    def test_kept_for_that_address_only_and_not_long(self):
        p = webgate.Pressed()
        p.keep("192.168.1.5", "https://example.com/a", {"html": "x"})
        self.assertIsNone(p.take("192.168.1.6", "https://example.com/a"))
        self.assertIsNone(p.take("192.168.1.5", "https://example.com/b"))
        with unittest.mock.patch.object(webgate.time, "monotonic", return_value=time.monotonic() + 61):
            self.assertIsNone(p.take("192.168.1.5", "https://example.com/a"))
        p.keep("192.168.1.5", "https://example.com/a", {"html": "x"})
        self.assertEqual(p.take("192.168.1.5", "https://example.com/a"), {"html": "x"})

    def test_went_home_refused(self):
        """7.3: a press that went into the home network isn't shown"""
        webgate.Config.allow_local = False
        try:
            _, r, _ = self.press({"url": "http://192.168.1.1/", "title": "router", "html": "<p>router"})
        finally:
            webgate.Config.allow_local = True
        self.assertEqual(r.status, 403)
        self.assertIsNone(webgate.PRESSED.take("127.0.0.1", "http://192.168.1.1/"))

    def test_no_browser(self):
        webgate.Config.browser = False
        try:
            r, _ = self.send("POST", "http://webgate/press", "page=ab12&el=1",
                             {"Content-Type": "application/x-www-form-urlencoded"})
        finally:
            webgate.Config.browser = True
        self.assertEqual(r.status, 404)


class CheckTest(unittest.TestCase):
    """--browser and Cloudflare's check (decided 29 Nov 2026: the Gateway's
    browser only when EWeb asks for it, with X-Gateway-Snapshot: 1, its
    View > Through the Gateway's browser ticked). Without it: the check
    as it came, cf-mitigated kept, and never the browser, the next page
    of the site too. With it: the snapshot; a check that wants a click as
    a 403 with cf-mitigated: challenge and X-Gateway-Check: click; a
    browser too slow as a 504 with X-Gateway-Check: failed. Nothing of the
    browser's pass moved out of it"""

    @classmethod
    def setUpClass(cls):
        webgate.Config.browser = True
        webgate.Config.allow_local = True
        webgate.Config.snapshot_wait = 3
        cls.site = ThreadingHTTPServer(("127.0.0.1", 0), CheckSite)
        cls.ext = ThreadingHTTPServer(("127.0.0.1", 0), webgate.ExtHandler)
        cls.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        for srv in (cls.site, cls.ext, cls.gw):
            srv.daemon_threads = True
            threading.Thread(target=srv.serve_forever, daemon=True).start()
        cls.base = "http://127.0.0.1:%d" % cls.site.server_address[1]

    @classmethod
    def tearDownClass(cls):
        for srv in (cls.site, cls.ext, cls.gw):
            srv.shutdown()
            srv.server_close()
        webgate.Config.browser = False
        webgate.Config.allow_local = False
        webgate.Config.snapshot_wait = 60

    def setUp(self):
        CheckSite.seen.clear()

    def extension(self, snap=None):
        """one turn of webgate-ext: the address, then the page it went on
        to after the check, or snap; False: no answer"""
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=30)
        c.request("GET", "/next")
        w = json.loads(c.getresponse().read())
        if snap is not False:
            body = json.dumps(snap or {"url": w["url"], "title": "Forum", "challenge": False,
                                       "html": "<title>Forum</title><p>via the browser: " + w["url"]})
            c.request("POST", "/snapshot?id=" + w["id"], body=body.encode(), headers={"Content-Type": "application/json"})
            c.getresponse().read()
        c.close()
        return w

    def ask(self, path, ext=None, accept="text/html,application/xhtml+xml,*/*;q=0.8", ticked=False):
        t = None
        if ext is not None:
            t = threading.Thread(target=lambda: self.extension(ext))
            t.start()
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        h = {"User-Agent": "EWeb/0.33 (Atari Falcon030)", "Cookie": "mine=1", "Accept": accept}
        if ticked:
            h["X-Gateway-Snapshot"] = "1"
        c.request("GET", self.base + path, headers=h)
        r = c.getresponse()
        data = r.read()
        if t is not None:
            t.join()
        return r, data

    def test_without_the_tick_the_check_as_it_came(self):
        """the case seen on a forum: the browser never opened by itself"""
        for path, status in (("/forum", 403), ("/next", 403)):
            r, data = self.ask(path)
            self.assertEqual(r.status, status, path)
            self.assertEqual(r.getheader("cf-mitigated"), "challenge", path)
            self.assertIsNone(r.getheader("X-Gateway-Check"), path)
            self.assertIsNone(r.getheader("X-Gateway-Snapshot-URL"), path)
            self.assertEqual(data, CF_CHECK, path)
            self.assertIsNone(webgate.BRIDGE.wanted, path)
        self.assertEqual([p for p, _, _ in CheckSite.seen], ["/forum", "/next"])

    def test_without_the_tick_an_older_check_as_it_came(self):
        r, data = self.ask("/old")
        self.assertEqual(r.status, 503)
        self.assertIsNone(webgate.BRIDGE.wanted)

    def test_ticked_through_the_browser(self):
        r, data = self.ask("/forum", ext={}, ticked=True)
        self.assertEqual(r.status, 200)
        self.assertEqual(r.getheader("X-Gateway-Snapshot-URL"), self.base + "/forum")
        self.assertIn(b"via the browser: " + self.base.encode() + b"/forum", data)
        self.assertEqual(CheckSite.seen, [])            # (webgate didn't ask the site: the browser did)

    def test_ticked_then_not_no_visit_on_the_browser(self):
        """a page through the browser, then the site's next page without
        the tick: to the site, as it came"""
        self.ask("/forum", ext={}, ticked=True)
        r, data = self.ask("/next")
        self.assertEqual(r.status, 403)
        self.assertEqual(r.getheader("cf-mitigated"), "challenge")
        self.assertIsNone(webgate.BRIDGE.wanted)
        self.assertEqual(CheckSite.seen, [("/next", "mine=1", "EWeb/0.33 (Atari Falcon030)")])

    def test_ticked_wants_a_click(self):
        r, data = self.ask("/forum", ext={"url": "x", "html": "<title>Just a moment...</title>", "challenge": True},
                           ticked=True)
        self.assertEqual(r.status, 403)
        self.assertEqual(r.getheader("X-Gateway-Check"), "click")
        self.assertEqual(r.getheader("cf-mitigated"), "challenge")
        self.assertEqual(data, b"<title>Just a moment...</title>")

    def test_ticked_browser_too_slow(self):
        r, data = self.ask("/forum", ext=False, ticked=True)
        self.assertEqual(r.status, 504)
        self.assertEqual(r.getheader("X-Gateway-Check"), "failed")
        self.assertTrue(data.startswith(b"webgate: the browser didn't finish"), data)

    def test_a_plain_refusal_as_it_came(self):
        r, data = self.ask("/refused")
        self.assertEqual(r.status, 403)
        self.assertIsNone(r.getheader("X-Gateway-Check"))
        self.assertIn(b"Forbidden", data)
        self.assertIsNone(webgate.BRIDGE.wanted)

    def test_a_picture_as_it_came(self):
        r, data = self.ask("/smiley.gif", accept="image/jpeg,image/png,image/gif;q=0.9")
        self.assertEqual(r.status, 403)
        self.assertIsNone(r.getheader("X-Gateway-Check"))
        self.assertIsNone(webgate.BRIDGE.wanted)
        self.assertEqual(CheckSite.seen[-1], ("/smiley.gif", "mine=1", "EWeb/0.33 (Atari Falcon030)"))

    def avatar(self, answer, headers=None, on_host=True):
        """a picture behind the check, asked for as EWeb asks: the
        extension's turn (its request and answer), and the answer to EWeb"""
        webgate.BRIDGE.shown = (self.base if on_host else "https://elsewhere.example") + "/forum"
        seen = []
        t = threading.Thread(target=lambda: seen.append(self.extension(answer)))
        t.start()
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=30)
        self.addCleanup(c.close)
        h = {"User-Agent": "EWeb/0.33 (Atari Falcon030)", "Accept": "image/png,image/gif;q=0.9"}
        h.update(headers or {})
        c.request("GET", self.base + "/smiley.gif", headers=h)
        r = c.getresponse()
        data = r.read()
        t.join()
        return seen[0], r, data

    def test_a_picture_behind_the_check_through_the_tab(self):
        """an avatar Cloudflare keeps from webgate, on the host the tab has
        passed the check on, is fetched by the tab's page (a forum's
        avatars, 12 Dec 2026), and made as any picture; the log names no
        path"""
        from PIL import Image
        out = io.BytesIO()
        Image.new("RGB", (400, 300), (200, 40, 40)).save(out, "PNG")
        png = out.getvalue()
        said = []
        with unittest.mock.patch.object(webgate.Config, "verbose", True), \
                unittest.mock.patch.object(webgate.aeragate, "say", said.append):
            w, r, data = self.avatar({"status": 200, "type": "image/png", "url": self.base + "/smiley.gif",
                                      "b64": base64.b64encode(png).decode()},
                                     {"X-Gateway-Picture": "fit=100"})
            self.assertTrue(heard(said, "through the browser's tab"))
        self.assertEqual(w["fetch"], self.base + "/smiley.gif")
        self.assertEqual(w["url"], "")
        self.assertEqual(r.status, 200)
        self.assertIsNone(r.getheader("cf-mitigated"))
        self.assertEqual(Image.open(io.BytesIO(data)).size[0], 100)
        self.assertNotIn("smiley", "\n".join(said))
        # without X-Gateway-Picture, as it came from the tab
        w, r, data = self.avatar({"status": 200, "type": "image/png", "url": self.base + "/smiley.gif",
                                  "b64": base64.b64encode(png).decode()})
        self.assertEqual((r.status, r.getheader("Content-Type"), data), (200, "image/png", png))

    def test_behind_the_check_anything_else_as_it_came(self):
        for answer in ({"status": 200, "type": "text/html", "url": self.base + "/smiley.gif",
                        "b64": base64.b64encode(b"<p>not a picture").decode()},
                       {"status": 403, "type": "text/html", "url": self.base + "/smiley.gif"},
                       {"status": 200, "type": "image/png", "url": "https://elsewhere.example/smiley.gif",
                        "b64": base64.b64encode(b"\x89PNG").decode()},
                       {"status": 200, "type": "image/png", "url": self.base + "/smiley.gif", "b64": "not base64!"},
                       {"none": True}):
            _, r, data = self.avatar(answer, {"X-Gateway-Picture": "fit=100"})
            self.assertEqual((r.status, r.getheader("cf-mitigated"), data), (403, "challenge", CF_CHECK), answer)

    def test_behind_the_check_on_another_host_not_asked(self):
        """the tab on another host (it hasn't passed this one's check): the
        check as it came, and the browser not asked"""
        webgate.BRIDGE.shown = "https://elsewhere.example/forum"
        r, data = self.ask("/smiley.gif", accept="image/png,image/gif;q=0.9")
        self.assertEqual((r.status, data), (403, CF_CHECK))
        self.assertIsNone(webgate.BRIDGE.wanted)

    def test_without_the_browser_as_it_came(self):
        webgate.Config.browser = False
        try:
            r, data = self.ask("/forum")
            r2, data2 = self.ask("/forum", ticked=True)
        finally:
            webgate.Config.browser = True
        self.assertEqual(r.status, 403)
        self.assertIsNone(r.getheader("X-Gateway-Check"))
        self.assertEqual(data, CF_CHECK)
        self.assertEqual(r2.status, 501)


def urlsplit_host(url):
    return url.split("//", 1)[1].rsplit(":", 1)[0]


class BrowserProxyTest(unittest.TestCase):
    """the Pi's browser goes out through webgate (127.0.0.1:8281): every
    connection to the address webgate checked, so a name whose answer is
    at home is refused there too (7.3)"""

    @classmethod
    def setUpClass(cls):
        cls.up = ThreadingHTTPServer(("127.0.0.1", 0), Upstream)
        threading.Thread(target=cls.up.serve_forever, daemon=True).start()
        cls.ext = ThreadingHTTPServer(("127.0.0.1", 0), webgate.ExtHandler)
        cls.ext.daemon_threads = True
        threading.Thread(target=cls.ext.serve_forever, daemon=True).start()
        cls.port = cls.up.server_address[1]

    @classmethod
    def tearDownClass(cls):
        for s in (cls.up, cls.ext):
            s.shutdown()
            s.server_close()
        webgate.Config.allow_local = False
        webgate.Config.allow = []

    def conn(self):
        c = http.client.HTTPConnection("127.0.0.1", self.ext.server_address[1], timeout=10)
        self.addCleanup(c.close)
        return c

    def connect(self, host):
        c = self.conn()
        c.request("CONNECT", "%s:%d" % (host, self.port))
        return c, c.getresponse()

    def test_home_refused(self):
        webgate.Config.allow_local = False
        c, r = self.connect("127.0.0.1")
        self.assertEqual(r.status, 403)
        self.assertIn(b"webgate: won't connect to the local network (127.0.0.1)", r.read())
        c, r = self.connect("localhost")       # a name, its answer checked
        self.assertEqual(r.status, 403)
        c = self.conn()
        c.request("GET", "http://127.0.0.1:%d/page" % self.port)
        r = c.getresponse()
        self.assertEqual(r.status, 403)
        r.read()

    def test_tunnel_and_page_with_allow_local(self):
        webgate.Config.allow_local = True
        webgate.Config.allow = ["192.168.1.60"]       # the Atari's: not the browser's concern
        try:
            s = socket.create_connection(("127.0.0.1", self.ext.server_address[1]), timeout=10)
            self.addCleanup(s.close)
            s.sendall(b"CONNECT 127.0.0.1:%d HTTP/1.1\r\nHost: x\r\n\r\n" % self.port)
            got = b""
            while b"\r\n\r\n" not in got:
                got += s.recv(65536)
            self.assertTrue(got.startswith(b"HTTP/1.1 200"), got)
            s.sendall(b"GET /echo HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
            got = b""
            while True:
                d = s.recv(65536)
                if not d:
                    break
                got += d
            self.assertTrue(got.endswith(b"GET /echo "), got)
            c = self.conn()
            c.request("GET", "http://127.0.0.1:%d/page" % self.port)
            r = c.getresponse()
            self.assertEqual((r.status, r.read()), (200, PAGE))
        finally:
            webgate.Config.allow_local = False
            webgate.Config.allow = []

    def resolver(self, *answers):
        """a stand-in for the name server: each call the next answer"""
        calls = []

        def getaddrinfo(host, port, *a, **k):
            calls.append(host)
            ips = answers[min(len(calls), len(answers)) - 1]
            return [(socket.AF_INET, socket.SOCK_STREAM, 6, "", (ip, port)) for ip in ips]
        return calls, getaddrinfo

    def test_private_addresses_never_dialled(self):
        webgate.Config.allow_local = False
        dialled = []
        with unittest.mock.patch.object(webgate.aeragate, "dial", lambda addrs, *a: dialled.append(addrs)):
            for host in ("192.168.1.1", "10.0.0.1", "172.16.0.1", "169.254.169.254", "127.0.0.1",
                         "[::1]", "[::ffff:192.168.1.1]", "0.0.0.0"):
                c, r = self.connect(host)
                self.assertEqual(r.status, 403, host)
                r.read()
        self.assertEqual(dialled, [])

    def test_names_that_answer_home(self):
        webgate.Config.allow_local = False
        for answer in (["192.168.1.50"], ["93.184.216.34", "192.168.1.50"]):     # home, and mixed
            calls, fake = self.resolver(answer)
            c1, c2 = self.conn(), self.conn()
            c1.connect()                # to webgate, before the stand-in answers every name
            c2.connect()
            with unittest.mock.patch.object(webgate.aeragate.socket, "getaddrinfo", fake):
                c1.request("CONNECT", "rebind.example:443")
                r = c1.getresponse()
                self.assertEqual(r.status, 403, answer)
                r.read()
                c2.request("GET", "http://rebind.example/")
                r = c2.getresponse()
                self.assertEqual(r.status, 403, answer)
                r.read()

    def test_rebinding_one_look_up(self):
        """public at the check, private a moment later: webgate connects to
        what it checked, and asks once"""
        webgate.Config.allow_local = False
        calls, fake = self.resolver(["93.184.216.34"], ["192.168.1.50"])
        dialled = []
        a, b = socket.socketpair()
        self.addCleanup(a.close)

        def dial(addrs, *rest):
            dialled.append(addrs)
            return b
        s = socket.create_connection(("127.0.0.1", self.ext.server_address[1]), timeout=10)
        self.addCleanup(s.close)
        with unittest.mock.patch.object(webgate.aeragate.socket, "getaddrinfo", fake), \
                unittest.mock.patch.object(webgate.aeragate, "dial", dial):
            s.sendall(b"CONNECT rebind.example:443 HTTP/1.1\r\nHost: x\r\n\r\n")
            got = b""
            while b"\r\n\r\n" not in got:
                got += s.recv(4096)
            self.assertTrue(got.startswith(b"HTTP/1.1 200"), got)
            s.sendall(b"hello")
            self.assertEqual(a.recv(5), b"hello")
            a.sendall(b"back")
            self.assertEqual(s.recv(4), b"back")
        self.assertEqual(calls, ["rebind.example"])
        self.assertEqual([sa[0] for _, sa in dialled[0]], ["93.184.216.34"])

    def test_only_the_pi_itself(self):
        self.assertTrue(webgate._local("127.0.0.1"))
        self.assertTrue(webgate._local("::1"))
        self.assertFalse(webgate._local("192.168.1.50"))

    def test_pages_kept_off_the_bridge(self):
        """a page in the Pi's browser can't take the Atari's next page
        (/next) or hand in a snapshot of its own; the extension can"""
        for headers in ({"Sec-Fetch-Site": "cross-site"}, {"Sec-Fetch-Site": "same-site"},
                        {"Origin": "http://evil.example"}, {"Origin": "null"}):
            c = self.conn()
            c.request("GET", "/next", headers=headers)
            self.assertEqual(c.getresponse().status, 403, headers)
            c = self.conn()
            c.request("POST", "/snapshot?id=1", body=b"{}", headers=headers)
            self.assertEqual(c.getresponse().status, 403, headers)
        webgate.BRIDGE.asked = "7"
        try:
            c = self.conn()
            c.request("POST", "/snapshot?id=7", body=b'{"html": "mine"}',
                      headers={"Sec-Fetch-Site": "cross-site", "Origin": "http://evil.example"})
            self.assertEqual(c.getresponse().status, 403)
            self.assertNotIn("7", webgate.BRIDGE.done)
            c = self.conn()
            c.request("POST", "/snapshot?id=7", body=b'{"html": "made"}',
                      headers={"Sec-Fetch-Site": "none", "Origin": "chrome-extension://abcdef"})
            self.assertEqual(c.getresponse().status, 200)
            self.assertEqual(webgate.BRIDGE.done.pop("7"), {"html": "made"})
        finally:
            webgate.BRIDGE.asked = None
        c = self.conn()
        c.request("GET", "/config", headers={"Sec-Fetch-Site": "none"})
        self.assertEqual(c.getresponse().status, 200)

    def test_extension_still_answered(self):
        c = self.conn()
        c.request("GET", "/config")
        self.assertEqual(json.loads(c.getresponse().read()), {"allow_local": False})


class TlsTest(unittest.TestCase):
    def test_tls_of(self):
        self.assertEqual(webgate.tls_of(http.client.HTTPConnection("x")), "")
        fake = type("C", (), {})()
        fake.sock = None
        self.assertEqual(webgate.tls_of(fake), "")



class LogTest(ProxyTest):
    """what -v writes"""

    def test_answers_told_to_the_dashboard(self):
        """each answer to the Atari: its bytes and how long it took, and
        nothing else (16 Dec 2026)"""
        told = []
        with unittest.mock.patch.object(webgate.aeragate, "tell_rate", lambda *a: told.append(a)):
            r, data, _ = self.ask("GET", "/file.pdf")
            # (told once the answer is written: the Atari can have read it all a moment before)
            for _ in range(100):
                if told:
                    break
                time.sleep(0.02)
        self.assertEqual(r.status, 200)
        self.assertEqual([a[:3] for a in told], [("127.0.0.1", "out", len(data))])
        self.assertIsInstance(told[0][3], int)

    def test_verbose_log_never_the_request_line(self):
        """-v: a malformed request's line (with what a form sent) never in the log (7.3)"""
        webgate.Config.verbose = True
        self.addCleanup(setattr, webgate.Config, "verbose", False)
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            s = socket.create_connection(self.gw.server_address, timeout=10)
            s.sendall(b"GET http://example.com/login?password= Wilhelmina\r\n\r\n")
            s.recv(1000)
            s.close()
            time.sleep(0.2)
        self.assertNotIn("Wilhelmina", err.getvalue())
        self.assertIn("refused: 400", err.getvalue())



class OwnHeadersTest(unittest.TestCase):
    """webgate's own request headers (X-Gateway-...), in any case, are for
    webgate alone: none goes on to the server (7.3)"""
    setUpClass = classmethod(ProxyTest.setUpClass.__func__)
    tearDownClass = classmethod(ProxyTest.tearDownClass.__func__)
    ask = ProxyTest.ask

    def test_none_go_upstream(self):
        r, data, _ = self.ask("GET", "/page", {"X-Gateway-Picture": "fit=608",
                                               "x-gateway-translate": "to=de", "X-GATEWAY-SNAPSHOT": "0",
                                               "X-Other": "kept"})
        self.assertEqual(r.status, 200)
        sent = {k.lower() for k in Upstream.seen[-1][2]}
        self.assertEqual([k for k in sent if k.startswith("x-gateway-")], [])
        self.assertIn("x-other", sent)


class ThroughAProxyTest(unittest.TestCase):
    """HTTPS_PROXY: the proxy dials the server, so webgate checks the home
    network itself first (7.3), before a connection is kept for it"""

    def setUp(self):
        self.srv = socket.socket()
        self.srv.bind(("127.0.0.1", 0))
        self.srv.listen(4)
        self.addCleanup(self.srv.close)
        self.got = []

        def proxy():
            while True:
                try:
                    a, _ = self.srv.accept()
                except OSError:
                    return
                a.settimeout(5)
                try:
                    self.got.append(a.recv(4096))
                    a.sendall(b"HTTP/1.1 502 no\r\nContent-Length: 0\r\n\r\n")
                except OSError:
                    pass
                a.close()
        threading.Thread(target=proxy, daemon=True).start()
        old = os.environ.get("HTTPS_PROXY")
        os.environ["HTTPS_PROXY"] = "http://127.0.0.1:%d" % self.srv.getsockname()[1]
        self.addCleanup(lambda: os.environ.pop("HTTPS_PROXY") if old is None
                        else os.environ.__setitem__("HTTPS_PROXY", old))
        allow = webgate.Config.allow_local
        self.addCleanup(lambda: setattr(webgate.Config, "allow_local", allow))
        webgate.UP.conns.clear()
        self.addCleanup(webgate.UP.conns.clear)
        self.gw = ThreadingHTTPServer(("127.0.0.1", 0), webgate.Handler)
        self.gw.daemon_threads = True
        threading.Thread(target=self.gw.serve_forever, daemon=True).start()
        self.addCleanup(self.gw.server_close)
        self.addCleanup(self.gw.shutdown)

    def ask(self):
        c = http.client.HTTPConnection("127.0.0.1", self.gw.server_address[1], timeout=10)
        self.addCleanup(c.close)
        c.request("GET", "https://127.0.0.1:8443/page")
        r = c.getresponse()
        return r.status, r.read()

    def test_home_network_refused_before_the_proxy(self):
        webgate.Config.allow_local = False
        self.assertEqual(self.ask(), (403, b"webgate: won't connect to the local network (127.0.0.1)\n"))
        self.assertEqual(self.got, [])
        self.assertEqual(webgate.UP.conns, {})          # nothing kept for it

    def test_allow_local_goes_through_the_proxy(self):
        webgate.Config.allow_local = True
        status, _ = self.ask()
        self.assertEqual(status, 502)
        self.assertTrue(self.got and self.got[0].startswith(b"CONNECT 127.0.0.1:8443 "))


class RestartAdviceTest(unittest.TestCase):
    def test_the_snaps_own_unit(self):
        with tempfile.TemporaryDirectory() as d:
            old = webgate.SNAP_UNIT
            try:
                webgate.SNAP_UNIT = os.path.join(d, "webgate-browser.service")
                self.assertEqual(webgate.restart_browser(), "sudo systemctl restart webgate-browser")
                open(webgate.SNAP_UNIT, "w").close()
                self.assertEqual(webgate.restart_browser(),
                                 "sudo systemctl --user -M webgate@ restart webgate-browser")
            finally:
                webgate.SNAP_UNIT = old


if __name__ == "__main__":
    unittest.main()
