# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""updategate's tests: a server of their own stands in for GitHub
(--host 127.0.0.1, --allow-local), and EUPDST.PRG's requests are made with
http.client in proxy form. Run beside aeragate.py (AERA-Gateway's
gateway/, or EUpdate's gate/ with gateway/ beside it):

    python3 -m unittest discover -s gate -p 'test_*.py'
"""

import http.client
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
for d in (HERE, os.path.join(HERE, "..", "gateway")):
    if os.path.exists(os.path.join(d, "aeragate.py")):
        sys.path.insert(0, d)
        break
sys.path.insert(0, HERE)

import aeragate      # noqa: E402
import updategate    # noqa: E402

aeragate.DASH_SOCKET = ""
BIG = bytes(range(256)) * 1200            # 300 KB, a release file
SEEN = {}


class GitHub(BaseHTTPRequestHandler):
    """the stand-in: what GitHub's hosts answer, as far as EUpdate needs"""
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, status, body, extra=()):
        self.send_response(status)
        for k, v in extra:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_GET(self):
        SEEN["path"] = self.path
        SEEN["headers"] = dict(self.headers.items())
        if self.path == "/big":
            self.send(200, BIG, [("Content-Type", "application/octet-stream")])
        elif self.path == "/chunked":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(5):
                piece = b"piece %d;" % i
                self.wfile.write(b"%x\r\n%s\r\n" % (len(piece), piece))
            self.wfile.write(b"0\r\n\r\n")
        elif self.path.startswith("/asset"):
            self.send(302, b"", [("Location", "https://objects.githubusercontent.com/x?sig=" + "a" * 900)])
        elif self.path == "/gzip":
            self.send(200, b"\x1f\x8bGZIPPED", [("Content-Encoding", "gzip")])
        elif self.path == "/304":
            self.send_response(304)
            self.end_headers()
        else:
            self.send(200, b'{"tag_name":"v1.0"}', [("Content-Type", "application/json"),
                                                   ("X-RateLimit-Remaining", "59")])

    do_HEAD = do_GET


def serve(handler, ctx=None):
    srv = ThreadingHTTPServer(("127.0.0.1", 0), handler)
    srv.daemon_threads = True
    if ctx:
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def gate(*argv, plain=True):
    """updategate on a port of its own, with these settings; plain: the
    stand-in over HTTP allowed (the tests' own switch, not the command
    line's: onward it is HTTPS only)"""
    a = updategate.parser().parse_args(list(argv))
    updategate.Config.allow = a.allow
    updategate.Config.extra = {h.lower() for h in a.host}
    updategate.Config.hosts = set(updategate.GITHUB) | updategate.Config.extra
    updategate.Config.allow_local = a.allow_local
    updategate.Config.cafile = a.cafile
    updategate.Config.plain_ok = plain
    updategate.UP.conns = {}
    return serve(updategate.Handler)


class Test(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.up = serve(GitHub)
        cls.base = "http://127.0.0.1:%d" % cls.up.server_address[1]

    def setUp(self):
        self.srv = gate("--host", "127.0.0.1", "--allow-local")
        self.c = http.client.HTTPConnection("127.0.0.1", self.srv.server_address[1], timeout=10)

    def tearDown(self):
        self.c.close()
        self.srv.shutdown()
        self.srv.server_close()

    def ask(self, url, method="GET", headers=None):
        self.c.request(method, url, headers=headers or {})
        r = self.c.getresponse()
        return r, r.read()

    def test_banner(self):
        r, body = self.ask("/")
        self.assertEqual(r.status, 200)
        self.assertIn(b"updategate 1.2 is running", body)

    def test_json(self):
        r, body = self.ask(self.base + "/repos/whomper/ECal/releases/latest")
        self.assertEqual(r.status, 200)
        self.assertEqual(body, b'{"tag_name":"v1.0"}')
        self.assertEqual(r.getheader("X-RateLimit-Remaining"), "59")
        self.assertEqual(SEEN["path"], "/repos/whomper/ECal/releases/latest")

    def test_big_file_whole(self):
        r, body = self.ask(self.base + "/big")
        self.assertEqual(r.getheader("Content-Length"), str(len(BIG)))
        self.assertEqual(body, BIG)

    def test_chunked_comes_chunked(self):
        r, body = self.ask(self.base + "/chunked")
        self.assertEqual(r.getheader("Transfer-Encoding"), "chunked")
        self.assertEqual(body, b"piece 0;piece 1;piece 2;piece 3;piece 4;")

    def test_redirect_passed_not_followed(self):
        r, body = self.ask(self.base + "/asset/1", headers={"Accept": "application/octet-stream"})
        self.assertEqual(r.status, 302)
        self.assertTrue(r.getheader("Location").startswith("https://objects.githubusercontent.com/"))

    def test_compression_as_it_came(self):
        r, body = self.ask(self.base + "/gzip", headers={"Accept-Encoding": "gzip"})
        self.assertEqual(r.getheader("Content-Encoding"), "gzip")
        self.assertEqual(body, b"\x1f\x8bGZIPPED")
        self.assertEqual(SEEN["headers"].get("Accept-Encoding"), "gzip")

    def test_token_passed_proxy_headers_not(self):
        self.ask(self.base + "/x", headers={"Authorization": "token abc", "Proxy-Authorization": "p",
                                            "User-Agent": "EUpdate/2.17 (Atari)"})
        self.assertEqual(SEEN["headers"].get("Authorization"), "token abc")
        self.assertEqual(SEEN["headers"].get("User-Agent"), "EUpdate/2.17 (Atari)")
        self.assertNotIn("Proxy-Authorization", SEEN["headers"])

    def test_log_names_the_host_alone(self):
        """7.3: the log says who asked for which host, never the path, the
        query (a signed address is its key) or the token"""
        import io
        import contextlib
        updategate.Config.verbose = True
        err = io.StringIO()
        try:
            with contextlib.redirect_stderr(err):
                self.ask(self.base + "/repos/someone/secret?X-Amz-Signature=sig123",
                         headers={"Authorization": "Bearer tok-abc"})
                self.ask("https://example.org/private/path")
        finally:
            updategate.Config.verbose = False
        log = err.getvalue()
        self.assertIn("127.0.0.1", log)
        for leak in ("someone", "secret", "sig123", "tok-abc", "private"):
            self.assertNotIn(leak, log)

    def test_long_address(self):
        q = "?X-Amz-Signature=" + "b" * 1100
        r, body = self.ask(self.base + "/long" + q)
        self.assertEqual(r.status, 200)
        self.assertEqual(SEEN["path"], "/long" + q)

    def test_kept_open(self):
        for _ in range(3):
            r, body = self.ask(self.base + "/x")
            self.assertEqual(r.status, 200)

    def test_no_nagle(self):
        # each answer's two writes go out at once, not after the Atari's
        # delayed ACK (1.2): the accepted socket has TCP_NODELAY
        import socket
        seen = []
        setup = updategate.Handler.setup

        def watch(h):
            setup(h)
            seen.append(h.connection.getsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY))
        updategate.Handler.setup = watch
        try:
            r, body = self.ask(self.base + "/x")
        finally:
            updategate.Handler.setup = setup
        self.assertEqual(r.status, 200)
        self.assertTrue(seen and seen[0])

    def test_head_and_304(self):
        r, body = self.ask(self.base + "/big", "HEAD")
        self.assertEqual((r.status, body), (200, b""))
        r, body = self.ask(self.base + "/304")
        self.assertEqual((r.status, body), (304, b""))
        r, body = self.ask(self.base + "/x")
        self.assertEqual(r.status, 200)          # the connection still good after them

    def test_github_only(self):
        r, body = self.ask("https://example.org/")
        self.assertEqual(r.status, 403)
        self.assertIn(b"GitHub only", body)

    def test_github_on_443_only(self):
        r, body = self.ask("https://api.github.com:22/x")
        self.assertEqual(r.status, 403)
        self.assertIn(b"443", body)

    def test_get_and_head_only(self):
        """refused without reading what came with it, the connection closed"""
        self.c.request("POST", self.base + "/x", body=b"abc" * 100000,
                       headers={"Content-Length": "999999999"})
        r = self.c.getresponse()
        r.read()
        self.assertEqual(r.status, 405)
        self.assertTrue(r.will_close)

    def test_not_proxy_form(self):
        r, body = self.ask("ftp://127.0.0.1/x")
        self.assertEqual(r.status, 400)


class Refusals(unittest.TestCase):

    def run_gate(self, *argv, plain=True):
        srv = gate(*argv, plain=plain)
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)
        c = http.client.HTTPConnection("127.0.0.1", srv.server_address[1], timeout=10)
        self.addCleanup(c.close)
        return c

    def test_home_network_without_allow_local(self):
        up = serve(GitHub)
        self.addCleanup(up.shutdown)
        c = self.run_gate("--host", "127.0.0.1")
        c.request("GET", "http://127.0.0.1:%d/x" % up.server_address[1])
        r = c.getresponse()
        self.assertEqual(r.status, 403)
        self.assertIn(b"home network", r.read())

    def test_https_onward_only(self):
        """7.3: never plain HTTP onward, a --host's neither: the token would
        cross the internet in clear"""
        c = self.run_gate("--host", "ghe.example.com", plain=False)
        c.request("GET", "http://ghe.example.com/api/v3/x", headers={"Authorization": "Bearer t"})
        r = c.getresponse()
        self.assertEqual(r.status, 403)
        self.assertIn(b"https only", r.read())

    def test_no_insecure_switch(self):
        """certificates always checked: no command line turns that off"""
        with self.assertRaises(SystemExit):
            import contextlib
            import io
            with contextlib.redirect_stderr(io.StringIO()):
                updategate.parser().parse_args(["--insecure"])

    def test_only_the_allowed_atari(self):
        c = self.run_gate("--allow", "192.168.1.60")
        c.request("GET", "/")
        r = c.getresponse()
        self.assertEqual(r.status, 403)
        r.read()


@unittest.skipUnless(shutil.which("openssl"), "openssl makes the test's certificates")
class Tls(unittest.TestCase):
    """HTTPS onwards: the certificate checked against --cafile"""

    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.mkdtemp()
        key, crt = os.path.join(cls.d, "k.pem"), os.path.join(cls.d, "c.pem")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                        "-keyout", key, "-out", crt, "-subj", "/CN=127.0.0.1",
                        "-addext", "subjectAltName=IP:127.0.0.1"], check=True, capture_output=True)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(crt, key)
        cls.up = serve(GitHub, ctx)
        cls.crt = crt
        cls.url = "https://127.0.0.1:%d/big" % cls.up.server_address[1]

    @classmethod
    def tearDownClass(cls):
        cls.up.shutdown()
        shutil.rmtree(cls.d, ignore_errors=True)

    def fetch(self, *argv):
        srv = gate("--host", "127.0.0.1", "--allow-local", *argv)
        try:
            c = http.client.HTTPConnection("127.0.0.1", srv.server_address[1], timeout=10)
            c.request("GET", self.url)
            r = c.getresponse()
            out = r.status, r.read()
            c.close()
            return out
        finally:
            srv.shutdown()
            srv.server_close()

    def test_checked_and_passed(self):
        status, body = self.fetch("--cafile", self.crt)
        self.assertEqual((status, body), (200, BIG))

    def test_untrusted_refused(self):
        status, body = self.fetch()
        self.assertEqual(status, 502)
        self.assertIn(b"untrusted certificate", body)


if __name__ == "__main__":
    unittest.main()
