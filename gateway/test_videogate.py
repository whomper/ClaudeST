#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""videogate's tests: the service on this computer with real ffmpeg and
aeravid, a stand-in yt-dlp (a script that answers as yt-dlp -J does) and
the video on a small web server here; the stream read as EVideo reads it.
Jellyfin's source against a stand-in Jellyfin on the loopback (the real
one is the Gateway's own, not this test's).

    python3 video/test_videogate.py [AERAVID]       (make test builds aeravid)

Needs ffmpeg. Standard Python only.
"""
import http.server
import json
import os
import shutil
import socket
import stat
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
AERAVID = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "build", "host", "aeravid"))
failed = 0


def check(ok, what):
    global failed
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    failed += not ok


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class Quiet(http.server.SimpleHTTPRequestHandler):
    """a file server with Range (bytes=N- and N-M), as a video site's: ffmpeg seeks with it"""

    def log_message(self, *a):
        pass

    def send_head(self):
        rng = self.headers.get("Range", "")
        path = self.translate_path(self.path)
        if not rng.startswith("bytes=") or not os.path.isfile(path):
            return super().send_head()
        size = os.path.getsize(path)
        a, _, b = rng[6:].partition("-")
        start, end = int(a or 0), min(int(b), size - 1) if b else size - 1   # (a range past the end: to the end)
        if start >= size:
            self.send_error(416)
            return None
        f = open(path, "rb")
        f.seek(start)
        self.send_response(206)
        self.send_header("Content-Type", "video/x-matroska")
        self.send_header("Content-Range", "bytes %d-%d/%d" % (start, end, size))
        self.send_header("Content-Length", str(end - start + 1))
        self.send_header("Accept-Ranges", "bytes")
        self.end_headers()
        return f


class Refuses(Quiet):
    """a site whose addresses expire (YouTube's 403s, a FireBee's report of 13 Dec 2026): /old/ is
    always refused; /new/ gives its file, its first answer cut off a third of the way through (once)"""
    cut = set()

    def send_head(self):
        if self.path.startswith("/old/"):
            self.send_error(403)
            return None
        self.path = self.path.replace("/new/", "/", 1)
        return super().send_head()

    def copyfile(self, src, dst):
        if self.path in Refuses.cut:
            return super().copyfile(src, dst)
        Refuses.cut.add(self.path)
        dst.write(src.read(os.fstat(src.fileno()).st_size // 3))
        dst.flush()


class Stalls(Quiet):
    """a server that stops sending once, a third of the way through a file's first answer, and
    holds the connection open (YouTube's, 9 Dec 2026); every other answer whole"""
    stalled = set()
    asked = []

    def copyfile(self, src, dst):
        Stalls.asked.append(self.headers.get("Range", ""))
        if self.path in Stalls.stalled:
            return super().copyfile(src, dst)
        Stalls.stalled.add(self.path)
        n = os.fstat(src.fileno()).st_size // 3
        dst.write(src.read(n))
        dst.flush()
        time.sleep(40)


def serve(folder, handler=None):
    port = free_port()
    h = lambda *a, **k: (handler or Quiet)(*a, directory=folder, **k)  # noqa: E731
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), h)
    srv.handle_error = lambda *a: None      # (ffmpeg closes a connection it has seeked away from)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, port


JF_USER = "0f1e2d3c4b5a69788796a5b4c3d2e1f0"
JF_KEY = "c0ffee00c0ffee00c0ffee00c0ffee00"
JF_EP = "aa11bb22cc33dd44ee55ff6600778899"       # an episode, stopped at 2 s
JF_SONG = "1234567890abcdef1234567890abcdef"     # a song: not a video


class StandInJellyfin(Quiet):
    """Jellyfin as videogate meets it: /Users/Me, /Items?Ids=, and
    /Videos/ID/stream with Range; each answer only with the MediaBrowser
    header's token. What it was asked is kept, to check no token went in
    an address"""
    asked = []

    def jf_token(self):
        a = self.headers.get("Authorization", "")
        return a.startswith("MediaBrowser ") and ('Token="%s"' % JF_KEY) in a

    def json(self, v):
        b = json.dumps(v).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        from urllib.parse import urlsplit, parse_qs
        StandInJellyfin.asked.append(self.path)
        if not self.jf_token():
            self.send_error(401)
            return
        u = urlsplit(self.path)
        qs = parse_qs(u.query)
        if u.path == "/Users/Me":
            return self.json({"Id": JF_USER, "Name": "atari"})
        if u.path == "/Items":
            ids = qs.get("Ids", [""])[0]
            if qs.get("UserId", [""])[0] != JF_USER:
                return self.json({"Items": [], "TotalRecordCount": 0})
            if ids == JF_EP:
                return self.json({"Items": [{
                    "Id": JF_EP, "Name": "The Test Card", "Type": "Episode", "MediaType": "Video",
                    "SeriesName": "Caf\u00e9 Signals", "ParentIndexNumber": 2, "IndexNumber": 5,
                    "RunTimeTicks": 40000000, "UserData": {"PlaybackPositionTicks": 20000000},
                    "MediaStreams": [{"Type": "Video", "Width": 480, "Height": 270, "RealFrameRate": 25.0},
                                     {"Type": "Audio"}]}], "TotalRecordCount": 1})
            if ids == JF_SONG:
                return self.json({"Items": [{"Id": JF_SONG, "Name": "A song", "Type": "Audio", "MediaType": "Audio",
                                             "RunTimeTicks": 1800000000}], "TotalRecordCount": 1})
            return self.json({"Items": [], "TotalRecordCount": 0})
        if u.path == "/Videos/%s/stream" % JF_EP and qs.get("static") == ["true"]:
            self.path = "/clip.mkv"
            f = self.send_head()
            if f:
                try:
                    shutil.copyfileobj(f, self.wfile)
                except OSError:
                    pass
                f.close()
            return
        self.send_error(404)


STANDIN = r'''#!/usr/bin/env python3
# a stand-in for yt-dlp: -J for the addresses the test knows, as yt-dlp answers
import json, sys
a = sys.argv[1:]
if a == ["--version"]:
    print("2099.01.01"); sys.exit(0)
url = a[-1]
known = json.load(open(%r))
# as yt-dlp does: the page fetched through the proxy it is given (only this computer's pages: the test's)
if "--proxy" in a and url.startswith("http://127.0.0.1"):
    import urllib.request, urllib.error
    px = a[a.index("--proxy") + 1]
    op = urllib.request.build_opener(urllib.request.ProxyHandler({"http": px, "https": px}))
    try:
        op.open(url, timeout=10).read()
    except urllib.error.HTTPError as e:
        if e.code == 403:
            print("ERROR: Unable to download webpage: HTTP Error 403: Forbidden (the proxy)", file=sys.stderr); sys.exit(1)
    except OSError as e:
        print("ERROR: " + str(e), file=sys.stderr); sys.exit(1)
if url not in known:
    print("ERROR: Unsupported URL: " + url, file=sys.stderr); sys.exit(1)
v = known[url]
# (each address's lookups counted; a site whose address expires: each lookup gives the next one, the last kept)
import os, hashlib
cf = %r + "." + hashlib.md5(url.encode()).hexdigest()[:8]
n = int(open(cf).read()) if os.path.exists(cf) else 0
open(cf, "w").write(str(n + 1))
if "urls" in v:
    v = dict(v, url=v["urls"][min(n, len(v["urls"]) - 1)])
json.dump(v, sys.stdout)
'''


class Gate:
    def __init__(self, work, args, env=None, script=None):
        """script: another videogate.py (an older Gateway's, with aeragate.py beside it)"""
        self.port = free_port()
        self.p = subprocess.Popen([sys.executable, script or os.path.join(HERE, "videogate.py"), "--bind", "127.0.0.1",
                                   "--port", str(self.port), "--yt-dlp", os.path.join(work, "yt-dlp"),
                                   "--aeravid", AERAVID] + args, stderr=open(os.path.join(work, "gate.log"), "a"),
                                  env=env)
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", self.port), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)

    def get(self, path, timeout=60):
        try:
            with urllib.request.urlopen("http://127.0.0.1:%d%s" % (self.port, path), timeout=timeout) as r:
                return r.status, r.headers.get("Content-Type", ""), r.read()
        except urllib.error.HTTPError as e:
            return e.code, "", e.read()

    def stop(self):
        self.p.terminate()
        self.p.wait()


def packets(data):
    out, i = [], 0
    while i + 8 <= len(data):
        t, fl, z, n = struct.unpack(">BBHL", data[i:i + 8])
        out.append((chr(t), fl, data[i + 8:i + 8 + n], z, n))
        i += 8 + n
    return out, i == len(data)


class UdpAtari:
    """a stand-in Atari for udp= (docs/UDP.md): its UDP endpoint, the TCP request kept open,
    the datagrams put at their offsets, the reports, the asks for what is missing"""

    def __init__(self, port, query, drop=0, quiet=False, tcp_after=None, refresh_at=None, pause_at=None):
        self.u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.u.bind(("127.0.0.1", 0))
        self.u.settimeout(0.05)
        self.t = socket.create_connection(("127.0.0.1", port), 10)
        self.t.sendall(("GET /play?%s&udp=%d HTTP/1.0\r\n\r\n" % (query, self.u.getsockname()[1])).encode())
        head = b""
        while b"\r\n\r\n" not in head:
            c = self.t.recv(1)
            if not c:
                break
            head += c
        self.head = head.decode("latin-1")
        m = re.search(r"X-Video-UDP: ([0-9a-f]{8})", self.head)
        self.token = int(m.group(1), 16) if m else None
        self.drop, self.quiet, self.tcp_after, self.refresh_at = drop, quiet, tcp_after, refresh_at
        self.pause_at, self.paused_n = pause_at, None
        self.data = {}                  # offset -> bytes
        self.n = self.dropped = self.wrong = self.asked = 0
        self.froms = set()
        self.tcp = b""

    def have(self):
        """the stream's bytes from 0 up to the first gap (pieces sent again may start inside others)"""
        out, off = bytearray(), 0
        while True:
            if off in self.data:
                d = self.data[off]
            else:
                d = next((v[off - o:] for o, v in self.data.items() if o < off < o + len(v)), None)
                if d is None:
                    break
            out += d
            off += len(d)
        return bytes(out)

    def run(self, limit=60):
        t0 = time.time()
        last_r = got = lost = 0
        asked = {}
        self.t.settimeout(0.01)
        while time.time() - t0 < limit:
            try:
                d, frm = self.u.recvfrom(2048)
                self.froms.add(frm)
                tok, off, start, n = struct.unpack(">LLHH", d[:12])
                self.n += 1
                if tok != self.token or len(d) != 12 + n:
                    self.wrong += 1
                elif self.drop and self.n % self.drop == 0 and off not in self.data:
                    self.dropped += 1
                    lost += 1
                elif self.tcp_after is None:
                    self.data[off] = d[12:]
                    got += 1
            except socket.timeout:
                pass
            try:
                c = self.t.recv(65536)
                if c:
                    self.tcp += c
                elif self.tcp_after is not None or self.quiet:
                    return "closed"
            except socket.timeout:
                pass
            except OSError:
                return "closed"
            now = time.time()
            h = self.have()
            ps, whole = packets(h)
            if ps and ps[-1][0] == "E" and (whole or self.tcp_after is not None):
                if not self.quiet:
                    self.t.sendall(b"R %d %d %d 200000\n" % (len(h), got, lost))
                return "ended"
            if self.tcp_after is not None and now - t0 > self.tcp_after and not getattr(self, "fell", 0):
                self.fell = 1
                self.t.sendall(b"T %d\n" % len(h))
            if self.tcp_after is not None and self.tcp:
                ps2, whole2 = packets(h + self.tcp)
                if ps2 and ps2[-1][0] == "E" and whole2:
                    return "ended"
            if self.quiet or self.tcp_after is not None:
                continue
            if self.pause_at is not None and now - t0 > self.pause_at:
                self.pause_at = None
                self.t.sendall(b"P\n")
                self.paused_at, self.paused_n = now, self.n
            if self.paused_n is not None and now - self.paused_at > 1.5 and not hasattr(self, "went"):
                self.went = self.n - self.paused_n
                self.t.sendall(b"G\n")
            if self.refresh_at is not None and now - t0 > self.refresh_at:
                self.refresh_at = None
                self.t.sendall(b"F\n")
            if now - last_r > 0.3:
                last_r = now
                self.t.sendall(b"R %d %d %d 200000\n" % (len(h), got, lost))
                got = lost = 0
                # the gaps: from the end of what is whole to the next piece come
                offs = sorted(o for o in self.data if o > len(h))
                if offs and now - asked.get(len(h), 0) > 0.2:
                    asked[len(h)] = now
                    self.asked += 1
                    self.t.sendall(b"N %d %d\n" % (len(h), offs[0] - len(h)))
        return "timed out"

    def close(self):
        self.u.close()
        self.t.close()


def q(**kw):
    from urllib.parse import urlencode
    return urlencode(kw)


def main():
    if not os.access(AERAVID, os.X_OK):
        sys.exit("test_videogate: no aeravid at %s (make test builds it)" % AERAVID)
    work = tempfile.mkdtemp()
    www = os.path.join(work, "www")
    os.makedirs(www)
    clip = os.path.join(www, "clip.mkv")
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=480x270:rate=25:duration=4",
                    "-c:v", "ffv1", clip], check=True)
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=25:duration=7",
                    "-c:v", "ffv1", os.path.join(www, "clip7.mkv")], check=True)
    srv, wport = serve(www)
    media = "http://127.0.0.1:%d/clip.mkv" % wport
    page = "https://videos.example.org/watch?v=abc"
    home = "http://127.0.0.1:%d/watch" % wport
    known = {
        page: {"title": "A test card – café 漢", "channel": "AERA", "duration": 4, "width": 480,
               "height": 270, "fps": 25, "is_live": False, "url": media, "http_headers": {"User-Agent": "test"}},
        home: {"title": "home", "duration": 4, "width": 480, "height": 270, "url": media},
        "http://127.0.0.1:%d/seven" % wport: {"title": "7 s", "duration": 7, "width": 320, "height": 180,
                                              "url": "http://127.0.0.1:%d/clip7.mkv" % wport},
        "https://videos.example.org/nourl": {"title": "x", "width": 480, "height": 270},
        "https://videos.example.org/broken": {"title": "x", "width": 480, "height": 270,
                                              "url": "http://127.0.0.1:%d/none.mkv" % wport},
    }
    with open(os.path.join(work, "known.json"), "w") as f:
        json.dump(known, f)
    yt = os.path.join(work, "yt-dlp")
    with open(yt, "w") as f:
        f.write(STANDIN % (os.path.join(work, "known.json"), os.path.join(work, "lookups")))
    os.chmod(yt, os.stat(yt).st_mode | stat.S_IEXEC)
    # videos.example.org must resolve for the address check: the test's own hosts file is not ours to
    # change, so the "page" is checked through a name that resolves: localhost stands in with --allow-local
    g = Gate(work, ["--allow-local"])
    try:
        s, _, b = g.get("/version")
        check(s == 200 and b.startswith(b"videogate 1.8, ffmpeg ") and b"yt-dlp 2099.01.01" in b, "/version: %r" % b[:60])
        s, _, b = g.get("/nothing")
        check(s == 404, "an unknown page: 404")
        # the page's address must be checked: example.org's name may not resolve in a sandbox
        try:
            socket.getaddrinfo("videos.example.org", 443)
            page_ok = True
        except OSError:
            page_ok = False
        url = page if page_ok else home
        if not page_ok:
            known[home] = dict(known[page])
            with open(os.path.join(work, "known.json"), "w") as f:
                json.dump(known, f)
        s, ct, b = g.get("/info?" + q(url=url))
        lines = dict(l.split("\t", 1) for l in b.decode("utf-8").splitlines())
        check(s == 200 and lines.get("width") == "480" and lines.get("duration") == "4" and lines.get("live") == "0",
              "/info: %s" % sorted(lines.items())[:4])
        s, ct, b = g.get("/play?" + q(url=url, fmt="st4", w=320, h=200, fps=1250))
        pk, whole = packets(b)
        kinds = "".join(p[0] for p in pk)
        check(s == 200 and ct == "application/x-aera-video", "/play: 200, application/x-aera-video")
        check(whole and all(p[4] % 2 == 0 and p[3] == 0 for p in pk), "every packet whole, even and its third field 0")
        check(kinds.startswith("HWPV") and kinds.endswith("E") and set(kinds[3:-1]) == {"V"},
              "the order: head, working, palette, frames, end (%s...%s)" % (kinds[:5], kinds[-2:]))
        ver, fmt, w, h, fps, snd, rate, dur, tl = struct.unpack(">HHHHHHLLH", pk[0][2][:22])
        title = pk[0][2][22:22 + tl].decode("latin-1")
        # 480x270 (16:9) inside 320x200 with square pixels: 320 x 180
        check((ver, fmt, w, h, fps, snd, rate, dur) == (1, 4, 320, 180, 1250, 0, 0, 4000),
              "the head: %s" % ((ver, fmt, w, h, fps, snd, rate, dur),))
        check(title == "A test card ? café ?", "the title in Latin-1, ? for what it lacks: %r" % title)
        check(pk[0][1] == 0, "the head's flags 0: the title Latin-1")
        # tenc=utf8: every script kept (Hebrew, decided 7 Dec 2026), the head marked
        s2, _, b2 = g.get("/play?" + q(url=url, fmt="st4", w=320, h=200, fps=1250, tenc="utf8"))
        pk2, _ = packets(b2)
        tl2 = struct.unpack(">H", pk2[0][2][20:22])[0] if pk2 else 0
        t2 = pk2[0][2][22:22 + tl2].decode("utf-8", "replace") if pk2 else ""
        check(s2 == 200 and pk2[0][1] == 1 and t2 == "A test card \u2013 caf\u00e9 \u6f22",
              "tenc=utf8: the title in UTF-8, the head's flags 1 (%r)" % t2)
        s3, _, b3 = g.get("/play?" + q(url=url, fmt="st4", w=320, h=200, fps=1250, tenc="koi8"))
        check(s3 == 400 and b"tenc" in b3, "tenc=koi8: 400")
        vs = [p for p in pk if p[0] == "V"]
        times = [struct.unpack(">L", p[2][:4])[0] for p in vs]
        check(45 <= len(vs) <= 50 and times == sorted(times) and times[0] == 0, "%d frames for 4 s at 12.5, in time order" % len(vs))
        check(vs[0][1] == 1 and all(p[1] == 0 for p in vs[1:]), "the first frame marked whole, no other")
        e = pk[-1][2]
        check(struct.unpack(">H", e[:2])[0] == 0, "it ends with 0: ended (%r)" % e[2:])
        # ST medium: pixels half as wide, the picture as many pixels across, half as high
        s, ct, b = g.get("/play?" + q(url=url, fmt="st2", w=640, h=200, fps=625, par=50))
        pk, _ = packets(b)
        ver, fmt, w, h = struct.unpack(">HHHH", pk[0][2][:8])
        # 16:9 in 640x200 of half-wide pixels: all 640 across (320 square), 180 high
        check((fmt, w, h) == (2, 640, 180), "st2, par 50: %dx%d" % (w, h))
        # the start later on: fewer frames, times from 0
        s, ct, b = g.get("/play?" + q(url=url, fmt="mono", w=160, h=96, fps=1250, at=2))
        pk, _ = packets(b)
        vs = [p for p in pk if p[0] == "V"]
        dur = struct.unpack(">L", pk[0][2][16:20])[0]
        check(20 <= len(vs) <= 26 and dur == 2000 and "P" not in "".join(p[0] for p in pk),
              "at=2: %d frames, 2000 ms left, no palette for mono" % len(vs))
        # the limit: kbs low, the same video sends less
        s, ct, b1 = g.get("/play?" + q(url=url, fmt="tc16", w=320, h=200, fps=1250))
        s, ct, b2 = g.get("/play?" + q(url=url, fmt="tc16", w=320, h=200, fps=1250, kbs=60))
        check(len(b2) < len(b1), "kbs=60 sends less than no limit (%d < %d KB)" % (len(b2) // 1024, len(b1) // 1024))
        # grey: no colour in the palette; bw: black and white only; pal: the screen's colours as given
        def palette_of(b):
            pk, _ = packets(b)
            p = [x for x in pk if x[0] == "P"][0][2]
            n = struct.unpack(">H", p[2:4])[0]
            return [tuple(p[4 + 3 * i:7 + 3 * i]) for i in range(n)]
        s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, col="grey"))
        check(s == 200 and all(r == g_ == b_ for r, g_, b_ in palette_of(b)), "col=grey: a palette of greys")
        s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, col="bw"))
        check(s == 200 and set(palette_of(b)) == {(0, 0, 0), (255, 255, 255)}, "col=bw: black and white")
        mine = "ffffff000000ff000000ff00" + "0000ff" + "00ffff" + "ffff00" + "ff00ff" + "bbbbbb" * 8
        s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, pal=mine))
        check(s == 200 and palette_of(b) == [tuple(bytes.fromhex(mine)[i:i + 3]) for i in range(0, 48, 3)],
              "pal=: the screen's 16 colours used as given")
        s, _, b = g.get("/play?" + q(url=url, fmt="f6", w=160, h=96, fps=1250))
        check(s == 200 and palette_of(b)[63] == (0, 0, 0), "f6: its last pen, 255, black")
        # vq=1 (decided 12 Dec 2026): the codebook's Q frames for st4, f6, f8, tc16, the book cleared at the
        # first frame and each 5 s of the video (the clip's 4 s from 0: the first only; from 3 s: at 5 s too)
        s, _, b = g.get("/play?" + q(url=url, fmt="f8", w=160, h=96, fps=1250, vq=1))
        pk, whole = packets(b)
        fr = [p for p in pk if p[0] in "VQ"]
        check(s == 200 and whole and fr and all(p[0] == "Q" for p in fr), "vq=1 f8: Q frames (%d)" % len(fr))
        check([i for i, p in enumerate(fr) if p[1] & 2] == [0] and fr[0][1] & 1, "vq=1: the book cleared at the first frame")
        url7 = "http://127.0.0.1:%d/seven" % wport
        s, _, b = g.get("/play?" + q(url=url7, fmt="st4", w=160, h=96, fps=1250, vq=1, at=3))
        fr = [p for p in packets(b)[0] if p[0] in "VQ"]
        cl = [struct.unpack(">L", p[2][:4])[0] for p in fr if p[1] & 2]
        check(s == 200 and len(cl) == 2 and cl[0] == 0 and 1900 <= cl[1] <= 2100,
              "vq=1 from 3 s: the book cleared at the first frame and at 5 s of the video (%s ms from at)" % cl)
        # udp= (1.5, docs/UDP.md): the same stream as datagrams, the token, healed loss, the refresh, the
        # fallback to TCP, the end when the Atari stops reporting
        s, _, tcp_b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250))
        qs = q(url=url, fmt="st4", w=160, h=96, fps=1250)
        a = UdpAtari(g.port, qs)
        try:
            r = a.run()
            check(r == "ended" and a.token is not None and a.have() == tcp_b and not a.wrong and a.tcp == b"" and
                  a.froms == {("127.0.0.1", g.port)},
                  "udp: the stream as datagrams, byte for byte the TCP one, from the service's port, the token %s "
                  "(%s, %d datagrams, %d bytes)" % ("%08x" % a.token if a.token else None, r, a.n, len(a.have())))
        finally:
            a.close()
        a = UdpAtari(g.port, qs, drop=5)
        try:
            r = a.run()
            check(r == "ended" and a.dropped > 0 and a.have() == tcp_b,
                  "udp: every 5th datagram lost (%d), asked again (%d asks): the stream whole (%s)" % (a.dropped, a.asked, r))
        finally:
            a.close()
        a = UdpAtari(g.port, q(url=url, fmt="st4", w=160, h=96, fps=1250, ahead=1), refresh_at=1.0)
        try:
            r = a.run()
            ps, _ = packets(a.have())
            wholes = [i for i, p in enumerate(ps) if p[0] == "V" and p[1] & 1]
            check(r == "ended" and len(wholes) >= 2, "udp: F asks a whole picture: whole frames at packets %s (%s)" %
                  (wholes[:4], r))
        finally:
            a.close()
        a = UdpAtari(g.port, q(url=url, fmt="st4", w=160, h=96, fps=1250, ahead=1), pause_at=1.0)
        try:
            r = a.run()
            check(r == "ended" and getattr(a, "went", 99) <= 3 and a.have() == tcp_b,
                  "udp: P pauses the datagrams (%s in 1.5 s), G goes on, the stream whole (%s)" % (getattr(a, "went", None), r))
        finally:
            a.close()
        a = UdpAtari(g.port, qs, tcp_after=0.5)
        try:
            r = a.run()
            check(r == "ended" and a.have() + a.tcp == tcp_b,
                  "udp: T 0 (nothing came): the rest over TCP, the stream whole (%s, %d bytes by TCP)" % (r, len(a.tcp)))
        finally:
            a.close()
        a = UdpAtari(g.port, q(url=url7, fmt="st4", w=160, h=96, fps=1250), quiet=True)
        try:
            t0 = time.time()
            r = a.run(limit=20)
            check(r == "closed" and time.time() - t0 < 12, "udp: no reports: the session ends (%s after %.1f s)" %
                  (r, time.time() - t0))
        finally:
            a.close()
        s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, udp=0))
        check(s == 400, "udp=0: refused (%d)" % s)
        s, _, b = g.get("/play?" + q(url=url, fmt="mono", w=160, h=96, fps=1250, vq=1))
        fr = [p for p in packets(b)[0] if p[0] in "VQ"]
        check(s == 200 and fr and all(p[0] == "V" for p in fr), "vq=1 mono: V frames, as ever (no codebook for it)")
        s, _, b = g.get("/play?" + q(url=url, fmt="f8", w=160, h=96, fps=1250, vq=2))
        check(s == 400, "vq=2: 400")
        for bad in (dict(col="red"), dict(pal="ffffff"), dict(pal="zz" * 48)):
            s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, **bad))
            check(s == 400, "400 for %s" % bad)
        # bad requests
        for bad, why in ((dict(fmt="st4", w=320, h=200, fps=1250), "no url"),
                         (dict(url=url, fmt="xx", w=320, h=200, fps=1250), "a format"),
                         (dict(url=url, fmt="st4", w=100, h=200, fps=1250), "w not a multiple of 16"),
                         (dict(url=url, fmt="st4", w=320, h=2000, fps=1250), "h too large"),
                         (dict(url=url, fmt="st4", w=320, h=200, fps=50), "fps too low"),
                         (dict(url=url, fmt="st4", w=320, h=200, fps=1250, snd="s8m"), "sound without its rate"),
                         (dict(url="ftp://x/y", fmt="st4", w=320, h=200, fps=1250), "not http"),
                         (dict(url="http://a b/", fmt="st4", w=320, h=200, fps=1250), "a space in the address")):
            s, _, b = g.get("/play?" + q(**bad))
            check(s == 400 and b.startswith(b"videogate: "), "400 for %s: %r" % (why, b.strip()[:50]))
        s, _, b = g.get("/play?" + q(url="https://videos.example.org/nourl", fmt="st4", w=320, h=200, fps=1250))
        check(s in (502, 404), "no stream in yt-dlp's answer: %d" % s)
        # the stream where yt-dlp's -J may put it: only in requested_downloads; an address it reads as a
        # list (its first video); none at all (502, and the Gateway's log says what yt-dlp gave, no address)
        base = "http://127.0.0.1:%d/" % wport
        vid = {"title": "x", "duration": 4, "width": 480, "height": 270}
        known[base + "dl"] = dict(vid, requested_downloads=[{"format_id": "160", "url": media}])
        known[base + "list"] = {"_type": "playlist", "title": "a list", "entries": [dict(vid, url=media)]}
        known[base + "none"] = dict(vid, format_id="160", protocol="https",
                                    formats=[{"format_id": "160", "protocol": "https"}])
        with open(os.path.join(work, "known.json"), "w") as f:
            json.dump(known, f)
        for name in ("dl", "list"):
            s, _, b = g.get("/play?" + q(url=base + name, fmt="mono", w=160, h=96, fps=1250))
            pk, _ = packets(b)
            check(s == 200 and any(p[0] == "V" for p in pk), "the stream found: %s (%d, %d frames)" % (
                {"dl": "only in requested_downloads", "list": "a list's first video"}[name], s,
                sum(1 for p in pk if p[0] == "V")))
        known[base + "empty"] = {"_type": "playlist", "title": "a page", "entries": []}
        with open(os.path.join(work, "known.json"), "w") as f:
            json.dump(known, f)
        s, _, b = g.get("/play?" + q(url=base + "empty", fmt="mono", w=160, h=96, fps=1250))
        check(s == 404 and b"no video at that address" in b, "an empty list (yt-dlp's generic page): 404, no video (%d)" % s)
        s, _, b = g.get("/play?" + q(url=base + "none", fmt="mono", w=160, h=96, fps=1250))
        glog = open(os.path.join(work, "gate.log")).read()
        check(s == 502 and b"no stream for that video" in b and
              "no stream for that video: yt-dlp gave a video, format 160 (https), 1 formats (https), 0 with an address" in glog,
              "no stream: 502, and the log says what yt-dlp gave")
        s, _, b = g.get("/info?" + q(url="http://127.0.0.1:%d/unknown" % wport))
        check(s == 404, "an address yt-dlp doesn't know: 404 (%r)" % b.strip()[:60])
        known["http://127.0.0.1:%d/broken" % wport] = known["https://videos.example.org/broken"]
        with open(os.path.join(work, "known.json"), "w") as f:
            json.dump(known, f)
        s, _, b = g.get("/play?" + q(url="http://127.0.0.1:%d/broken" % wport, fmt="st4", w=320, h=200, fps=1250))
        pk, _ = packets(b)
        check(s == 200 and pk[-1][0] == "E" and struct.unpack(">H", pk[-1][2][:2])[0] == 1,
              "a stream that doesn't open: E with 1 (%r)" % (pk[-1][2][2:60] if pk else b""))
        # one Atari, one video: three asked at once from here, each stops the one before (a jump,
        # then another: the Gateway's places not held by streams nobody reads); the last plays whole
        import concurrent.futures as cf
        with cf.ThreadPoolExecutor(3) as ex:
            fs = []
            for _ in range(3):
                fs.append(ex.submit(g.get, "/play?" + q(url=url, fmt="tc16", w=320, h=200, fps=1250)))
                time.sleep(0.3)
            res = [f.result() for f in fs]
        last = packets(res[-1][2])[0]
        check(res[-1][0] == 200 and sum(1 for p in last if p[0] == "V") >= 45 and last[-1][0] == "E",
              "three from one Atari: the last plays whole (%s)" % [r[0] for r in res])
        glog = open(os.path.join(work, "gate.log")).read()
        check(glog.count("another video asked for") >= 2, "and the two before it stopped (the log says so)")
        # two Ataris playing (not reading: their places held), a third Atari: 503
        held = []
        for src in ("127.0.0.2", "127.0.0.3"):
            sk = socket.socket()
            sk.bind((src, 0))
            sk.connect(("127.0.0.1", g.port))
            sk.sendall(("GET /play?%s HTTP/1.0\r\n\r\n" % q(url=url, fmt="st4", w=320, h=200, fps=1250)).encode())
            held.append(sk)
        time.sleep(1.5)
        s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250))
        check(s == 503 and b"too many videos at once" in b, "two other Ataris playing: a third 503 (%d)" % s)
        for sk in held:
            sk.close()
        # an Atari that stops reading for a while (paused, its memory full): the clock waits, no
        # frame is left out for the time it didn't read (a small receive buffer, so the Gateway's
        # sends are held)
        def held_read(pause, **kw):
            sk = socket.socket()
            sk.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            sk.connect(("127.0.0.1", g.port))
            sk.sendall(("GET /play?%s HTTP/1.0\r\n\r\n" % q(**kw)).encode())
            data = b""
            t0 = time.time()
            while True:
                if pause and time.time() - t0 > 0.5:
                    time.sleep(pause)
                    pause = 0
                d = sk.recv(4096)
                if not d:
                    break
                data += d
            sk.close()
            body = data.partition(b"\r\n\r\n")[2]
            t = [struct.unpack(">L", p[2][:4])[0] for p in packets(body)[0] if p[0] == "V"]
            return max(b - a for a, b in zip(t, t[1:])) if len(t) > 1 else 99999
        # (a clip of noise: every frame a whole picture's bytes, more than the loopback's buffers hold)
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=480x270:rate=25:duration=4",
                        "-vf", "noise=alls=100:allf=t", "-c:v", "ffv1", os.path.join(www, "noise.mkv")], check=True)
        noisy = "http://127.0.0.1:%d/noisy" % wport
        known[noisy] = {"title": "noise", "duration": 4, "width": 480, "height": 270,
                        "url": "http://127.0.0.1:%d/noise.mkv" % wport}
        with open(os.path.join(work, "known.json"), "w") as f:
            json.dump(known, f)
        gap = held_read(5, url=noisy, fmt="tc16", w=640, h=480, fps=1250)
        check(gap < 1500, "a 5 s pause in reading: the frames go on from where it stopped (the longest gap %d ms)" % gap)
        for bad in (dict(ahead=0), dict(ahead=500)):
            s, _, b = g.get("/play?" + q(url=url, fmt="st4", w=160, h=96, fps=1250, **bad))
            check(s == 400 and b"ahead out of" in b, "400 for %s" % bad)
        s, _, b = g.get("/play?" + q(url=url, fmt="mono", w=160, h=96, fps=1250, at="1.5", ahead=10))
        pk, _ = packets(b)
        dur = struct.unpack(">L", pk[0][2][16:20])[0] if s == 200 else 0
        check(s == 200 and dur == 2500 and pk[-1][0] == "E", "at=1.5, ahead=10: 2500 ms left, played to its end")
        # an Atari that stops reading: the service carries on with others
        sk = socket.create_connection(("127.0.0.1", g.port))
        sk.sendall(("GET /play?%s HTTP/1.0\r\n\r\n" % q(url=url, fmt="st4", w=320, h=200, fps=1250)).encode())
        time.sleep(1)
        s, _, b = g.get("/version", timeout=10)
        check(s == 200, "one Atari paused (not reading), another served")
        sk.close()
        # the sound (DESIGN.md 7): as the Atari's DMA plays it, every frame of it from `at`, in time
        # order with the picture's frames. A clip with a 1 kHz tone in it (as yt-dlp's "b": both in one
        # stream); the picture and the tone apart (YouTube's way: requested_formats, the picture's and
        # the sound's); one without sound (silence sent, so the Atari's clock is fed)
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=480x270:rate=25:duration=4",
                        "-f", "lavfi", "-i", "aevalsrc=0.8*sin(2*PI*1000*t):s=44100:d=4",
                        "-c:v", "ffv1", "-c:a", "flac", os.path.join(www, "both.mkv")], check=True)
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "aevalsrc=0.8*sin(2*PI*500*t):s=48000:d=4",
                        "-c:a", "flac", os.path.join(www, "tone.mka")], check=True)
        both = "http://127.0.0.1:%d/both" % wport
        apart = "http://127.0.0.1:%d/apart" % wport
        known[both] = {"title": "both", "duration": 4, "width": 480, "height": 270, "acodec": "flac",
                       "url": "http://127.0.0.1:%d/both.mkv" % wport}
        known[apart] = {"title": "apart", "duration": 4, "width": 480, "height": 270, "requested_formats": [
            {"url": media, "vcodec": "ffv1", "acodec": "none"},
            {"url": "http://127.0.0.1:%d/tone.mka" % wport, "vcodec": "none", "acodec": "flac"}]}
        with open(os.path.join(work, "known.json"), "w") as f:
            json.dump(known, f)

        def sound(addr, snd, **kw):
            s, _, b = g.get("/play?" + q(url=addr, fmt="st4", w=160, h=96, fps=1250, snd=snd, **kw))
            pk, whole = packets(b)
            hd = struct.unpack(">HHHHHHLLH", pk[0][2][:22]) if s == 200 else (0,) * 9
            aps = [p for p in pk if p[0] == "A"]
            data = b"".join(p[2][4:] for p in aps)
            return s, pk, whole, hd, aps, data

        def contiguous(aps, rate, bpf):
            n, ok = 0, True
            for p in aps:
                ok &= struct.unpack(">L", p[2][:4])[0] == n * 1000 // rate and p[4] % 2 == 0
                n += (p[4] - 4) // bpf
            return ok

        s, pk, whole, hd, aps, data = sound(both, "s8m@12517")
        kinds = "".join(p[0] for p in pk)
        check(s == 200 and whole and hd[5:7] == (1, 12517), "snd=s8m@12517: the head says sound 1 at 12517 Hz (%s)" % (hd[5:7],))
        check(abs(len(data) - 4 * 12517) <= 12517 // 12 and contiguous(aps, 12517, 1),
              "every frame of the sound, each packet after the last with no gap (%d of %d)" % (len(data), 4 * 12517))
        check(kinds.endswith("AE") or kinds.endswith("VE"), "the end after the sound's last (%s)" % kinds[-4:])
        # in time order with the frames: the sound sent before each frame never more than one
        # frame past it, and never far behind it (what ffmpeg had made)
        order, lag, last_a = True, 0, 0
        for p in pk:
            if p[0] == "A":
                last_a = struct.unpack(">L", p[2][:4])[0] + (p[4] - 4) * 1000 // 12517
            elif p[0] == "V":
                t = struct.unpack(">L", p[2][:4])[0]
                order &= last_a <= t + 81
                lag = max(lag, t - last_a)
        check(order and lag <= 1000, "in time order with the frames (the sound at most %d ms behind a frame)" % lag)
        sig = [x - 256 if x > 127 else x for x in data[12517:12517 + 2000]]
        check(max(sig) > 40 and min(sig) < -40, "the tone in it, signed 8-bit (%d to %d)" % (min(sig), max(sig)))
        s, pk, whole, hd, aps, data = sound(apart, "s16s@24585")
        sig = [struct.unpack(">h", data[i:i + 2])[0] for i in range(24585 * 4, 24585 * 4 + 4000, 4)]
        check(s == 200 and hd[5:7] == (4, 24585) and abs(len(data) - 4 * 24585 * 4) <= 24585 * 4 // 12 and
              contiguous(aps, 24585, 4) and max(sig) > 5000,
              "a picture and its sound apart (requested_formats): s16s, the tone from the sound's own stream")
        s, pk, whole, hd, aps, data = sound(url, "s8s@12517")
        check(s == 200 and hd[5:7] == (2, 12517) and abs(len(data) - 4 * 12517 * 2) <= 12517 * 2 // 12 and
              not any(data) and "V" in "".join(p[0] for p in pk),
              "a video without sound: silence, every frame of it (%d bytes)" % len(data))
        s, pk, whole, hd, aps, data = sound(both, "u8m@12517")
        mid = sum(data[12517:25034]) / 12517 if len(data) >= 25034 else 0
        check(s == 200 and hd[5] == 8 and abs(mid - 128) < 4 and max(data[12517:14517]) > 0xc0 and min(data[12517:14517]) < 0x40,
              "u8m: unsigned, the tone round 0x80 (its mean %.1f)" % mid)
        s, pk, whole, hd, aps, data = sound(both, "s8m@12517", at=2)
        check(s == 200 and abs(len(data) - 2 * 12517) <= 12517 // 12 and struct.unpack(">L", aps[0][2][:4])[0] == 0,
              "at=2: the sound's last 2 s, its times from 0 (%d bytes)" % len(data))
        # G.711 u-law (m8m, m8s): a byte a sample, the Atari expanding it to 16 bits; the tone at
        # its level (0.8: about 26000), its silence 0xFF
        def ulaw(c):
            u = ~c & 0xFF
            t = (((u & 0x0F) << 3) + 0x84) << ((u & 0x70) >> 4)
            return 0x84 - t if u & 0x80 else t - 0x84
        s, pk, whole, hd, aps, data = sound(both, "m8m@12517")
        sig = [ulaw(c) for c in data[12517:14517]]
        check(s == 200 and hd[5:7] == (16, 12517) and abs(len(data) - 4 * 12517) <= 12517 // 12 and
              contiguous(aps, 12517, 1) and 24000 < max(sig) < 28000 and -28000 < min(sig) < -24000,
              "m8m: u-law mono, the tone at 16-bit's level (%d to %d), a byte a sample" % (min(sig), max(sig)))
        s, pk, whole, hd, aps, data = sound(url, "m8s@12517")
        check(s == 200 and hd[5] == 32 and abs(len(data) - 4 * 12517 * 2) <= 12517 * 2 // 12 and
              data and all(c == 0xFF for c in data),
              "m8s: a video without sound, u-law's silence (0xFF), %d bytes" % len(data))
        # 12-bit (p12m, p12s): two samples in three bytes, the first's 12 bits then the second's; the
        # tone at its level, the times of whole groups, silence 0
        def unpack12(b):
            out = []
            for i in range(0, len(b) - 2, 3):
                a = b[i] << 4 | b[i + 1] >> 4
                c = (b[i + 1] & 15) << 8 | b[i + 2]
                out += [(a - 4096 if a & 2048 else a) << 4, (c - 4096 if c & 2048 else c) << 4]
            return out
        s, pk, whole, hd, aps, data = sound(both, "p12m@12517")
        sig = unpack12(data[3 * 12517 // 2 // 3 * 3:][:3000])
        times = all(struct.unpack(">L", p[2][:4])[0] == n * 1000 // 12517
                    for p, n in zip(aps, [0] + list(__import__("itertools").accumulate((p[4] - 4) * 2 // 3 for p in aps))))
        check(s == 200 and hd[5:7] == (64, 12517) and abs(len(data) - 4 * 12517 * 3 // 2) <= 12517 // 8 and
              all((p[4] - 4) % 6 == 0 for p in aps) and times and 25000 < max(sig) < 27000 and -27000 < min(sig) < -25000,
              "p12m: 12-bit mono, three bytes for two samples, the tone at its level (%d to %d)" % (min(sig), max(sig)))
        s, pk, whole, hd, aps, data = sound(url, "p12s@12517")
        check(s == 200 and hd[5] == 128 and abs(len(data) - 4 * 12517 * 3) <= 12517 * 3 // 12 and data and not any(data),
              "p12s: a video without sound, 12-bit stereo's silence, %d bytes" % len(data))
        import videogate as vg
        check(vg.pack12(struct.pack(">4h", 32767, -32768, 16, -9)) == bytes((0x7f, 0xf8, 0x00, 0x00, 0x1f, 0xff)),
              "pack12: the extremes clipped to 12 bits, 16 one step, -9 rounded to -1")
        for bad in ("s8m", "s8m@1000", "s8m@99999", "s32@12517", "S8M@12517", "m8x@12517", "m8m", "p12x@12517"):
            s, _, b = g.get("/play?" + q(url=both, fmt="st4", w=160, h=96, fps=1250, snd=bad))
            check(s == 400 and b"snd:" in b, "400 for snd=%s" % bad)
    finally:
        g.stop()
    # the proxy yt-dlp and ffmpeg go through: every host checked, a CONNECT's too
    sys.path.insert(0, HERE)
    import videogate
    # an address typed with Caps Lock: the scheme, the host and YouTube's words in lowercase, the ID as typed
    for typed, want in (
            ("HTTPS://WWW.YOUTUBE.COM/WATCH?V=1x8aWahcXTg", "https://www.youtube.com/watch?v=1x8aWahcXTg"),
            ("https://YouTube.com/Shorts/AbCdEfGhIjK", "https://youtube.com/shorts/AbCdEfGhIjK"),
            ("HTTPS://YOUTU.BE/1x8aWahcXTg?SI=XyZ", "https://youtu.be/1x8aWahcXTg?si=XyZ"),
            ("https://www.youtube.com/watch?v=1x8aWahcXTg&LIST=PLaBc&t=30s",
             "https://www.youtube.com/watch?v=1x8aWahcXTg&list=PLaBc&t=30s"),
            ("HTTPS://VIDEOS.EXAMPLE.ORG/Clip/ABC.MP4", "https://videos.example.org/Clip/ABC.MP4")):
        got = videogate.plain_url(typed)
        check(got == want, "the address as yt-dlp knows it: %s -> %s" % (typed, got))
    for allow, want in ((False, 403), (True, 200)):
        px = videogate.CheckedProxy(allow)
        # (a raw request: urllib leaves the proxy out for 127.0.0.1 where no_proxy says so)
        sk = socket.create_connection(("127.0.0.1", px.port), 5)
        sk.sendall(("GET http://127.0.0.1:%d/clip.mkv HTTP/1.0\r\nHost: x\r\n\r\n" % wport).encode())
        resp = b""
        while b"\r\n\r\n" not in resp or len(resp.partition(b"\r\n\r\n")[2]) < 16:
            d = sk.recv(65536)
            if not d:
                break
            resp += d
        sk.close()
        got = int(resp.split(b" ")[1]) if resp.startswith(b"HTTP/") else 0
        body = resp.partition(b"\r\n\r\n")[2][:16]
        check(got == want and (want != 200 or body == open(clip, "rb").read(16)),
              "the proxy, %s --allow-local: a page on this computer %d" % ("with" if allow else "without", got))
        sk = socket.create_connection(("127.0.0.1", px.port), 5)
        sk.sendall(("CONNECT 127.0.0.1:%d HTTP/1.1\r\nHost: x\r\n\r\n" % wport).encode())
        first = sk.recv(64).split(b"\r\n")[0]
        sk.close()
        check((b" 403 " in first) == (not allow) and (b" 200 " in first) == allow,
              "the proxy's CONNECT, %s --allow-local: %r" % ("with" if allow else "without", first))
        sk = socket.create_connection(("127.0.0.1", px.port), 5)
        sk.sendall(b"GET ftp://127.0.0.1/x HTTP/1.1\r\n\r\n")
        check(b" 400 " in sk.recv(64), "the proxy refuses what isn't http (400)")
        sk.close()
    # without --allow-local: an address on the home network refused
    g = Gate(work, [])
    try:
        s, _, b = g.get("/play?" + q(url=home, fmt="st4", w=320, h=200, fps=1250))
        check(s == 403 and b"home network" in b, "without --allow-local, a home address: 403 (%r)" % b.strip())
    finally:
        g.stop()
    # Jellyfin on the loopback (no --allow-local: it is the Gateway's own, not the home network)
    jport = free_port()
    jh = lambda *a, **k: StandInJellyfin(*a, directory=www, **k)  # noqa: E731
    jsrv = http.server.ThreadingHTTPServer(("127.0.0.1", jport), jh)
    jsrv.handle_error = lambda *a: None
    threading.Thread(target=jsrv.serve_forever, daemon=True).start()
    g = Gate(work, ["--jellyfin-port", str(jport)])
    try:
        s, _, b = g.get("/info?" + q(jf=JF_EP, key=JF_KEY))
        lines = dict(l.split("\t", 1) for l in b.decode("utf-8").splitlines()) if s == 200 else {}
        check(s == 200 and lines.get("title") == "Café Signals: The Test Card" and lines.get("duration") == "4" and
              lines.get("width") == "480" and lines.get("series") == "Café Signals" and lines.get("season") == "2" and
              lines.get("episode") == "5" and lines.get("resume") == "2",
              "Jellyfin /info: title, length, size, series 2x5, resume at 2 s (%d %s)" % (s, sorted(lines.items())[:3]))
        guid = "%s-%s-%s-%s-%s" % (JF_EP[:8], JF_EP[8:12], JF_EP[12:16], JF_EP[16:20], JF_EP[20:])
        s, _, b = g.get("/info?" + q(jf=guid.upper(), key=JF_KEY))
        check(s == 200, "Jellyfin /info: the id as a GUID with dashes, in capitals (%d)" % s)
        StandInJellyfin.asked = []
        s, ct, b = g.get("/play?" + q(jf=JF_EP, key=JF_KEY, fmt="st4", w=320, h=200, fps=1250, at=2))
        pk, whole = packets(b)
        vs = [p for p in pk if p[0] == "V"]
        fmt, w, h, fps, snd, rate, dur, tl = struct.unpack(">HHHHHLLH", pk[0][2][2:22]) if pk else (0,) * 8
        title = pk[0][2][22:22 + tl].decode("latin-1") if pk else ""
        check(s == 200 and whole and (w, h, dur) == (320, 180, 2000) and 20 <= len(vs) <= 26 and
              title == "Café Signals: The Test Card" and pk[-1][0] == "E" and struct.unpack(">H", pk[-1][2][:2])[0] == 0,
              "Jellyfin /play from the resume (at=2): 320x180, 2000 ms, %d frames, ended, %r" % (len(vs), title))
        streams = [a for a in StandInJellyfin.asked if a.startswith("/Videos/")]
        check(streams and all(JF_KEY not in a and "api" not in a.lower() for a in StandInJellyfin.asked),
              "Jellyfin: the stream fetched (%d requests), the token in the header, never in an address" % len(streams))
        for bad, want, words in ((dict(jf=JF_EP, key="0" * 32), 403, b"Jellyfin refused the key"),
                                 (dict(jf="ab" * 16, key=JF_KEY), 404, b"no such video in Jellyfin"),
                                 (dict(jf=JF_SONG, key=JF_KEY), 415, b"not a video"),
                                 (dict(jf="../../Users", key=JF_KEY), 400, b"jf: not a Jellyfin item"),
                                 (dict(jf=JF_EP, key="a b"), 400, b"key: not a Jellyfin key")):
            s, _, b = g.get("/play?" + q(fmt="st4", w=320, h=200, fps=1250, **bad))
            check(s == want and words in b, "Jellyfin: %d %s (%d %r)" % (want, words.decode(), s, b.strip()[:50]))
        # the lease ended with the video: its address through the proxy refused now
        import videogate as vg
        px = vg.CheckedProxy(False)
        sk = socket.create_connection(("127.0.0.1", px.port), 5)
        sk.sendall(("GET http://jellyfin.invalid/%s/Videos/%s/stream?static=true HTTP/1.0\r\n\r\n" % ("0" * 32, JF_EP)).encode())
        check(b" 403 " in sk.recv(64), "the proxy: a Jellyfin address without a lease refused (403)")
        sk.close()
    finally:
        g.stop()
    # a proxy in the environment (a unit's Environment= line): Jellyfin still asked on the
    # loopback, the token never sent to the proxy
    trap = socket.socket()
    trap.bind(("127.0.0.1", 0))
    trap.listen(4)
    trap.settimeout(0.5)
    purl = "http://127.0.0.1:%d" % trap.getsockname()[1]
    env = dict(os.environ, http_proxy=purl, HTTP_PROXY=purl, all_proxy=purl, no_proxy="")
    g = Gate(work, ["--jellyfin-port", str(jport)], env=env)
    try:
        s, _, b = g.get("/info?" + q(jf=JF_EP, key=JF_KEY))
        try:
            trap.accept()[0].close()
            reached = True
        except OSError:
            reached = False
        check(s == 200 and not reached,
              "http_proxy set: Jellyfin asked on the loopback, the proxy never reached (%d, %s)" % (s, reached))
    finally:
        g.stop()
        trap.close()
    jsrv.shutdown()
    jsrv.server_close()
    g = Gate(work, ["--jellyfin-port", str(jport)])
    try:
        s, _, b = g.get("/info?" + q(jf=JF_EP, key=JF_KEY))
        check(s == 502 and b"Jellyfin isn't answering on the Gateway." in b, "Jellyfin not running: 502, said so (%r)" % b.strip())
    finally:
        g.stop()
    # a Gateway too slow for the video (its ffmpeg giving the frames at half their rate): the frames
    # left out late, and the log saying the time went on ffmpeg, with the machine's load
    slow = os.path.join(work, "slow-ffmpeg")
    with open(slow, "w") as f:
        f.write("#!%s\nimport subprocess, sys, time\n"
                "p = subprocess.Popen(['ffmpeg'] + sys.argv[1:], stdout=subprocess.PIPE, close_fds=False)\n"
                "while True:\n    b = p.stdout.read(65536)\n    if not b: break\n"
                "    sys.stdout.buffer.write(b); sys.stdout.buffer.flush(); time.sleep(0.04)\n" % sys.executable)
    os.chmod(slow, 0o755)
    g = Gate(work, ["--allow-local", "--ffmpeg", slow])
    try:
        s, _, b = g.get("/play?" + q(url=url, fmt="tc16", w=320, h=200, fps=2500))
        time.sleep(0.5)
        glog = [l for l in open(os.path.join(work, "gate.log")).read().splitlines() if "watched a video" in l]
        check(s == 200 and glog and "left out late" in glog[-1] and "waiting on ffmpeg (the Gateway's load" in glog[-1],
              "a slow Gateway: the log says frames were left out, waiting on ffmpeg (%s)" % (glog[-1:] or "no line"))
    finally:
        g.stop()
    # a video site's server that stops sending mid-file: ffmpeg asks again from where it was, and
    # the video plays to its end (it waited for ever before, 9 Dec 2026)
    ssrv, sport = serve(www, Stalls)
    stall_url = "http://127.0.0.1:%d/stalls" % wport     # (a name that resolves: the address check)
    known[stall_url] = {"title": "stalls", "duration": 4, "width": 480, "height": 270,
                        "url": "http://127.0.0.1:%d/clip.mkv" % sport}
    with open(os.path.join(work, "known.json"), "w") as f:
        json.dump(known, f)
    g = Gate(work, ["--allow-local"])
    try:
        t0 = time.time()
        s, _, b = g.get("/play?" + q(url=stall_url, fmt="tc16", w=320, h=200, fps=1250), timeout=90)
        took = time.time() - t0
        pk, whole = packets(b)
        vs = [p for p in pk if p[0] == "V"]
        check(s == 200 and 45 <= len(vs) <= 50 and pk[-1][0] == "E" and took < 35 and len(Stalls.asked) >= 2,
              "a server that stops sending: asked again (%s), played to its end, %d frames in %.0f s" %
              (", ".join(r or "whole" for r in Stalls.asked), len(vs), took))
    finally:
        g.stop()
        ssrv.shutdown()
    # 1.7's relay: an address refused (403) is looked up again and played on; a read cut short goes on
    # from the byte it reached; said in the Gateway's log
    rsrv, rport = serve(www, Refuses)
    ref_url = "http://127.0.0.1:%d/refuses" % wport
    known[ref_url] = {"title": "refuses", "duration": 4, "width": 480, "height": 270,
                      "urls": ["http://127.0.0.1:%d/old/clip.mkv" % rport, "http://127.0.0.1:%d/new/clip.mkv" % rport]}
    with open(os.path.join(work, "known.json"), "w") as f:
        json.dump(known, f)
    g = Gate(work, ["--allow-local"])
    try:
        s, _, b = g.get("/play?" + q(url=ref_url, fmt="tc16", w=320, h=200, fps=1250), timeout=90)
        pk, whole = packets(b)
        vs = [p for p in pk if p[0] == "V"]
        time.sleep(0.5)
        glog = open(os.path.join(work, "gate.log")).read()
        check(s == 200 and 45 <= len(vs) <= 50 and pk[-1][0] == "E" and pk[-1][2][:2] == b"\0\0",
              "a refused address: looked up again and played to its end (%d frames)" % len(vs))
        check("a fresh address after a 403" in glog and "read again from" in glog,
              "the relay's work in the log: %r" % [l for l in glog.splitlines() if "refuses" in l or "site:" in l][-1:])
        # (the same video asked again, as a seek does: yt-dlp's answer kept, no lookup)
        import hashlib
        seven = "http://127.0.0.1:%d/seven" % wport
        cnt = os.path.join(work, "lookups") + "." + hashlib.md5(seven.encode()).hexdigest()[:8]
        before = int(open(cnt).read()) if os.path.exists(cnt) else 0
        for at in (0, 2):
            s, _, b = g.get("/play?" + q(url=seven, fmt="tc16", w=320, h=200, fps=625, at="%d.000" % at), timeout=60)
        after = int(open(cnt).read()) if os.path.exists(cnt) else 0
        check(s == 200 and after - before == 1, "the same video twice: one lookup, kept (%d)" % (after - before))
    finally:
        g.stop()
        rsrv.shutdown()
    # 1.7: the primary sound track, and the list told the Atari (X-Video-Tracks)
    sys.path.insert(0, HERE)
    import videogate as vg
    yt = {"formats": [{"vcodec": "none", "acodec": "opus", "language": "de", "format_note": "German"},
                      {"vcodec": "none", "acodec": "opus", "language": "en", "format_note": "English original"},
                      {"vcodec": "avc1", "acodec": "none"}],
          "requested_formats": [{"vcodec": "avc1"}, {"vcodec": "none", "language": "en"}]}
    check(vg.tracks_of(yt) == ["en (original)", "de"], "yt-dlp's tracks, the one sent first: %r" % vg.tracks_of(yt))
    jf = {"_jf": ("x", "y"), "_tracks": ["English", "Hebrew"], "_atrack": 1}
    check(vg.tracks_of(jf) == ["Hebrew", "English"], "Jellyfin's tracks, its default first: %r" % vg.tracks_of(jf))
    check(vg.tracks_of({"formats": [{"vcodec": "none", "acodec": "aac", "language": "en"}]}) == [],
          "one track: nothing to tell")
    # the options videogate gives ffmpeg's inputs: only ones ffmpeg 4.3 has (Raspberry Pi OS bullseye's;
    # its http.c and avio.c at n4.3.6): one it doesn't know stops every video (9 Dec 2026)
    ff43 = {"headers", "skip_loop_filter", "flags2", "skip_frame", "ss", "i", "rw_timeout", "reconnect",
            "reconnect_at_eof", "reconnect_streamed", "reconnect_delay_max", "protocol_whitelist", "http_proxy",
            "hide_banner", "loglevel", "nostdin", "map", "sn", "dn", "threads", "vf", "f", "pix_fmt", "vn",
            "ac", "ar", "t", "v", "version"}
    import re
    used = set(re.findall(r'"-([a-z_0-9]+)"', open(os.path.join(HERE, "videogate.py")).read()))
    check(used <= ff43, "ffmpeg's options all ffmpeg 4.3's (%s)" % (", ".join(sorted(used - ff43)) or "none else"))
    # 1.8: the session's bytes to the Atari and its time told to the dashboard, one call at the end
    # (aeragate.tell_rate): videogate.py beside a stand-in aeragate that keeps the real one's calls and
    # writes each tell_rate down
    tdir = os.path.join(work, "tell")
    os.makedirs(tdir)
    shutil.copy(os.path.join(HERE, "videogate.py"), tdir)
    tells = os.path.join(work, "tells")
    with open(os.path.join(tdir, "aeragate.py"), "w") as f:
        f.write("import importlib.util\n"
                "_s = importlib.util.spec_from_file_location('_real', %r)\n"
                "_m = importlib.util.module_from_spec(_s)\n_s.loader.exec_module(_m)\n"
                "globals().update({k: v for k, v in vars(_m).items() if not k.startswith('__')})\n"
                "def tell_rate(client, way, nbytes, ms):\n"
                "    open(%r, 'a').write('%%s %%s %%d %%d\\n' %% (client, way, nbytes, ms))\n"
                % (os.path.join(HERE, "..", "gateway", "aeragate.py"), tells))
    g = Gate(work, ["--allow-local"], script=os.path.join(tdir, "videogate.py"))
    try:
        def told():
            for _ in range(50):
                if os.path.exists(tells):
                    return [l.split() for l in open(tells).read().splitlines()]
                time.sleep(0.1)
            return []
        s, _, b = g.get("/play?" + q(url=home, fmt="st4", w=160, h=96, fps=1250))
        t = told()
        check(s == 200 and len(t) == 1 and t[0][:2] == ["127.0.0.1", "out"] and int(t[0][2]) == len(b) and
              int(t[0][3]) > 0, "tell_rate: one call after a play over TCP, its bytes the stream's (%r, %d)" % (t, len(b)))
        os.remove(tells)
        a = UdpAtari(g.port, q(url=home, fmt="st4", w=160, h=96, fps=1250), drop=5)
        try:
            r = a.run()
        finally:
            a.close()
        t = told()
        check(r == "ended" and len(t) == 1 and t[0][1] == "out" and int(t[0][2]) > len(b),
              "tell_rate: one call after a play by UDP, its bytes the datagrams', resends too (%r against %d)" % (t, len(b)))
    finally:
        g.stop()
    # only the Atari named by --allow
    g = Gate(work, ["--allow", "192.168.1.77"])
    try:
        s, _, b = g.get("/version")
        check(s == 403, "--allow another address: this computer refused, 403")
    finally:
        g.stop()
    srv.shutdown()
    log = open(os.path.join(work, "gate.log")).read()
    check("clip.mkv" not in log and "/watch" not in log, "the log names hosts, never a path")
    check(JF_KEY not in log and JF_EP not in log and "Café" not in log, "the log: no Jellyfin token, item or title")
    shutil.rmtree(work, ignore_errors=True)
    print("videogate: %s" % ("all passed" if not failed else "%d FAILED" % failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
