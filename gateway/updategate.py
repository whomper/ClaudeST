#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""updategate - the Gateway's service for EUpdate on an ST.

GitHub wants HTTPS, which an 8 MHz ST can't do. So EUPDST.PRG, EUpdate's
ST edition, sends its requests to the Gateway in plain HTTP on the home
network, in proxy form:

    GET https://api.github.com/repos/whomper/ECal/releases/latest HTTP/1.1

and updategate makes the HTTPS request, checks GitHub's certificate and
hands the answer back as it came: the status, the headers, redirects
(EUpdate follows them itself, so its token never goes past one), and the
body a piece at a time, whatever its size (a release's zip can be many
megabytes). It goes nowhere but GitHub:

    api.github.com, github.com, codeload.github.com,
    objects.githubusercontent.com, release-assets.githubusercontent.com

on 443, and the hosts named with --host (a GitHub Enterprise server, on its
port); always over HTTPS, the certificate and name checked (7.3). The log
says who asked for which host, never the path: a download's signed
address is its key, and the API's paths say what someone follows.

Only standard Python 3 is needed, and aeragate.py next to it.
`aera-gateway install update` sets it up as a service. EUPDATE.PRG on a
Falcon or TT doesn't use it: those do TLS themselves.

    updategate.py [--port 8680] [--allow 192.168.1.60] [--host H] [-v]
"""

import argparse
import http.client
import socket
import ssl
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

import aeragate

VERSION = "1.2"

# where it may go: GitHub's API, its pages' redirects, the source zips and
# the release files' hosts (a release asset's download is a 302 to one)
GITHUB = ("api.github.com", "github.com", "codeload.github.com",
          "objects.githubusercontent.com", "release-assets.githubusercontent.com")

HOP_BY_HOP = {
    "connection", "keep-alive", "proxy-connection", "proxy-authorization",
    "proxy-authenticate", "te", "trailer", "transfer-encoding", "upgrade",
    "host", "content-length",
}

PIECE = 65536


class Config:
    allow = []              # the Ataris' addresses; empty: anyone on the home network
    hosts = set(GITHUB)     # where it may go: HTTPS only, always (7.3)
    extra = set()           # --host (a GitHub Enterprise server): on its own port
    allow_local = False     # a --host on the home network
    cafile = None
    verbose = False
    timeout = 60
    plain_ok = False        # the tests' own stand-in over HTTP: set by them, never by the command line


def _dial(address, timeout=None, source_address=None):
    """http.client's connection, to the address aeragate checked: never
    one on the home network without --allow-local (7.3)"""
    return aeragate.connect(address[0], address[1], timeout, Config.allow_local)


class Upstream(threading.local):
    """one kept-open connection per server, per thread"""

    def __init__(self):
        self.conns = {}

    def get(self, scheme, host, port):
        key = (scheme, host, port)
        c = self.conns.get(key)
        if c is None:
            if scheme == "https":
                ctx = aeragate.tls_context(Config.cafile)
                c = http.client.HTTPSConnection(host, port, timeout=Config.timeout, context=ctx)
            else:
                c = http.client.HTTPConnection(host, port, timeout=Config.timeout)
            c._create_connection = _dial
            self.conns[key] = c
        return c

    def drop(self, scheme, host, port):
        c = self.conns.pop((scheme, host, port), None)
        if c:
            c.close()


UP = Upstream()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    # TCP_NODELAY on each connection (1.2, 9 Dec 2026): a kept connection's
    # answer goes out in two writes, the head and the body, and with Nagle on
    # the body waited for the Atari's delayed ACK, some 44 ms a request
    disable_nagle_algorithm = True
    server_version = "updategate/" + VERSION

    where = "-"             # the host a request goes to, for the log

    def log_message(self, fmt, *args):
        # http.server's own errors: their text can hold the request line,
        # with a signed address in it, so the status alone (7.3)
        if Config.verbose:
            if fmt.startswith("Request timed out"):
                aeragate.say("%s timed out" % self.address_string())
            else:
                code = int(args[0]) if args and isinstance(args[0], int) else "-"
                aeragate.say("%s refused: %s" % (self.address_string(), code))

    def log_request(self, code="-", size="-"):
        pass                # note() says the host, never the path

    def note(self, status, size, more=""):
        if Config.verbose:
            aeragate.say("%s %s %s -> %d, %s bytes%s" % (
                self.address_string(), self.command, self.where, status, size, more))

    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, BrokenPipeError, socket.timeout):
            pass            # the Atari went away: nothing to say

    def reply(self, status, text):
        body = text.encode("utf-8")
        self.note(status, len(body), ": " + text.strip() if status >= 400 else "")
        self.send_response(status)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        if self.close_connection:
            self.send_header("Connection", "close")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_GET(self):
        self.proxy()

    def do_HEAD(self):
        self.proxy()

    def do_POST(self):
        self.refuse()

    do_PUT = do_DELETE = do_PATCH = do_OPTIONS = do_POST

    def refuse(self):
        # its body not read, whatever it is: the connection closed after the answer
        self.close_connection = True
        self.reply(405, "updategate: only GET and HEAD\n")

    def proxy(self):
        self.where = "-"
        if not aeragate.client_ok(self.client_address[0], Config.allow):
            self.reply(403, "updategate: this address may not use the Gateway\n")
            return
        if self.path.startswith("/"):
            self.reply(200, "updategate %s is running. Put this address in EUpdate's "
                            "Gateway setting.\n" % VERSION)
            return
        u = urlsplit(self.path)
        host = (u.hostname or "").lower()
        if u.scheme not in ("http", "https") or not host:
            self.reply(400, "updategate: expected a request like GET https://api.github.com/...\n")
            return
        if host not in Config.hosts:
            self.reply(403, "updategate: goes to GitHub only, not to %s\n" % host[:80])
            return
        if u.scheme != "https" and not Config.plain_ok:
            # every onward connection is TLS, checked (7.3): a token never crosses the internet in clear
            self.reply(403, "updategate: https only, not http://%s\n" % host[:80])
            return
        try:
            port = u.port or (443 if u.scheme == "https" else 80)
        except ValueError:
            self.reply(400, "updategate: a port that isn't one\n")
            return
        if host not in Config.extra and port != 443:
            self.reply(403, "updategate: GitHub on its own port only (443)\n")
            return
        self.where = "%s://%s" % (u.scheme, host)
        path = (u.path or "/") + ("?" + u.query if u.query else "")
        headers = {k: v for k, v in self.headers.items() if k.lower() not in HOP_BY_HOP}
        headers["Host"] = u.netloc.rsplit("@", 1)[-1]
        for attempt in (1, 2):
            try:
                conn = UP.get(u.scheme, host, port)
                conn.request(self.command, path, headers=headers)
                resp = conn.getresponse()
                break
            except ssl.SSLCertVerificationError as e:
                UP.drop(u.scheme, host, port)
                self.reply(502, "updategate: %s has an untrusted certificate (%s)\n" % (host, e.verify_message))
                return
            except aeragate.HomeNetwork:
                UP.drop(u.scheme, host, port)
                self.reply(403, "updategate: won't connect to the home network (%s)\n" % host)
                return
            except socket.gaierror:
                UP.drop(u.scheme, host, port)
                self.reply(502, "updategate: can't find %s\n" % host)
                return
            except (http.client.RemoteDisconnected, BrokenPipeError, ConnectionResetError,
                    http.client.CannotSendRequest, http.client.ResponseNotReady):
                UP.drop(u.scheme, host, port)       # a kept connection went stale
                if attempt == 2:
                    self.reply(502, "updategate: %s closed the connection\n" % host)
                    return
            except (OSError, http.client.HTTPException) as e:
                UP.drop(u.scheme, host, port)
                self.reply(504 if isinstance(e, socket.timeout) else 502,
                           "updategate: can't reach %s (%s)\n" % (host, e.__class__.__name__))
                return
        self.relay(resp, u.scheme, host, port)

    def relay(self, resp, scheme, host, port):
        """the answer as it came, the body a piece at a time: with its
        length when the server gave one, else chunked"""
        length = resp.getheader("Content-Length")
        body = self.command != "HEAD" and resp.status not in (204, 304) and resp.status >= 200
        self.send_response(resp.status, resp.reason)
        for k, v in resp.getheaders():
            if k.lower() not in HOP_BY_HOP:
                self.send_header(k, v)
        chunked = body and length is None
        if chunked:
            self.send_header("Transfer-Encoding", "chunked")
        elif length is not None:
            self.send_header("Content-Length", length)
        else:
            self.send_header("Content-Length", "0")
        self.end_headers()
        sent = 0
        try:
            while body:
                data = resp.read(PIECE)
                if not data:
                    break
                sent += len(data)
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data) if chunked else data)
            if chunked:
                self.wfile.write(b"0\r\n\r\n")
            if not body:
                resp.read()
        except (OSError, http.client.HTTPException):
            UP.drop(scheme, host, port)
            self.close_connection = True        # cut short: the Atari sees it end early
        if resp.will_close:
            UP.drop(scheme, host, port)
        self.note(resp.status, sent)


def parser():
    """the command line (aera-gateway reads a service's settings with it)"""
    ap = argparse.ArgumentParser(description="HTTPS gateway to GitHub for EUpdate on the Atari ST")
    ap.add_argument("--port", type=int, default=8680)
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--allow", action="append", default=[],
                    help="only this Atari's address may use the gateway (may repeat)")
    ap.add_argument("--host", action="append", default=[],
                    help="also go to this host (a GitHub Enterprise server; may repeat)")
    ap.add_argument("--allow-local", action="store_true",
                    help="a --host may be on the home network")
    ap.add_argument("--cafile", help="check servers against this CA instead of the system's roots")
    ap.add_argument("-v", "--verbose", action="store_true")
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    Config.allow = a.allow
    Config.extra = {h.lower() for h in a.host}
    Config.hosts = set(GITHUB) | Config.extra
    Config.allow_local = a.allow_local
    Config.cafile = a.cafile
    Config.verbose = a.verbose
    srv = ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.daemon_threads = True
    aeragate.say("updategate %s listening on %s:%d" % (VERSION, a.bind, a.port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
