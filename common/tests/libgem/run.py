#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""The media library's window (ui/libwin.c and ui/libgem.c) and common's
Jellyfin adapter (src/libjf.c) on the Atari: MLTEST.PRG (make prg) against
a stand-in Jellyfin server of this folder's on 127.0.0.1, through FAKESTNG.
No program of the family runs here.

    run.py WORK [CASE...] [MACHINE...]   (all the cases on Falcon-4:256 and STE:mono unless given)

Cases:
  music   the sign-in (a POST of the user and password: the key it gives
          is the one the rows are asked with, and the password is in no
          request after it); the artists' row with its picture (red and
          blue, fetched after the rows, made in the screen's colours);
          Down and Return open the artist (its albums), Down and Return
          the album (its songs), Down and Return play its first song: the
          app's list given jellyfin:<id> lines, the app's sound fed while
          the requests waited
  video   C:\\VIDEO, a video library's tabs in an app that plays one item
          at a time (EVideo's): the Shows tab's series with its picture;
          Return opens it (its seasons, asked by ParentId), Return opens
          the season (its episodes), Return hands the episode over alone
  badpw   a wrong password: the server answers 401, the sign-in says so,
          and no row is asked for (the window has no key to ask with)
"""
import io
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import machines  # noqa: E402

UID = "0a1b2c3d4e5f60718293a4b5c6d7e8f9"
KEY = "f00dfeedf00dfeedf00dfeedf00dfeed"
ARTIST = "aa00000000000000000000000000000a"
ALBUM = "bb00000000000000000000000000000b"
SONGS = ["cc000000000000000000000000000001", "cc000000000000000000000000000002"]
SERIES = "dd00000000000000000000000000000d"
SEASON = "ee00000000000000000000000000000e"
EPISODES = ["ff000000000000000000000000000001", "ff000000000000000000000000000002"]
PASSWORD = "not-the-real-one"
CASES = ["music", "video", "badpw"]


def picture():
    im = Image.new("RGB", (64, 64), (220, 20, 20))
    im.paste((20, 20, 220), (32, 0, 64, 64))
    b = io.BytesIO()
    im.save(b, "JPEG", quality=90)
    return b.getvalue()


class StandIn(ThreadingHTTPServer):
    """Jellyfin's answers as libjf.c asks for them; every request kept"""

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.asked = []
        self.jpeg = picture()
        self.port = self.server_address[1]
        threading.Thread(target=self.serve_forever, daemon=True).start()


def items(*it):
    return {"Items": list(it), "TotalRecordCount": len(it), "StartIndex": 0}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, code, body, ctype="application/json"):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def authed(self):
        return 'Token="%s"' % KEY in (self.headers.get("Authorization") or "")

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n).decode(errors="replace")
        self.server.asked.append(("POST", self.path, self.headers.get("Authorization") or "", body))
        if self.path == "/Users/AuthenticateByName":
            try:
                j = json.loads(body)
            except ValueError:
                j = {}
            if j.get("Username") == "listener" and j.get("Pw") == PASSWORD:
                self.send(200, {"AccessToken": KEY, "User": {"Id": UID, "Name": "listener"}})
            else:
                self.send(401, b"", "text/plain")
            return
        self.send(204 if self.authed() else 401, b"", "text/plain")

    def do_GET(self):
        self.server.asked.append(("GET", self.path, self.headers.get("Authorization") or "", ""))
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if not self.authed() and "/Images/" not in u.path:
            self.send(401, b"", "text/plain")
            return
        if u.path.endswith("/Images/Primary"):
            self.send(200, self.server.jpeg, "image/jpeg")
            return
        types = q.get("IncludeItemTypes", "")
        tag = {"Primary": "t1"}
        if u.path == "/Artists/AlbumArtists":
            self.send(200, items({"Id": ARTIST, "Name": "Test Card", "Type": "MusicArtist", "ImageTags": tag}))
        elif types == "MusicAlbum" and q.get("AlbumArtistIds") == ARTIST:
            self.send(200, items({"Id": ALBUM, "Name": "Tones", "Type": "MusicAlbum", "AlbumArtist": "Test Card",
                                  "ProductionYear": 2026, "ChildCount": 2, "ImageTags": tag}))
        elif types == "Audio" and q.get("ParentId") == ALBUM:
            self.send(200, items(*[{"Id": s, "Name": "Song %d" % (k + 1), "Type": "Audio", "AlbumArtist": "Test Card",
                                    "Album": "Tones", "AlbumId": ALBUM, "AlbumPrimaryImageTag": "t1",
                                    "IndexNumber": k + 1, "RunTimeTicks": 70000000} for k, s in enumerate(SONGS)]))
        elif types == "Series":
            self.send(200, items({"Id": SERIES, "Name": "Test Pattern", "Type": "Series", "ProductionYear": 2026,
                                  "ChildCount": 1, "ImageTags": tag}))
        elif types == "Season" and q.get("ParentId") == SERIES:
            self.send(200, items({"Id": SEASON, "Name": "Season 1", "Type": "Season", "IndexNumber": 1,
                                  "SeriesId": SERIES, "SeriesName": "Test Pattern", "ChildCount": 2,
                                  "UserData": {"UnplayedItemCount": 1}}))
        elif types == "Episode" and q.get("ParentId") == SEASON:
            self.send(200, items(*[{"Id": e, "Name": "Bars and Tone %d" % (k + 1), "Type": "Episode",
                                    "SeriesName": "Test Pattern", "SeasonName": "Season 1", "SeriesId": SERIES,
                                    "SeriesPrimaryImageTag": "t1", "IndexNumber": k + 1, "ParentIndexNumber": 1,
                                    "RunTimeTicks": 6000000000,
                                    "UserData": {"PlaybackPositionTicks": 1200000000 if k == 0 else 0,
                                                 "Played": False}} for k, e in enumerate(EPISODES)]))
        else:
            self.send(200, items())


def cmd(fifo, *a):
    with open(fifo, "w") as f:
        f.write(" ".join(a) + "\n")
    time.sleep(0.3)


def wait_line(log, pred, secs):
    end = time.time() + secs
    while time.time() < end:
        try:
            for l in open(log, errors="replace"):
                if pred(l):
                    return l
        except FileNotFoundError:
            pass
        time.sleep(0.5)
    return None


def colours(shot, box):
    """the red and the blue pixels in box (x, y, w, h) of the screenshot"""
    im = Image.open(shot).convert("RGB")
    x, y, w, h = box
    red = blue = 0
    b = im.crop((x, y, x + w, y + h)).tobytes()
    for i in range(0, len(b), 3):
        r, g, bl = b[i], b[i + 1], b[i + 2]
        if r > 150 and g < 90 and bl < 90:
            red += 1
        elif bl > 150 and r < 90 and g < 90:
            blue += 1
    return red, blue


def run(work, case, spec):
    w = os.path.join(work, spec.replace(":", "-") + "-" + case)
    shutil.rmtree(w, ignore_errors=True)
    hd = os.path.join(w, "hd")
    os.makedirs(hd)
    shutil.copy(os.path.join(HERE, "build", "atari", "MLTEST.PRG"), hd)
    srv = StandIn()
    with open(os.path.join(hd, "ACCOUNT.TXT"), "w", newline="") as f:
        f.write("http://127.0.0.1:%d\r\nlistener\r\n%s\r\n" % (srv.port, PASSWORD + ("x" if case == "badpw" else "")))
    if case == "video":
        open(os.path.join(hd, "VIDEO"), "w").close()
    m = machines.Machine(spec, hd)
    net = m.network(40000)
    fifo, log, shots = os.path.join(w, "cmd.fifo"), os.path.join(w, "hatari.log"), os.path.join(w, "shots")
    os.makedirs(shots)
    disp = ":%d" % (60 + os.getpid() % 30)
    x = machines.xvfb(disp)
    env = m.env(dict(os.environ, DISPLAY=disp, SDL_VIDEODRIVER="x11"))
    args = ["hatari"] + m.args() + net + ["--fast-boot", "yes", "--natfeats", "yes", "--cmd-fifo", fifo,
                                          "--screenshot-dir", shots, "--log-level", "warn", "--statusbar", "no",
                                          "--borders", "no", "--zoom", "1", "--sound", "off", "--auto",
                                          "C:\\MLTEST.PRG"]
    p = subprocess.Popen(args, env=env, stdout=open(log, "w"), stderr=subprocess.STDOUT)
    notes = []
    ok = True

    def expect(cond, what):
        nonlocal ok
        notes.append(("ok: " if cond else "NOT: ") + what)
        ok = ok and bool(cond)

    def asked(pred, secs=40):
        end = time.time() + secs
        while time.time() < end:
            if any(pred(a) for a in srv.asked):
                return True
            time.sleep(0.5)
        return False

    def key(code, then=None, secs=40):
        cmd(fifo, "hatari-event", "keypress", code)
        return asked(then, secs) if then else True

    try:
        signed = wait_line(log, lambda l: l.startswith("MLTEST signed in") or l.startswith("MLTEST signin:"),
                           240 if spec.startswith("ST") else 120)
        if case == "badpw":
            expect(signed and signed.startswith("MLTEST signin:"), "a wrong password: %s" % (signed or "nothing").strip())
            time.sleep(8)
            expect(not any(a[1].startswith("/Artists") or a[1].startswith("/Items") for a in srv.asked),
                   "no row asked for without a key")
            return ok, m.describe(), notes
        expect(signed and signed.split()[-1] == UID, "signed in: %s" % (signed or "nothing").strip())
        post = [a for a in srv.asked if a[0] == "POST"]
        expect(post and '"Username":"listener"' in post[0][3] and "Token=" not in post[0][2],
               "the sign-in's POST: the user and password, no key yet")
        win = wait_line(log, lambda l: l.startswith("MLTEST library window"), 30)
        expect(win, "the window opened: %s" % (win or "no").strip())
        first = "/Artists/AlbumArtists" if case == "music" else "IncludeItemTypes=Series"
        expect(asked(lambda a: first in a[1] and 'Token="%s"' % KEY in a[2]), "its rows asked with the key")
        pic = "/Items/%s/Images/Primary" % (ARTIST if case == "music" else SERIES)
        expect(asked(lambda a: a[1].startswith(pic), 60), "the row's picture asked for after the rows")
        time.sleep(6 if spec.startswith("ST") else 4)
        cmd(fifo, "hatari-shortcut", "screenshot")
        time.sleep(2)
        got = sorted(os.listdir(shots))
        if win and got:
            wx, wy, ww, wh = (int(v) for v in win.split()[3:7])
            red, blue = colours(os.path.join(shots, got[-1]), (wx, wy, ww, wh))
            mono = spec.endswith(":mono")
            expect(mono or (red > 100 and blue > 100), "the picture in the screen's colours: %d red, %d blue%s" % (
                red, blue, " (mono: dithered, not checked by colour)" if mono else ""))
        if case == "music":
            expect(key("0x50") and key("0x1c", lambda a: "AlbumArtistIds=" + ARTIST in a[1]), "Return: the artist's albums")
            time.sleep(3)
            expect(key("0x50") and key("0x1c", lambda a: "ParentId=" + ALBUM in a[1]), "Return: the album's songs")
            time.sleep(3)
            key("0x50")
            key("0x1c")
        else:
            expect(key("0x50") and key("0x1c", lambda a: "ParentId=" + SERIES in a[1]), "Return: the series' seasons")
            time.sleep(3)
            expect(key("0x50") and key("0x1c", lambda a: "ParentId=" + SEASON in a[1]), "Return: the season's episodes")
            time.sleep(3)
            cmd(fifo, "hatari-shortcut", "screenshot")
            key("0x50")
            key("0x1c")
        played = wait_line(log, lambda l: l.startswith("MLTEST play"), 30)
        want = SONGS[0] if case == "music" else EPISODES[0]
        expect(played and ("jellyfin:" + want) in played and (case == "music" or " 1 replace " in played),
               "handed to the app: %s" % (played or "nothing").strip())
        fed = re.search(r"fed (\d+)", played or "")
        expect(fed and int(fed.group(1)) > 0, "the app's sound fed while the requests waited")
        expect(not any(PASSWORD in a[3] or PASSWORD in a[1] for a in srv.asked[1:]),
               "the password in no request after the sign-in")
        expect(all('Token="%s"' % KEY in a[2] for a in srv.asked[1:] if "/Images/" not in a[1]),
               "every request after it with the key")
    finally:
        p.kill()
        p.wait()
        m.stop()
        if x:
            x.kill()
        srv.shutdown()
    return ok, m.describe(), notes


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    work = os.path.abspath(sys.argv[1])
    cases = [a for a in sys.argv[2:] if a in CASES] or CASES
    specs = [a for a in sys.argv[2:] if a not in CASES] or ["Falcon-4:256", "STE:mono"]
    failed = 0
    for spec in specs:
        for case in cases:
            ok, desc, notes = run(work, case, spec)
            print("%s %s, %s" % ("ok  " if ok else "FAIL", desc, case), flush=True)
            for n in notes:
                print("       " + n, flush=True)
            failed += not ok
    print("the library window on the Atari: %s" % ("all passed" if not failed else "%d FAILED" % failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
