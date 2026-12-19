#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""videogate - video for EVideo through the Gateway (port 8780).

EVideo (any Atari) asks this service for a video by its address (YouTube
or any site yt-dlp knows, or a plain MP4 link) and gets the picture made
ready for its screen: decoded and scaled by ffmpeg, reduced to the
screen's own format and sent as the 16-pixel groups that changed (aeravid,
beside this file). The Atari only copies. The protocol is EVideo's
(github.com/whomper/EVideo, docs/DESIGN.md section 3):

    GET /version  ->  "videogate 1.0, ffmpeg 6.1, yt-dlp 2026.11.30"

    GET /info?url=URL
        text/plain, UTF-8, one "key<TAB>value" a line: title, channel,
        duration (s, 0 unknown), width, height, fps, live (0 or 1)

    GET /info?jf=ITEM&key=TOKEN
        a video in Jellyfin beside the Gateway (decided 6 Dec 2026, AERA-Atari
        standards/LIBRARY.md): ITEM its item id (32 hex digits, or the
        GUID with its dashes), TOKEN the Jellyfin user's token EVideo
        signed in for (16-128 letters and digits). The same lines, and
        series, season, episode (0 none) and resume (where the user
        stopped, s; 0 from the start)

    GET /play?url=URL&fmt=F&w=W&h=H&fps=R&snd=none&at=S&kbs=K&par=P
    GET /play?jf=ITEM&key=TOKEN&fmt=F&...       (the same parameters)
        fmt   mono, st2, st4, f6, f8, tc16, c8: the screen's format
        w, h  the most the picture may take, in the screen's pixels
              (w 16-640, a multiple of 16; h 8-480); the picture keeps
              the video's shape inside it, its width a multiple of 16
        fps   frames a second x 100, 200-2500 (1250: 12.5)
        snd   none, or the sound as the Atari's DMA plays it: s8m (signed
              8-bit mono), s8s (signed 8-bit stereo), s16s (16-bit
              big-endian stereo), u8m (unsigned 8-bit mono), or m8m and
              m8s (G.711 u-law, mono and stereo: a byte a sample with
              16-bit's range, which the Atari expands), or p12m and p12s
              (12-bit, mono and stereo: two samples in three bytes, the
              first's 12 bits then the second's, big-endian); an older
              service refuses these with 400; with @RATE (Hz,
              6000-50066): s8m@12517
        at    where to start, in seconds (0; to the thousandth: 12.345)
        kbs   the most KB a second the Atari wants (8-4000; 0 no limit)
        ahead the seconds sent ahead of the picture's time, after the
              first (1-120; 2): an Atari keeping the video in memory asks
              more, against a network's pauses
        par   the screen's pixel, its width over its height x 100 (100;
              ST medium 50)
        col   screen (the default), grey, or bw (black and white)
        tenc  latin1 (the default) or utf8: the title's encoding; utf8 marks
              the head (its flags' bit 0) and keeps every script (Hebrew)
        vq    1: the codebook's frames (Q) for st4, f6, f8 and tc16, the
              others' V as ever (decided 12 Dec 2026, docs/FRAMESTUDY.md);
              an older service ignores it and sends V
        (1.7) The answer's X-Video-Tracks header, where the video has more
              than one sound track: their names, "; " between them, the one
              sent first (Jellyfin's default, else the site's original
              language). A web source is read through the service's relay,
              8 MB ahead of ffmpeg; a refused address (403, 410) is looked
              up again, up to 3 times; yt-dlp's answer is kept 20 minutes.
              ffmpeg stopping mid-video ends the stream with E and status 1.
        udp   (1.5; docs/UDP.md) the Atari's UDP port: the stream goes as
              datagrams from this service's port (UDP) to that port at the
              address the request came from; the answer's header
              X-Video-UDP gives the session's token (8 hex digits). Each
              datagram: u32 token, u32 offset (the first byte's place in
              the stream), u16 where the first packet starting in it
              starts (0xFFFF none), u16 length, then that much of the
              stream (at most 1456 bytes). The TCP connection stays for
              the session; the Atari writes lines on it:
                R off got lost free   all is here below off; datagrams in
                                      the last report's time; its ring's
                                      free bytes (every second: none for
                                      5 s ends the session)
                N off len             those bytes again
                F                     a whole picture next (a frame lost
                                      too late)
                P / G                 pause / go on
                T off                 no more UDP: the rest over this TCP
                                      connection, from off
              The Pi paces it (2 datagrams, then a pause; over each 40
              datagrams the rate up a fifth with one lost at most, halved
              past a tenth lost; 4 KB/s the
              least; the last sent again when the Atari's place stands
              1.2 s), never more ahead
              of off than the ring's free bytes. An older service ignores
              udp and sends over TCP
        pal   st2 and st4 only: the screen's own colours, 4 or 16 x RRGGBB
              in hex, for a picture dithered to them (the Atari keeps its
              palette); without it the Gateway chooses the video's own
      -> 200, Content-Type: application/x-aera-video, then packets: each
         u8 type, u8 flags, u16 0, u32 length (always even), the body:
           H  u16 version 1, u16 format (1 mono, 2 st2, 4 st4, 6 f6,
              8 f8, 16 tc16, 108 c8), u16 w, u16 h, u16 fps x 100,
              u16 sound (0 none, 1 s8m, 2 s8s, 4 s16s, 8 u8m, 16 m8m,
              32 m8s, 64 p12m, 128 p12s), u32 its
              rate (Hz; 0 none), u32 duration ms (0 unknown or
              live), u16 title's length, the title (Latin-1, ? for what
              it lacks; with tenc=utf8 UTF-8, the flags' bit 0 set), a 0
              to make it even
           W  u16 per mille or 0xFFFF, a short text: working
           P  u16 first pen, u16 count, count x R, G, B
           V  u32 time in ms from `at`, u16 runs, the runs (flag 1: the
              whole picture)
           Q  (vq=1) as V, but each run's groups a u16 each: under 0x8000
              the book's group of that number; 0x8000 | N the group's
              bytes follow, shown and put in the book as N (a book of
              4096). Flag 1 the whole picture, flag 2 the book cleared
              first: the first frame's and each 5 s of the video's, where
              the Atari keeps its pictures for a jump
           A  u32 time in ms from `at`, the sound's frames as asked, an
              even number of bytes: each one follows the one before it,
              with no gap, from `at` (silence where the video has none),
              in time order with the frames (each frame's sound, as far
              as ffmpeg has made it, before the frame; the Atari reads
              the sound ahead on its own)
           E  u16 0 ended or 1 failed, a line of text; then it closes
    Errors before the stream: a status and one line "videogate: why"
    (400 a parameter, 403 not from the home network or an address on
    it, 404 no such page or video, 502 the site or yt-dlp failed, 503
    too many at once). Jellyfin's: 403 "Jellyfin refused the key", 404
    "no such video in Jellyfin", 415 "not a video" (a song, a folder),
    502 "Jellyfin isn't answering on the Gateway.".

Pacing (DESIGN.md 3.4): the first two seconds (ahead) as fast as the
link takes them, then in real time. aeravid codes each frame against what
it sent, so a frame the Atari's link can't take in its time is left out
and the next carries the change. Over kbs, the threshold goes up, then the
frame rate halves. An Atari that stops reading (paused, its memory full)
stops the clock: a send held a second or more is time the video waited,
not frames to leave out; so does a source that stands still (ffmpeg's
frame a second or more after the last), and a read of it that gets
nothing for STALL_S is asked again from the byte it reached (ffmpeg's
reconnect). After 10 minutes the connection is closed.

The rules are aeragate's: the home network only, or --allow; nothing on
the home network reached without --allow-local: yt-dlp and ffmpeg go out
only through videogate's own proxy on the loopback (CheckedProxy), which
checks every host they connect to, a redirect's included, and connects
only to the address it checked; ffmpeg reads only http(s) and HLS. The log says who
watched which host, how long and how much, never the address's path or
the title. --jobs videos at once (2); ffmpeg and aeravid at a low
priority, ffmpeg with --memory-mb.

Jellyfin is reached on the Gateway's own loopback only (127.0.0.1, port
--jellyfin-port, 8096): the Atari names the item and gives the token,
never a host. The token goes from videogate to Jellyfin in the
MediaBrowser header, never in an address: ffmpeg is given a one-off
address on videogate's proxy (http://jellyfin.invalid/LEASE/...), which
puts the header on, and the lease ends with the video. Neither the token
nor the item is logged.

Standard Python 3 only; yt-dlp, ffmpeg and aeravid (built from
aeravid.c) beside it.
"""

import argparse
import json
import os
import re
import resource
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import secrets
import select
import urllib.error
import urllib.request
from urllib.parse import parse_qsl, urlencode, urlsplit, urlunsplit

HERE = os.path.dirname(os.path.abspath(__file__))
for d in (HERE, os.path.join(HERE, "..", "gateway")):
    if os.path.exists(os.path.join(d, "aeragate.py")):
        sys.path.insert(0, d)
        break
import aeragate  # noqa: E402

# (its version, the Server header's: the Atari's log names it. 1.1: f8's palette its own
# 239 in registers 16-254, 10 Dec 2026; 1.2: the version raised with each change of the
# stream or its picture, 12 Dec 2026; 1.3: vq=1, the codebook's Q frames; 1.4: aeravid
# finds a book's group only among those put on rows of its dither phase, and nearer,
# 12 Dec 2026: no vertical lines)
# 1.5: udp=, the stream as datagrams (docs/UDP.md); 1.6: UDP's rate halved past a tenth lost (as it is from 2%),
# 4 KB/s the least, the tail sent again, an ask a burst at a time
# 1.8: the session's bytes to the Atari and its time to the dashboard (aeragate.tell_rate), 16 Dec 2026
# 1.9: UDP in bursts of two, its rate rising with up to one in forty lost; --band: a band of the picture
# sent exactly each frame (19 Dec 2026)
VERSION = "1.9"
URL_MAX = 2048
FORMATS = {"mono": 1, "st2": 2, "st4": 4, "f6": 6, "f8": 8, "tc16": 16, "c8": 108}
PAL_SIZE = {"st2": 4, "st4": 16, "f6": 64, "f8": 256, "c8": 64}
VQ_FORMATS = ("st4", "f6", "f8", "tc16")   # the codebook's (vq=1)
VQ_CLEAR_S = 5                      # the book cleared each so many seconds of the video
BASE_THRESH = {"mono": 0}           # the rest 8: videnc.py's defaults
LEAD = 2.0                          # seconds sent ahead: the preroll
LATE = 0.25                         # a frame later than this behind real time is left out
HELD = 1.0                          # a send held this long: the Atari stopped reading (the clock waits)
SNDBUF = 32 * 1024                  # the Atari's connection's send buffer (1.7: the kernel's own, megabytes on a
                                    # slow link, held tens of seconds: the Gateway thought the Atari kept up)
# the steps down a stream takes where the link can't carry it (1.7): the threshold over the format's own, and
# the share of the frames kept, evenly; a step down where the time ahead of the picture runs out, up where
# the Gateway has waited at its most ahead for a while
STEPS = [(0, 1.0), (4, 1.0), (8, 1.0), (12, 0.8), (16, 0.8), (20, 2 / 3), (24, 0.5), (24, 0.4), (24, 1 / 3),
         (24, 0.25)]
STEP_DOWN_LEAD = 1.5                # seconds ahead of the picture, falling, under which it steps down
STEP_EVERY = 2.0                    # seconds between steps down
STEP_UP_AFTER = 8.0                 # seconds at its most ahead before a step up
FIT_LOW, FIT_EMPTY, FIT_HIGH = 3.0, 1.0, 6.0   # the Atari's video ready (K): falling under, a step down;
                                    # under, a step down; over, room for a step up
# snd's forms: the head's number, ffmpeg's format, channels, the bytes a frame, silence's byte
SOUNDS = {"s8m": (1, "s8", 1, 1, 0), "s8s": (2, "s8", 2, 2, 0), "s16s": (4, "s16be", 2, 4, 0),
          # G.711 u-law (FFmpeg's mulaw), a byte a sample: 16-bit stereo's range at a quarter of its bytes
          # mono, the Atari expanding it into its 16-bit ring (silence is 0xFF)
          "m8m": (16, "mulaw", 1, 1, 0xFF), "m8s": (32, "mulaw", 2, 2, 0xFF),
          # 12-bit (decided 9 Dec 2026: the Falcon's default, mono): ffmpeg's 16-bit packed two samples
          # to three bytes (pack12), the Atari unpacking it into its 16-bit ring; 16 dB under 8-bit's hiss
          # at half again its bytes
          "p12m": (64, "s16be", 1, 2, 0), "p12s": (128, "s16be", 2, 4, 0),
          "u8m": (8, "u8", 1, 1, 0x80)}
PACK12 = ("p12m", "p12s")
# UDP (udp=, docs/UDP.md)
UDP_HEAD = struct.Struct(">LLHH")   # token, offset, start, length
UDP_DATA = 1456                     # stream bytes a datagram: 1468 with the head, one Ethernet frame
UDP_KEEP = 2 << 20                  # sent bytes kept for the Atari's asks
UDP_START = 64 * 1024               # bytes a second at the start (or the request's kbs)
# (1.6: 4, not 16: a slow link's Atari flooded, its asks lost; 1.7: 800, not 290, the losses' halving the
# guard: STinG took 400 KB/s on the bench, and 290 was a ceiling whatever the link took)
UDP_MIN, UDP_MAX = 4 * 1024, 800 * 1024
UDP_BURST = 2                       # datagrams back to back, then a pause (the card's ring: four frames; 1.9: two,
                                    # not three: a burst and the next one's start came to four on a real Falcon's)
BAND = 16                           # (1.9) aeravid --band: a sixteenth of the rows exact each frame, round and round
UDP_CLIMB_LOSS = 40                 # (1.9) a round with up to one datagram in this many lost still lets the rate rise
UDP_QUIET = 5.0                     # seconds with no report: the session ends
UDP_FREE = 96 * 1024                # the Atari's ring's free bytes until its first report


class Fit:
    """what the Atari says of the video it has ready (1.7): "K ready_ms kbs" each second on the
    TCP connection, the stream's or the UDP session's; the steps down and up go by it, where it
    comes (the Gateway's own sends can't tell: the kernel's buffers, the Pi's and a stand-in's,
    held seconds of the stream and hid an Atari that had fallen behind)"""

    def __init__(self):
        self.lock = threading.Lock()
        self.hist = []                  # (time, ready seconds, kbs)

    def said(self, w):
        try:
            ready, kbs = int(w[1]) / 1000.0, int(w[2]) if len(w) > 2 else 0
        except (ValueError, IndexError):
            return
        with self.lock:
            self.hist.append((time.time(), ready, kbs))
            del self.hist[:-12]

    def now(self):
        """(ready seconds, falling, kbs) if the Atari spoke in the last 3 s, else None"""
        with self.lock:
            if not self.hist or time.time() - self.hist[-1][0] > 3:
                return None
            t, ready, kbs = self.hist[-1]
            old = [h for h in self.hist if t - h[0] >= 1.8]
            falling = bool(old) and ready < old[-1][1] - 0.2
            return ready, falling, kbs

    def read(self, conn, stop):
        """the Atari's lines over TCP (no UDP session to read them)"""
        part = b""
        while not stop.is_set():
            try:
                r, _, _ = select.select([conn], [], [], 0.5)
                if not r:
                    continue
                c = conn.recv(512)
            except (OSError, ValueError):
                return
            if not c:
                return
            part += c
            while b"\n" in part:
                line, part = part.split(b"\n", 1)
                w = line.decode("ascii", "replace").split()
                if w[:1] == ["K"]:
                    self.said(w)
            if len(part) > 200:
                part = b""


class UdpSink:
    """the stream as datagrams to one Atari (docs/UDP.md): written as TCP's would be, a
    packet a write; paced by a thread of its own; the Atari's lines on the TCP connection
    read by another (ask, resend, refresh, pause, fallback)"""

    def __init__(self, sock, addr, token, rate, conn, wfile, stop):
        self.sock, self.addr, self.token = sock, addr, token
        self.conn, self.wfile, self.stop = conn, wfile, stop
        self.cv = threading.Condition()
        self.buf = bytearray()          # the stream from base on
        self.base = 0
        self.end = 0                    # bytes written
        self.sent = 0                   # bytes sent once
        self.wire = 0                   # bytes put on the network, by UDP (resends too) and over TCP after a fallback
        self.acked = 0                  # the Atari has all below this
        self.free = UDP_FREE
        self.rate = float(rate)
        self.starts = []                # packets' starts, from base on
        self.resends = []
        self.asked = {}                 # (off, len): when last sent again
        self.paused = False
        self.tcp_from = None            # the fallback: the rest over TCP from here
        self.refresh = False            # a whole picture asked for
        self.last_report = time.time()
        self.ack_at = self.tail_at = time.time()
        self.w_got = self.w_lost = 0
        self.cut_at = 0                 # (the offset sent when the rate was last cut)
        self.climb = 2.0                # (1.7: doubled until the first cut, then a fifth: 64 to 400 in 3 rounds)
        self.sec_at, self.sec_sent, self.most = time.time(), 0, 0   # (the most sent in a second, for the log)
        self.datagrams = self.again = self.lost_said = 0
        self.ended = False
        self.fit = None                 # the Atari's K lines go here (1.7: Fit)
        self.also = None                # the request's stop: another video asked for (1.7)
        threading.Thread(target=self.pace, daemon=True).start()
        threading.Thread(target=self.listen, daemon=True).start()

    def write(self, b):
        """one packet; held while the Atari's ring has no room for it (or paused), as a full
        TCP socket holds; over TCP once the Atari fell back"""
        with self.cv:
            while (not self.stop.is_set() and not (self.also and self.also.is_set()) and self.tcp_from is None and
                   (self.end - self.acked + len(b) > max(self.free, UDP_DATA * 4) or self.paused)):
                if time.time() - self.last_report > UDP_QUIET:
                    self.stop.set()
                    break
                self.cv.wait(0.1)
            if self.also and self.also.is_set():
                raise OSError("another video asked for")
            if self.stop.is_set() and self.tcp_from is None:
                raise OSError("the Atari stopped reporting")
            self.starts.append(self.end)
            self.buf += b
            self.end += len(b)
            if self.tcp_from is not None:
                self.to_tcp()
            self.cv.notify_all()

    def to_tcp(self):
        """(the lock held) what the Atari hasn't, from tcp_from, over TCP"""
        if self.tcp_from < self.end:
            self.wfile.write(bytes(self.buf[self.tcp_from - self.base:]))
            self.wfile.flush()
            self.wire += self.end - self.tcp_from
            self.tcp_from = self.end
        self.trim(self.end)

    def trim(self, upto):
        cut = min(upto, self.end - UDP_KEEP) if upto < self.end else upto
        cut = max(cut, self.base)
        if self.tcp_from is None:
            cut = min(cut, self.acked, self.sent)
        if cut - self.base > 65536 or (self.tcp_from is not None and cut > self.base):
            del self.buf[:cut - self.base]
            self.base = cut
            self.starts = [x for x in self.starts if x >= cut]

    def datagram(self, off, n):
        """(the lock held) the datagram of n bytes from off"""
        start = next((x - off for x in self.starts if off <= x < off + n), 0xFFFF)
        return UDP_HEAD.pack(self.token, off & 0xFFFFFFFF, start, n) + bytes(self.buf[off - self.base:off - self.base + n])

    def pace(self):
        while not self.stop.is_set() and self.tcp_from is None:
            out = []
            with self.cv:
                while not self.stop.is_set() and self.tcp_from is None and not (
                        self.resends or (not self.paused and self.sent < self.end)):
                    self.cv.wait(0.1)
                    # (all sent, the Atari's place standing past two reports: its last datagrams lost, with nothing after
                    # them to show it a gap: they go again, a burst at a time, 1.6)
                    now = time.time()
                    if (not self.paused and self.acked < self.sent and now - self.ack_at > 1.2 and
                            now - self.tail_at > 1.2):
                        self.tail_at = now
                        self.resends.append((self.acked, min(self.sent - self.acked, UDP_BURST * UDP_DATA)))
                    if time.time() - self.last_report > UDP_QUIET:
                        self.stop.set()         # (no report for 5 s: the Atari has gone)
                if time.time() - self.last_report > UDP_QUIET:
                    self.stop.set()
                if self.stop.is_set() or self.tcp_from is not None:
                    break
                while len(out) < UDP_BURST and self.resends:
                    # (a burst at a time, what the Atari has meanwhile left out: a gap's whole asked
                    # at once, stale asks queued behind it, starved a slow link's new ones, 1.6)
                    off, n = self.resends.pop(0)
                    lo = max(off, self.base, self.acked)
                    n, off = min(off + n, self.sent) - lo, lo
                    while n > 0 and len(out) < UDP_BURST:
                        k = min(n, UDP_DATA)
                        out.append(self.datagram(off, k))
                        off += k
                        n -= k
                        self.again += 1
                    if n > 0:
                        self.resends.insert(0, (off, n))
                while len(out) < UDP_BURST and not self.paused and self.sent < self.end:
                    k = min(UDP_DATA, self.end - self.sent)
                    out.append(self.datagram(self.sent, k))
                    self.sent += k
                self.datagrams += len(out)
                rate = self.rate
            for d in out:
                try:
                    self.sock.sendto(d, self.addr)
                    self.wire += len(d)
                except OSError:
                    pass
            now = time.time()
            self.sec_sent += sum(len(d) for d in out)
            if now - self.sec_at >= 1.0:
                self.most = max(self.most, int(self.sec_sent / (now - self.sec_at)))
                self.sec_at, self.sec_sent = now, 0
            time.sleep(sum(len(d) for d in out) / rate)

    def lines(self):
        """the Atari's lines on the TCP connection, read from the socket itself, a fifth of a second
        at a time (the handler's buffered reader, read here, held its close until a line came: a
        session whose Atari had gone stayed open), None once it has closed or the session ended"""
        part = b""
        while not self.stop.is_set():
            try:
                r, _, _ = select.select([self.conn], [], [], 0.2)
                if not r:
                    continue
                c = self.conn.recv(4096)
            except (OSError, ValueError):
                c = b""
            if not c:
                yield None
                return
            part += c
            while b"\n" in part:
                line, part = part.split(b"\n", 1)
                yield line
            if len(part) > 200:
                part = b""

    def listen(self):
        """the Atari's lines on the TCP connection"""
        for line in self.lines():
            if line is None:
                if self.ended:
                    return
                self.stop.set()         # (the Atari closed the connection)
                with self.cv:
                    self.cv.notify_all()
                return
            w = line.decode("ascii", "replace").split()
            if w[:1] == ["K"] and self.fit:
                self.fit.said(w)
                continue
            with self.cv:
                self.last_report = time.time()
                try:
                    if w[:1] == ["R"] and len(w) >= 5:
                        off, got, lost, free = (int(x) for x in w[1:5])
                        self.acked = max(self.acked, min(off, self.sent))
                        self.free = max(0, free)
                        # (judged over 40 datagrams or more: a report's few at a low rate, one lost
                        # among three, halved the rate down to its least, 1.6)
                        # (cut once a round trip: the losses reported until the Atari has what was
                        # sent at the cut are the old rate's; a stand-in's start lost at 64 KB/s for
                        # 2 s, and each report on its way halved it again, down to 8, 1.6)
                        if self.acked < self.cut_at:
                            got = lost = 0
                        self.w_got += got
                        self.w_lost += lost
                        if self.w_got + self.w_lost >= 40:
                            if self.w_lost * 10 > self.w_got + self.w_lost:    # past a tenth: halved
                                self.rate = max(UDP_MIN, self.rate * 0.5)
                                self.cut_at = self.sent
                                self.climb = 1.2
                            elif self.w_lost * UDP_CLIMB_LOSS <= self.w_got + self.w_lost:
                                # (1.9: up to a fortieth lost, the rate rises: a real Falcon's card lost one in
                                # thirty or so whatever the rate, and a round with none never came)
                                self.rate = min(UDP_MAX, self.rate * self.climb)
                            self.w_got = self.w_lost = 0
                        # (2% to a tenth: as it is; 1.5 took a quarter off past 2%, and a network that
                        # loses a datagram in fifteen whatever the rate fell to the least, 1.6)
                        if off > self.acked:
                            self.ack_at = time.time()
                        self.lost_said += lost
                        self.trim(self.acked)
                    elif w[:1] == ["N"] and len(w) >= 3:
                        off, n = int(w[1]), min(int(w[2]), 65536)
                        now = time.time()
                        self.resends = [(o, k) for o, k in self.resends if o + k > self.acked]
                        if (off >= self.base and off < self.sent and n > 0 and now - self.asked.get((off, n), 0) >= 0.2
                                and not any(o <= off < o + k for o, k in self.resends)):
                            self.asked[(off, n)] = now
                            self.resends.append((off, n))
                            if len(self.asked) > 1000:
                                self.asked.clear()
                    elif w[:1] == ["F"]:
                        self.refresh = True
                    elif w[:1] == ["P"]:
                        self.paused = True
                    elif w[:1] == ["G"]:
                        self.paused = False
                    elif w[:1] == ["T"] and len(w) >= 2:
                        off = max(int(w[1]), self.base)
                        self.tcp_from = off
                        self.to_tcp()
                except (ValueError, OSError):
                    pass
                self.cv.notify_all()

    def take_refresh(self):
        with self.cv:
            r, self.refresh = self.refresh, False
            return r

    def finish(self, wait=300.0):
        """the end: until the Atari has it all (asks answered meanwhile), while it reports, wait seconds
        at most (1.5's 10 s closed the session on a slow link with a gap still open, its Atari stuck, 1.6)"""
        self.ended = True
        t = time.time() + wait
        with self.cv:
            while (self.tcp_from is None and self.acked < self.end and time.time() < t and
                   not self.stop.is_set() and time.time() - self.last_report < UDP_QUIET):
                self.cv.wait(0.1)
        self.stop.set()


def udp_socket(port):
    """the service's UDP socket: sends from its port (the Atari's endpoint is connected to it)"""
    with Config.udp_lock:
        if Config.udp is None:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.bind((Config.bind, port))
            Config.udp = s
        return Config.udp


def pack12(b):
    """16-bit big-endian samples (an even number) rounded to 12 bits, two to three bytes: the
    first's 12 bits, then the second's (its high nibble in the middle byte's low half)"""
    v = struct.unpack(">%dh" % (len(b) // 2), b)
    out = bytearray()
    for a, c in zip(v[0::2], v[1::2]):
        a = min(2047, (a + 8) >> 4) & 0xFFF
        c = min(2047, (c + 8) >> 4) & 0xFFF
        out += bytes((a >> 4, (a & 15) << 4 | c >> 8, c & 255))
    return bytes(out)


PAUSE_MAX = 600                     # seconds an Atari may stop reading
TITLE_MAX = 120
JF_HOST = "jellyfin.invalid"        # ffmpeg's way to Jellyfin: through the proxy, with a lease
JF_ID = re.compile(r"[0-9a-fA-F]{32}|[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}")
JF_KEY = re.compile(r"[0-9A-Za-z]{16,128}")
JF_TICKS = 10000000                 # Jellyfin's ticks a second
JF_VIDEO = ("Movie", "Episode", "Video", "MusicVideo", "Trailer")


class Config:
    proxy = None                    # CheckedProxy: yt-dlp's and ffmpeg's way out
    allow = []
    allow_local = False
    ytdlp = "yt-dlp"
    ffmpeg = "ffmpeg"
    aeravid = os.path.join(HERE, "aeravid")
    jobs = threading.BoundedSemaphore(2)
    memory = 512 << 20
    timeout = 30
    verbose = False
    jf_port = 8096
    playing = {}                    # an Atari's address -> its streams' stop flags (threading.Event)
    playing_lock = threading.Lock()
    bind = "0.0.0.0"
    port = 8780
    udp = None                      # the UDP socket (udp=), made at the first ask
    relay = None                    # Relay: web sources read ahead (1.7)
    udp_lock = threading.Lock()


class CheckedProxy:
    """A web proxy on the Gateway's own loopback, for yt-dlp and ffmpeg alone: every
    connection either makes, a redirect's included, goes through it, and each
    host is checked as aeragate checks one (lookup: never the home network
    without --allow-local; dial: only the address that was checked). CONNECT
    for https (the TLS is the client's own, end to end, its certificate checked
    by yt-dlp or ffmpeg), and absolute-URI requests for plain http. A refused
    host gets 403 and a line in the log naming the host, never a path."""

    HEAD_MAX = 16384

    def __init__(self, allow_local):
        self.allow_local = allow_local
        self.leases = {}            # lease -> Jellyfin token, while its video plays
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.url = "http://127.0.0.1:%d" % self.port
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()

    def lease(self, key):
        """a one-off name for Jellyfin's token, for ffmpeg's address"""
        n = secrets.token_hex(16)
        self.leases[n] = key
        return n

    def unlease(self, n):
        self.leases.pop(n, None)

    @staticmethod
    def answer(c, status, words):
        try:
            c.sendall(("HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n" % (status, words)).encode())
        except OSError:
            pass

    def one(self, c):
        up = None
        try:
            c.settimeout(Config.timeout)
            head = b""
            while b"\r\n\r\n" not in head:
                d = c.recv(4096)
                if not d:
                    return
                head += d
                if len(head) > self.HEAD_MAX:
                    self.answer(c, 431, "Request Header Fields Too Large")
                    return
            head, _, rest = head.partition(b"\r\n\r\n")
            lines = head.decode("latin-1").split("\r\n")
            parts = lines[0].split(" ")
            if len(parts) != 3:
                self.answer(c, 400, "Bad Request")
                return
            method, target, version = parts
            if method == "CONNECT":
                host, _, port = target.rpartition(":")
                host = host.strip("[]")
                path = None
            else:
                u = urlsplit(target)
                if u.scheme != "http" or not u.hostname:
                    self.answer(c, 400, "Bad Request")
                    return
                host, port = u.hostname, str(u.port or 80)
                path = (u.path or "/") + ("?" + u.query if u.query else "")
            if not host or not port.isdigit() or not 0 < int(port) < 65536:
                self.answer(c, 400, "Bad Request")
                return
            if host == JF_HOST:
                # Jellyfin on the loopback, for a lease videogate gave: its token in the header
                lease, _, rest_path = (path or "").lstrip("/").partition("/")
                key = self.leases.get(lease)
                if path is None or key is None:
                    self.answer(c, 403, "Forbidden")
                    return
                up = socket.create_connection(("127.0.0.1", Config.jf_port), Config.timeout)
                keep = [l for l in lines[1:] if l.split(":", 1)[0].strip().lower() not in
                        ("proxy-connection", "proxy-authorization", "connection", "keep-alive", "host",
                         "authorization", "x-emby-token", "x-mediabrowser-token")]
                keep += ["Host: 127.0.0.1:%d" % Config.jf_port, "Authorization: " + jf_auth(key)]
                up.sendall(("%s /%s %s\r\n" % (method, rest_path, version)).encode("latin-1") +
                           "".join(l + "\r\n" for l in keep).encode("latin-1") + b"Connection: close\r\n\r\n" + rest)
                aeragate.relay(c, up, PAUSE_MAX, Config.timeout)
                return
            try:
                addrs = aeragate.lookup(host, int(port), self.allow_local)
                up = aeragate.dial(addrs, Config.timeout)
            except aeragate.HomeNetwork:
                aeragate.say("videogate: refused %s, on the home network" % host)
                self.answer(c, 403, "Forbidden")
                return
            except OSError:
                self.answer(c, 502, "Bad Gateway")
                return
            if path is None:
                c.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
                if rest:
                    up.sendall(rest)
            else:
                keep = [l for l in lines[1:] if l.split(":", 1)[0].strip().lower() not in
                        ("proxy-connection", "proxy-authorization", "connection", "keep-alive")]
                up.sendall(("%s %s %s\r\n" % (method, path, version)).encode("latin-1") +
                           "".join(l + "\r\n" for l in keep).encode("latin-1") + b"Connection: close\r\n\r\n" + rest)
            aeragate.relay(c, up, PAUSE_MAX, Config.timeout)
        except (OSError, ValueError, UnicodeError):
            pass
        finally:
            for s in (c, up):
                if s is not None:
                    try:
                        s.close()
                    except OSError:
                        pass


RELAY_AHEAD = 8 << 20      # bytes a web source is read ahead of ffmpeg (1.7): a site's pause of a minute at a
                           # video's rate ridden out, never the whole file
RELAY_RESOLVE = 3          # fresh addresses from yt-dlp a session may take (a refusal, 403, or an address expired)


class Relay:
    """Between ffmpeg and a video site (1.7, decided 13 Dec 2026: enough buffer for the site's hiccups,
    not the whole video): ffmpeg reads a web source from here, on the Gateway's loopback, with its
    own ranges (a seek, an MP4's index at its end); each is read from the site RELAY_AHEAD ahead of
    ffmpeg. A read that breaks, stalls STALL_S or ends short goes on from the byte it reached; a 403 or
    410 (YouTube's address refused or expired, a FireBee's report of 13 Dec 2026) asks yt-dlp for a
    fresh address first, up to RELAY_RESOLVE times a session. The site is reached through the checked
    proxy, as ffmpeg's own reads were."""

    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.lock = threading.Lock()
        self.src = {}               # name -> [url, headers, fresh(), resolves left, a note of what happened]
        threading.Thread(target=self.serve, daemon=True).start()

    def add(self, url, headers, fresh):
        """the address ffmpeg reads url at; fresh() gives a new (url, headers) from yt-dlp"""
        name = secrets.token_hex(8)
        with self.lock:
            self.src[name] = [url, headers, fresh, RELAY_RESOLVE, []]
        return "http://127.0.0.1:%d/%s" % (self.port, name)

    def drop(self, addr):
        """the session's end: its note (what the relay rode out), and the address forgotten"""
        with self.lock:
            e = self.src.pop(addr.rsplit("/", 1)[-1], None)
        return ", ".join(e[4][-3:]) if e and e[4] else ""

    def serve(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.one, args=(c,), daemon=True).start()

    def opener(self):
        if Config.proxy:
            return urllib.request.build_opener(urllib.request.ProxyHandler(
                {"http": Config.proxy.url, "https": Config.proxy.url}))
        return urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def open(self, e, start, end):
        """the site's answer from byte start (end: the last wanted, or None), a fresh address
        asked for on a refusal; None when there is none to be had"""
        for _ in range(RELAY_RESOLVE + 2):
            url, hdrs = e[0], dict(e[1])
            hdrs["Range"] = "bytes=%d-%s" % (start, "" if end is None else end)
            try:
                return self.opener().open(urllib.request.Request(url, headers=hdrs), timeout=STALL_S)
            except urllib.error.HTTPError as x:
                code = x.code
                if code == 416:
                    return None
                if code not in (403, 410) or e[3] <= 0:
                    e[4].append("the site answered %d" % code)
                    return None
            except (urllib.error.URLError, OSError, ValueError):
                time.sleep(1)
                continue
            # (refused or expired: a fresh address from yt-dlp)
            e[3] -= 1
            try:
                e[0], e[1] = e[2]()
                e[4].append("a fresh address after a %d" % code)
            except Exception as y:      # noqa: BLE001 (yt-dlp's Refused, or anything else: no more)
                e[4].append("no fresh address: %s" % str(y)[:40])
                return None
        return None

    def one(self, c):
        c.settimeout(STALL_S * 3)
        try:
            head = b""
            while b"\r\n\r\n" not in head and len(head) < 16384:
                b = c.recv(4096)
                if not b:
                    return
                head += b
            lines = head.split(b"\r\n")
            parts = lines[0].decode("latin-1").split()
            name = parts[1].lstrip("/") if len(parts) > 1 else ""
            with self.lock:
                e = self.src.get(name)
            if not e or parts[0] != "GET":
                c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
                return
            start, end = 0, None
            for ln in lines[1:]:
                m = re.match(rb"(?i)range:\s*bytes=(\d+)-(\d*)", ln)
                if m:
                    start, end = int(m.group(1)), int(m.group(2)) if m.group(2) else None
            r = self.open(e, start, end)
            if r is None:
                c.sendall(b"HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\n\r\n")
                return
            total = None
            cr = r.headers.get("Content-Range")
            m = re.match(r"bytes (\d+)-(\d+)/(\d+|\*)", cr or "")
            if m:
                total = int(m.group(3)) if m.group(3) != "*" else None
                last = int(m.group(2))
            else:
                n = r.headers.get("Content-Length")
                last = start + int(n) - 1 if n and n.isdigit() else None
                if start and r.status == 200:
                    start = 0       # (the site gave it all, from the start: so do we)
            out = ["HTTP/1.1 %d %s" % ((206, "Partial Content") if m else (200, "OK"))]
            if r.headers.get("Content-Type"):
                out.append("Content-Type: " + r.headers["Content-Type"])
            if last is not None:
                out.append("Content-Length: %d" % (last - start + 1))
            if m:
                out.append("Content-Range: bytes %d-%d/%s" % (start, last, total if total is not None else "*"))
            out.append("Accept-Ranges: bytes")
            out.append("Connection: close")
            c.sendall(("\r\n".join(out) + "\r\n\r\n").encode("latin-1"))
            self.pump(e, r, c, start, last)
        except OSError:
            pass
        finally:
            try:
                c.close()
            except OSError:
                pass

    def pump(self, e, r, c, pos, last):
        """the site's bytes to ffmpeg, read ahead by a thread of its own; a broken read goes on from the
        byte it reached"""
        buf, cv, state = bytearray(), threading.Condition(), {"done": False, "gone": False, "r": r}

        def reader(r, pos):
            while not state["gone"]:
                with cv:
                    while len(buf) >= RELAY_AHEAD and not state["gone"]:
                        cv.wait(0.5)
                if state["gone"]:
                    break
                try:
                    b = r.read(65536)
                except (OSError, ValueError):
                    b = None
                if b:
                    with cv:
                        buf.extend(b)
                        cv.notify_all()
                    pos += len(b)
                    if last is not None and pos > last:
                        break
                    continue
                if last is None and b == b"":
                    break               # (no length known: its end is the end)
                if last is not None and pos > last:
                    break
                # (broken, stalled or short: on from the byte reached)
                try:
                    r.close()
                except OSError:
                    pass
                e[4].append("read again from %d KB" % (pos // 1024))
                r = self.open(e, pos, last)
                state["r"] = r
                if r is None:
                    break
            # (the site's connection closed as soon as ffmpeg has gone: one left open after a seek held a
            # server that answers one at a time, and the next sessions waited, 1.7's ST rows)
            if r is not None:
                try:
                    r.close()
                except OSError:
                    pass
            with cv:
                state["done"] = True
                cv.notify_all()

        threading.Thread(target=reader, args=(r, pos), daemon=True).start()
        try:
            while True:
                with cv:
                    while not buf and not state["done"]:
                        cv.wait(1.0)
                    if not buf and state["done"]:
                        return
                    chunk = bytes(buf[:65536])
                    del buf[:len(chunk)]
                    cv.notify_all()
                c.sendall(chunk)
        finally:
            state["gone"] = True
            with cv:
                cv.notify_all()
            try:
                if state["r"] is not None:
                    state["r"].close()      # (a read waiting on the site ends at once)
            except (OSError, AttributeError):
                pass


class Refused(Exception):
    """a request or an answer this service doesn't take: (status, words)"""

    def __init__(self, status, words):
        super().__init__(words)
        self.status, self.words = status, words


YOUTUBE = re.compile(r"(^|\.)(youtube\.com|youtube-nocookie\.com|youtu\.be)$")
YT_WORDS = ("watch", "shorts", "live", "embed", "v", "playlist", "channel", "user", "c")


def plain_url(url):
    """the address as yt-dlp knows it: its scheme and host in lowercase, as
    they mean the same in any case; on YouTube also the page's word (WATCH,
    SHORTS ...) and the query's names (V=, LIST=), never a video's own ID,
    which is case-sensitive. An address typed on the Atari with Caps Lock
    (HTTPS://WWW.YOUTUBE.COM/WATCH?V=ID) was no video yt-dlp knew: an
    empty list from its generic extractor"""
    try:
        u = urlsplit(url)
    except ValueError:
        return url
    if not u.scheme or not u.netloc:
        return url
    host = u.netloc.lower()
    path, query = u.path, u.query
    if YOUTUBE.search(host.split("@")[-1].split(":")[0]):
        parts = path.split("/")
        if len(parts) > 1 and parts[1].lower() in YT_WORDS:
            parts[1] = parts[1].lower()
        path = "/".join(parts)
        query = "&".join((kv.split("=", 1)[0].lower() + ("=" + kv.split("=", 1)[1] if "=" in kv else ""))
                         for kv in query.split("&")) if query else query
    return urlunsplit((u.scheme.lower(), host, path, query, u.fragment))


def checked_url(url):
    """the host of an http or https address, else Refused"""
    if not url or len(url) > URL_MAX or any(ord(c) <= 32 or ord(c) == 127 for c in url):
        raise Refused(400, "not a video's address")
    u = urlsplit(url)
    if u.scheme not in ("http", "https") or not u.hostname or u.username or u.password:
        raise Refused(400, "not a video's address")
    try:
        port = u.port or (443 if u.scheme == "https" else 80)
    except ValueError:
        raise Refused(400, "not a video's address")
    try:
        aeragate.lookup(u.hostname, port, Config.allow_local)
    except aeragate.HomeNetwork:
        raise Refused(403, "the address is on the home network")
    except OSError:
        raise Refused(502, "no such host")
    return u.hostname


def low(p, memory=None):
    try:
        if memory:
            resource.prlimit(p.pid, resource.RLIMIT_DATA, (memory, memory))
        resource.prlimit(p.pid, resource.RLIMIT_CORE, (0, 0))
        os.setpriority(os.PRIO_PROCESS, p.pid, 10)
    except (OSError, ValueError):
        pass


def version_of(cmd, pattern):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=20)
        m = re.search(pattern, r.stdout)
        return m.group(1) if m else None
    except (OSError, subprocess.SubprocessError):
        return None


def child_env():
    """the environment for yt-dlp and ffmpeg: without the proxy variables, so that
    no no_proxy can send them round videogate's checked proxy"""
    return {k: v for k, v in os.environ.items()
            if k.lower() not in ("no_proxy", "http_proxy", "https_proxy", "all_proxy", "ftp_proxy")}


SOURCE_HELD = 1.0  # a frame ffmpeg gave this long after the last: its source stood still, the clock held
STALL_S = 10       # seconds a source may send nothing before ffmpeg asks for it again


def probe(url, height=0, stop=None, sound=False):
    """yt-dlp's account of the video, and with height its picture's stream
    (the smallest at least that high, else the largest), with sound its
    sound's too (the smallest: a stream of its own beside the picture's, or
    one that has both): a dict. stop: the request's flag, set when the same
    Atari asks for another (yt-dlp is stopped then)"""
    checked_url(url)
    if height and sound:
        sel = ("bv*[height>=%d][protocol^=http]+ba[protocol^=http]/bv*[protocol^=http]+ba[protocol^=http]/"
               "b[protocol^=http]/bv*+ba/b/bv*" % height)
    elif height:
        sel = "bv*[height>=%d][protocol^=http]/bv*[protocol^=http]/b[protocol^=http]/bv*/b" % height
    else:
        sel = "b/bv*"
    # (lang first: a video's own sound, not a dubbed one, where the site marks it; 1.7, decided 13 Dec 2026)
    args = [Config.ytdlp, "--no-config", "--no-playlist", "--playlist-items", "1", "--no-warnings", "-J",
            "-f", sel, "-S", "lang,+res,+br"]
    if Config.proxy:
        args += ["--proxy", Config.proxy.url]
    args += ["--", url]
    try:
        p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=child_env())
    except OSError:
        raise Refused(502, "no yt-dlp on the Gateway")
    out = []
    t = threading.Thread(target=lambda: out.extend(p.communicate()), daemon=True)
    t.start()
    end = time.time() + Config.timeout * 2
    while t.is_alive():
        t.join(0.1)
        if (stop is not None and stop.is_set()) or time.time() > end:
            p.kill()
            t.join()
            if stop is not None and stop.is_set():
                raise Refused(409, "another video asked for")
            raise Refused(502, "the site took too long")
    r = subprocess.CompletedProcess(args, p.returncode, out[0] if out else b"", out[1] if len(out) > 1 else b"")
    if r.returncode != 0:
        err = r.stderr.decode("utf-8", "replace").strip().splitlines()
        why = err[-1] if err else "yt-dlp failed"
        why = re.sub(r"^ERROR:\s*", "", why)
        if re.search(r"unsupported url|not a valid url|no video|404|not found|unavailable", why, re.I):
            raise Refused(404, "no video at that address")
        raise Refused(502, why[:100])
    try:
        info = json.loads(r.stdout)
    except ValueError:
        raise Refused(502, "yt-dlp's answer unreadable")
    if not isinstance(info, dict):
        raise Refused(502, "yt-dlp's answer unreadable")
    return the_video(info)


PROBE_KEEP = 20 * 60        # seconds yt-dlp's answer is kept for the same video (1.7: a seek, Auto's step or a
                            # setting asked again had waited 10-18 s each time for a lookup it had just made)
_probed, _probed_lock = {}, threading.Lock()


def probe_kept(url, height=0, stop=None, sound=False, fresh=False):
    """probe's answer, kept PROBE_KEEP for the same url, height and sound (fresh: asked again)"""
    # (one lookup for all the Atari's sizes: the picture's stream chosen at least 240 lines, or 400 for the
    # larger sizes, and with its sound: a change of size, or the sound turned on, had waited 15-17 s for a
    # lookup of its own, 14 Dec 2026)
    height = 240 if 0 < height <= 240 else 400 if height > 240 else 0
    sound = True
    k = (url, height, sound)
    now = time.time()
    with _probed_lock:
        for old in [x for x, v in _probed.items() if now - v[0] > PROBE_KEEP]:
            del _probed[old]
        hit = None if fresh else _probed.get(k)
    if hit:
        return json.loads(hit[1])
    info = probe(url, height, stop, sound)
    with _probed_lock:
        _probed[k] = (now, json.dumps(info))
        while len(_probed) > 32:
            del _probed[min(_probed, key=lambda x: _probed[x][0])]
    return info


def jf_auth(key):
    return 'MediaBrowser Client="videogate", Device="AERA Gateway", DeviceId="videogate", Version="%s", Token="%s"' % (
        VERSION, key)


def jf_get(path, key):
    """Jellyfin's JSON answer for path, on the Gateway's loopback (never through a
    proxy), else Refused"""
    req = urllib.request.Request("http://127.0.0.1:%d%s" % (Config.jf_port, path),
                                 headers={"Authorization": jf_auth(key), "Accept": "application/json"})
    op = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    try:
        with op.open(req, timeout=Config.timeout) as r:
            data = r.read(4 << 20)
    except urllib.error.HTTPError as e:
        if e.code in (401, 403):
            raise Refused(403, "Jellyfin refused the key")
        if e.code == 404:
            raise Refused(404, "no such video in Jellyfin")
        raise Refused(502, "Jellyfin answered %d" % e.code)
    except (urllib.error.URLError, OSError):
        raise Refused(502, "Jellyfin isn't answering on the Gateway.")
    try:
        v = json.loads(data)
    except ValueError:
        raise Refused(502, "Jellyfin's answer unreadable")
    if not isinstance(v, dict):
        raise Refused(502, "Jellyfin's answer unreadable")
    return v


def jf_item(q):
    """the video ITEM in Jellyfin, as probe gives one from yt-dlp: a dict with
    title, duration, width, height, fps, and series, season, episode and
    resume; its stream through the proxy's lease (jf_open)"""
    item, key = q.get("jf", ""), q.get("key", "")
    if not JF_ID.fullmatch(item):
        raise Refused(400, "jf: not a Jellyfin item")
    if not JF_KEY.fullmatch(key):
        raise Refused(400, "key: not a Jellyfin key")
    item = item.replace("-", "").lower()
    me = jf_get("/Users/Me", key)
    uid = me.get("Id")
    if not isinstance(uid, str) or not JF_ID.fullmatch(uid):
        raise Refused(502, "Jellyfin's answer unreadable")
    r = jf_get("/Items?" + urlencode({"Ids": item, "UserId": uid.replace("-", ""), "EnableUserData": "true",
                                      "Fields": "MediaStreams,MediaSources"}), key)
    items = [i for i in r.get("Items") or [] if isinstance(i, dict)]
    if not items:
        raise Refused(404, "no such video in Jellyfin")
    it = items[0]
    if it.get("Type") not in JF_VIDEO and it.get("MediaType") != "Video":
        raise Refused(415, "not a video")
    streams = it.get("MediaStreams") or []
    for src in it.get("MediaSources") or []:
        if isinstance(src, dict) and not streams:
            streams = src.get("MediaStreams") or []
    vs = next((s for s in streams if isinstance(s, dict) and s.get("Type") == "Video"), {})
    # the sound: the one Jellyfin marks the default, else the first (1.7, decided 13 Dec 2026: the
    # primary track; ffmpeg's 0:a:N counts the audio streams in the file's order)
    auds = sorted((s for s in streams if isinstance(s, dict) and s.get("Type") == "Audio"),
                  key=lambda s: num(s.get("Index")))
    atrack = next((n for n, s in enumerate(auds) if s.get("IsDefault")), 0)
    ud = it.get("UserData") if isinstance(it.get("UserData"), dict) else {}
    name, series = str(it.get("Name") or ""), str(it.get("SeriesName") or "")
    return {"title": "%s: %s" % (series, name) if series and it.get("Type") == "Episode" else name,
            "channel": series, "duration": num(it.get("RunTimeTicks")) / JF_TICKS,
            "width": num(vs.get("Width")), "height": num(vs.get("Height")),
            "fps": num(vs.get("RealFrameRate") or vs.get("AverageFrameRate")), "is_live": False,
            "series": series, "season": int(num(it.get("ParentIndexNumber"))) if series else 0,
            "episode": int(num(it.get("IndexNumber"))) if series else 0,
            "resume": int(num(ud.get("PlaybackPositionTicks")) / JF_TICKS), "_jf": (item, key),
            "_audio": bool(auds), "_atrack": atrack,
            "_tracks": [str(a.get("DisplayTitle") or a.get("Language") or "track %d" % (n + 1))[:40]
                        for n, a in enumerate(auds)]}


def the_video(info):
    """the video yt-dlp's answer is about: an address it reads as a list (a
    playlist, a channel) gives its first entry (probe asks for one)"""
    if info.get("_type") in ("playlist", "multi_video"):
        for e in info.get("entries") or []:
            if isinstance(e, dict):
                return e
        # (an empty list: what yt-dlp's generic extractor makes of a page
        # with no video it knows)
        raise Refused(404, "no video at that address")
    return info


def media_of(info):
    """where the picture's stream is in yt-dlp's answer, or None: the format
    chosen at the top, or as one of the downloads or formats it lists, or
    its manifest (yt-dlp's -J puts it in any of these as its version and the
    site have it)"""
    def first_url(lst):
        if isinstance(lst, list):
            for f in lst:
                if isinstance(f, dict) and isinstance(f.get("url"), str) and f["url"]:
                    return f["url"]
        return None
    for m in (info.get("url"), first_url(info.get("requested_downloads")),
              first_url(info.get("requested_formats")), info.get("manifest_url")):
        if isinstance(m, str) and m:
            return m
    return None


def sound_of(info, media):
    """where the video's sound is: media itself (a stream with both), a
    stream of its own (yt-dlp's requested_formats: the picture's and the
    sound's), or None (no sound: silence is sent)"""
    if "_jf" in info:
        return media if info.get("_audio") else None
    rf = [f for f in info.get("requested_formats") or [] if isinstance(f, dict)]
    if len(rf) >= 2:
        for f in rf:
            if f.get("vcodec") == "none" and isinstance(f.get("url"), str) and f["url"]:
                return f["url"]
    for f in [info] + rf[:1]:
        a = f.get("acodec")
        if isinstance(a, str) and a not in ("", "none"):
            return media
    return None


def tracks_of(info):
    """the sound tracks the video has, the one sent first (Jellyfin's streams, or yt-dlp's sound
    formats by language), [] when there's one or none to tell"""
    if "_jf" in info:
        t = list(info.get("_tracks") or [])
        a = info.get("_atrack", 0)
        if len(t) > 1 and 0 <= a < len(t):
            t.insert(0, t.pop(a))
        return t if len(t) > 1 else []
    langs, chosen = [], None
    for f in info.get("formats") or []:
        if isinstance(f, dict) and f.get("vcodec") == "none" and f.get("acodec") not in (None, "none"):
            lg = str(f.get("language") or "")
            note = str(f.get("format_note") or "")
            if lg and lg not in langs:
                langs.append(lg + (" (original)" if "original" in note.lower() else ""))
    for f in info.get("requested_formats") or [info]:
        if isinstance(f, dict) and f.get("vcodec") == "none" and f.get("language"):
            chosen = str(f["language"])
    langs = list(dict.fromkeys(langs))
    if chosen:
        first = [x for x in langs if x.split(" ")[0] == chosen]
        langs = first[:1] + [x for x in langs if x not in first[:1]]
    return langs if len(langs) > 1 else []


def why_none(info):
    """what yt-dlp gave where it gave no stream, for the Gateway's log: its
    kind, the format chosen and how many it listed; no address in it"""
    fs = [f for f in info.get("formats") or [] if isinstance(f, dict)]
    protos = sorted(set(str(f.get("protocol")) for f in fs))
    return "yt-dlp gave %s, format %s (%s), %d formats (%s), %d with an address" % (
        info.get("_type") or "a video", info.get("format_id") or "none", info.get("protocol") or "-",
        len(fs), ", ".join(protos[:6]) or "-", sum(1 for f in fs if f.get("url")))


def num(v, default=0):
    try:
        return float(v) if v is not None else default
    except (TypeError, ValueError):
        return default


def fit(sw, sh, w, h, par):
    """the picture inside w x h screen pixels, the video's shape kept on a
    screen whose pixel is par wide (its width over its height): (pw, ph),
    pw a multiple of 16"""
    if sw <= 0 or sh <= 0:
        return w, h
    shape = sw / sh                  # what the picture is, wide over high
    ph = h
    pw = ph * shape / par
    if pw > w:
        pw = w
        ph = pw * par / shape
    pw = max(16, int(pw) // 16 * 16)
    ph = max(8, min(h, int(round(ph))))
    return pw, ph


def latin1(s):
    return "".join(c if ord(c) < 256 and c.isprintable() else "?" for c in s)[:TITLE_MAX]


def utf8(s):
    """the title in UTF-8, at most TITLE_MAX bytes, cut between characters"""
    b = "".join(c if c.isprintable() else "?" for c in s).encode("utf-8")[:TITLE_MAX]
    return b.decode("utf-8", "ignore").encode("utf-8")


def packet(t, body, flags=0):
    if len(body) & 1:
        body += b"\0"
    return struct.pack(">BBHL", ord(t), flags, 0, len(body)) + body


def read_exactly(f, n):
    b = bytearray()
    while len(b) < n:
        c = f.read(n - len(b))
        if not c:
            break
        b += c
    return bytes(b)


def read_packet(f):
    h = read_exactly(f, 8)
    if len(h) < 8:
        return None
    t, fl, _, n = struct.unpack(">BBHL", h)
    return chr(t), fl, read_exactly(f, n)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    server_version = "videogate/" + VERSION
    timeout = 60

    def log_message(self, fmt, *args):
        if Config.verbose and getattr(self, "command", None):
            aeragate.say("videogate: %s %s %s" % (self.client_address[0], self.command, urlsplit(self.path).path[:40]))

    def reply(self, status, text, ctype="text/plain", body=None):
        if body is None:
            body = ("videogate: %s\n" % text).encode("utf-8", "replace")
        try:
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except OSError:
            pass
        if status != 200:
            aeragate.say("videogate: %s %d (%s)" % (self.client_address[0], status, text))

    def do_GET(self):
        if not aeragate.client_ok(self.client_address[0], Config.allow):
            self.reply(403, "not from this computer")
            return
        u = urlsplit(self.path)
        q = dict(parse_qsl(u.query, keep_blank_values=True))
        try:
            if u.path == "/version":
                body = "videogate %s, ffmpeg %s, yt-dlp %s\n" % (
                    VERSION, version_of([Config.ffmpeg, "-version"], r"ffmpeg version (\S+)") or "none",
                    version_of([Config.ytdlp, "--version"], r"(\S+)") or "none")
                self.reply(200, "", body=body.encode())
            elif u.path == "/info":
                self.info(q)
            elif u.path == "/play":
                self.play(q)
            else:
                self.reply(404, "no such page")
        except Refused as e:
            self.reply(e.status, e.words)

    def info(self, q):
        if "jf" in q:
            i, host = jf_item(q), "Jellyfin"
        else:
            url = plain_url(q.get("url", ""))
            host = checked_url(url)
            i = probe(url)
        lines = [("title", i.get("title") or ""), ("channel", i.get("channel") or i.get("uploader") or ""),
                 ("duration", "%d" % num(i.get("duration"))), ("width", "%d" % num(i.get("width"))),
                 ("height", "%d" % num(i.get("height"))), ("fps", "%g" % num(i.get("fps"))),
                 ("live", "1" if i.get("is_live") else "0")]
        if "_jf" in i:
            lines += [("series", i["series"]), ("season", "%d" % i["season"]), ("episode", "%d" % i["episode"]),
                      ("resume", "%d" % i["resume"])]
        body = "".join("%s\t%s\n" % (k, re.sub(r"[\t\r\n]", " ", str(v))) for k, v in lines)
        self.reply(200, "", "text/plain; charset=utf-8", body.encode("utf-8"))
        aeragate.say("videogate: %s asked about a video on %s" % (self.client_address[0], host))

    def params(self, q):
        def number(name, lo, hi, default=None):
            v = q.get(name)
            if v is None or v == "":
                if default is None:
                    raise Refused(400, "%s is missing" % name)
                return default
            try:
                n = float(v)
            except ValueError:
                raise Refused(400, "%s is not a number" % name)
            if not lo <= n <= hi:
                raise Refused(400, "%s out of %g to %g" % (name, lo, hi))
            return n
        fmt = q.get("fmt", "")
        if fmt not in FORMATS:
            raise Refused(400, "fmt: one of " + ", ".join(FORMATS))
        w = int(number("w", 16, 640))
        if w % 16:
            raise Refused(400, "w must be a multiple of 16")
        h = int(number("h", 8, 480))
        fps = number("fps", 200, 2500) / 100
        at = number("at", 0, 86400, 0)
        kbs = number("kbs", 0, 4000, 0)
        if 0 < kbs < 8:
            raise Refused(400, "kbs out of 8 to 4000")
        par = number("par", 25, 400, 100) / 100
        ahead = number("ahead", 1, 120, LEAD)
        snd = None
        v = q.get("snd", "none")
        if v != "none":
            m = re.fullmatch(r"(s8m|s8s|s16s|u8m|m8m|m8s|p12m|p12s)@(\d{4,5})", v)
            if not m or not 6000 <= int(m.group(2)) <= 50066:
                raise Refused(400, "snd: none, or s8m, s8s, s16s, u8m, m8m, m8s, p12m or p12s @ a rate of 6000-50066 Hz")
            snd = (m.group(1), int(m.group(2)))
        tenc = q.get("tenc", "latin1")
        if tenc not in ("latin1", "utf8"):
            raise Refused(400, "tenc: latin1 or utf8")
        col = q.get("col", "screen")
        if col not in ("screen", "grey", "bw"):
            raise Refused(400, "col: screen, grey or bw")
        pal = None
        if q.get("pal"):
            n = PAL_SIZE.get(fmt)
            v = q["pal"]
            if fmt not in ("st2", "st4") or len(v) != n * 6 or not re.fullmatch(r"[0-9a-fA-F]+", v):
                raise Refused(400, "pal: 4 (st2) or 16 (st4) colours as RRGGBB")
            pal = bytes.fromhex(v)
        vq = q.get("vq", "0")
        if vq not in ("0", "1"):
            raise Refused(400, "vq: 0 or 1")
        vq = vq == "1" and fmt in VQ_FORMATS
        udp = int(number("udp", 1, 65535, 0)) if q.get("udp") else 0
        return fmt, w, h, fps, at, kbs, par, col, pal, ahead, snd, tenc, vq, udp

    def play(self, q):
        fmt, w, h, fps, at, kbs, par, col, pal, ahead, snd, tenc, vq, udp = self.params(q)
        jf = "jf" in q
        if jf:
            url, host = None, "Jellyfin"
        else:
            url = plain_url(q.get("url", ""))
            host = checked_url(url)
        # one video an Atari: its earlier streams stop (a jump, then another at once, would
        # otherwise hold the Gateway's places with streams nobody reads any more)
        me = self.client_address[0]
        stop = threading.Event()
        with Config.playing_lock:
            older = Config.playing.get(me, [])
            for e in older:
                e.set()
            Config.playing[me] = older + [stop]
        if not Config.jobs.acquire(timeout=10 if older else 0.01):
            with Config.playing_lock:
                Config.playing[me].remove(stop)
            raise Refused(503, "too many videos at once")
        # (sent: the stream's bytes, and the bytes put on the network, the dashboard's: tell_rate)
        t0, sent, why, lease = time.time(), [0, 0], "ended", None
        try:
            if jf:
                info = jf_item(q)
                lease = Config.proxy.lease(info["_jf"][1])
                info["url"] = "http://%s/%s/Videos/%s/stream?static=true" % (JF_HOST, lease, info["_jf"][0])
            else:
                info = probe_kept(url, h, stop, snd is not None)
                info["_fresh"] = lambda: probe_kept(url, h, None, snd is not None, fresh=True)
            why = self.stream(info, fmt, w, h, fps, at, kbs, par, sent, col, pal, ahead, stop, snd, tenc, vq, udp)
        except Refused:
            raise
        except OSError:
            why = "the Atari closed it"
        finally:
            if lease:
                Config.proxy.unlease(lease)
            Config.jobs.release()
            with Config.playing_lock:
                left = [e for e in Config.playing.get(me, []) if e is not stop]
                if left:
                    Config.playing[me] = left
                else:
                    Config.playing.pop(me, None)
        aeragate.say("videogate: %s watched a video on %s for %d s, %d KB (%s)" %
                     (self.client_address[0], host, time.time() - t0, sent[0] // 1024, why))
        # the dashboard's throughput (1.8, decided 16 Dec 2026): the session's bytes to the Atari and its
        # time, figures only; an aeragate without the call (before the Gateway's network service) skips it
        tell = getattr(aeragate, "tell_rate", None)
        if tell:
            tell(self.client_address[0], "out", sent[1], int((time.time() - t0) * 1000))

    def stream(self, info, fmt, w, h, fps, at, kbs, par, sent, col="screen", pal=None, ahead=LEAD, stop=None, snd=None,
               tenc="latin1", vq=False, udp=0):
        media = media_of(info)
        if not media:
            aeragate.say("videogate: no stream for that video: " + why_none(info))
            raise Refused(502, "no stream for that video")
        if "_jf" not in info:
            checked_url(media)      # (Jellyfin's: the loopback, through the proxy's lease)
        sound = sound_of(info, media) if snd else None
        if sound and sound != media and "_jf" not in info:
            checked_url(sound)
        pw, ph = fit(num(info.get("width")), num(info.get("height")), w, h, par)
        live = bool(info.get("is_live"))
        dur = 0 if live else int(max(0, num(info.get("duration")) - at) * 1000)
        title = utf8(info.get("title") or "") if tenc == "utf8" else latin1(info.get("title") or "").encode("latin-1")
        # ffmpeg: only the web, and nothing it is told by what it reads
        hdrs = "".join("%s: %s\r\n" % (k, v) for k, v in (info.get("http_headers") or {}).items()
                       if isinstance(k, str) and isinstance(v, str) and "\n" not in k + v and "\r" not in k + v)
        ff = [Config.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin",
              "-protocol_whitelist", "http,https,tls,tcp,crypto,hls,httpproxy"]
        relayed = []

        def source(u, video=False):
            # a web file (not a live stream, not HLS's list, not Jellyfin's on the loopback): through the
            # relay, read ahead, a refusal met with a fresh address (1.7)
            if (Config.relay and "_fresh" in info and not live and urlsplit(u).scheme in ("http", "https")
                    and ".m3u8" not in u and "manifest" not in u):
                pick = (lambda i: media_of(i)) if video else (lambda i: sound_of(i, media_of(i)))

                def fresh():
                    i = info["_fresh"]()
                    nu = pick(i)
                    if not nu:
                        raise Refused(502, "no stream for that video")
                    checked_url(nu)
                    return nu, i.get("http_headers") or {}
                u = Config.relay.add(u, {k: v for k, v in (info.get("http_headers") or {}).items()
                                         if isinstance(k, str) and isinstance(v, str)
                                         and "\n" not in k + v and "\r" not in k + v}, fresh)
                relayed.append(u)
                o = []
            else:
                o = ["-headers", hdrs] if hdrs else []
                if Config.proxy:
                    o += ["-http_proxy", Config.proxy.url]
            # a read that gets nothing for STALL_S is an error, and ffmpeg asks again from the byte it
            # had reached: a video site's server that stops sending mid-file (YouTube's, 9 Dec 2026: a
            # long video's stream stood still, ffmpeg waited 732 s with the Gateway idle) costs a pause
            # (only options ffmpeg 4.3 has, Raspberry Pi OS bullseye's: an option it doesn't know stops
            # every video; -reconnect alone asks again after a read's error, the timeout's included)
            o += ["-rw_timeout", str(STALL_S * 1000000), "-reconnect", "1", "-reconnect_delay_max", "4"]
            if video:
                # the decoding cheaper, unseen at the Atari's sizes: no deblocking, the decoder's fast
                # path, and where at most half the frames are kept, the non-reference ones not decoded
                # (a Jellyfin film is its original file, 1080p: the Gateway's processor was the limit, 0.6)
                o += ["-skip_loop_filter", "all", "-flags2", "+fast"]
                if fps <= 12.5:
                    o += ["-skip_frame", "noref"]
            if at > 0 and not live:
                o += ["-ss", "%.3f" % at]
            return o + ["-i", u]
        ff += source(media, True)
        if sound and sound != media:
            ff += source(sound)
        ff += ["-map", "0:v:0", "-sn", "-dn", "-threads", "2",
               "-vf", "%sfps=%g,scale=%d:%d:flags=area,setsar=1" % ("hue=s=0," if col != "screen" else "", fps, pw, ph),
               "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"]
        # the sound: a second output, on a pipe of its own, read by a thread of its own (so that
        # neither output's pipe, full, holds ffmpeg up while the other is read)
        srd = swr = None
        if sound:
            kind, ffmt, ch, bpf, quiet = SOUNDS[snd[0]]
            srd, swr = os.pipe()
            ff += ["-map", "1:a:0" if sound != media else "0:a:%d" % info.get("_atrack", 0), "-vn", "-f", ffmt, "-ac", str(ch),
                   "-ar", str(snd[1]), "pipe:%d" % swr]
        try:
            dec = subprocess.Popen(ff, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=child_env(),
                                   pass_fds=(swr,) if swr is not None else ())
        finally:
            if swr is not None:
                os.close(swr)
        aud = bytearray()
        aud_lock = threading.Lock()
        aud_end = threading.Event()
        if srd is not None:
            def read_sound():
                with os.fdopen(srd, "rb", buffering=0) as f:
                    while True:
                        b = f.read(16384)
                        if not b:
                            break
                        with aud_lock:
                            aud.extend(b)
                aud_end.set()
            threading.Thread(target=read_sound, daemon=True).start()
        else:
            aud_end.set()
        low(dec, Config.memory)
        palfile = None
        if col == "bw" and fmt in PAL_SIZE:
            pal = b"\0\0\0" + b"\xff\xff\xff" * (PAL_SIZE[fmt] - 1)
        args = [Config.aeravid, fmt, str(pw), str(ph)] + (["--vq"] if vq else []) + ["--band", str(BAND)]
        if pal:
            fd, palfile = tempfile.mkstemp(prefix="videogate-pal-")
            os.write(fd, pal)
            os.close(fd)
            args += ["--pal", palfile]
        enc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        if stop is not None:
            # (another video asked for: ffmpeg stopped at once, so that a read waiting on it (its first
            # frame from a slow site, 12 s on the rigs' stand-in) ends and the session gives its place up)
            def watch():
                while dec.poll() is None:
                    if stop.wait(0.5):
                        try:
                            dec.kill()
                        except OSError:
                            pass
                        return
            threading.Thread(target=watch, daemon=True).start()
        low(enc)
        err = []
        threading.Thread(target=lambda: err.extend(dec.stderr.read().decode("utf-8", "replace").splitlines()[-3:]),
                         daemon=True).start()
        self.connection.settimeout(PAUSE_MAX)
        try:
            self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, SNDBUF)
        except OSError:
            pass

        told_by = Fit()                 # (1.7: the Atari's K lines)
        fit_stop = threading.Event()
        held = [0.0]                    # seconds the Atari didn't read: the clock stopped
        sink = None
        token = secrets.randbits(32) if udp else 0

        def send(b):
            t = time.time()
            if sink:
                sink.write(b)
            else:
                # (a full send waits in steps, the request's stop looked at between them: 1.7's 32 KB send
                # buffer kept a session whose Atari had gone to another video waiting on its connection,
                # holding a place, and the next requests were refused, too many at once (ST:mono's jumps))
                mv = memoryview(b)
                while mv:
                    if stop is not None and stop.is_set():
                        raise OSError("another video asked for")
                    if not select.select([], [self.connection], [], 0.5)[1]:
                        continue
                    mv = mv[self.connection.send(mv):]
                sent[1] += len(b)
            sent[0] += len(b)
            t = time.time() - t
            if t >= HELD:
                held[0] += t

        self.send_response(200)
        self.send_header("Content-Type", "application/x-aera-video")
        self.send_header("Cache-Control", "no-cache")
        if udp:
            self.send_header("X-Video-UDP", "%08x" % token)
        self.send_header("X-Video-Fit", "1")    # (1.7: the Atari's K lines read)
        tr = tracks_of(info)
        if tr:
            # (1.7: the sound tracks there are, the one sent first: for the log now, a choice later)
            self.send_header("X-Video-Tracks", "; ".join(t.replace(";", ",") for t in tr)[:300].encode(
                "ascii", "replace").decode("ascii"))
        self.end_headers()
        if udp:
            self.wfile.flush()
            sink = UdpSink(udp_socket(Config.port), (self.client_address[0], udp), token,
                           kbs * 1024 if kbs else UDP_START, self.connection, self.wfile, threading.Event())
            sink.fit = told_by
            sink.also = stop
        else:
            threading.Thread(target=told_by.read, args=(self.connection, fit_stop), daemon=True).start()
        send(packet("H", struct.pack(">HHHHHHLLH", 1, FORMATS[fmt], pw, ph, int(round(fps * 100)),
                                     SOUNDS[snd[0]][0] if snd else 0, snd[1] if snd else 0, dur, len(title)) + title,
                    1 if tenc == "utf8" else 0))
        snd_frames = [0]                # the sound's frames sent

        def send_sound(upto, wait=False):
            """the sound's frames up to upto seconds from at: those ffmpeg has made (with wait,
            all of them, ffmpeg done), silence for a video without sound or past its sound's
            end; in packets of at most a quarter second, an even number of bytes"""
            if not snd:
                return
            kind, ffmt, ch, bpf, quiet = SOUNDS[snd[0]]
            rate = snd[1]
            want = int(upto * rate) - snd_frames[0]
            step = 2 // bpf if bpf < 2 else 1     # (frames, for an even number of bytes)
            if snd[0] in PACK12:
                step = 4 // ch                    # (whole groups of three bytes, an even number of them)
            if wait:
                aud_end.wait(10)
            while want >= step:
                n = min(want, rate // 4)
                n -= n % step
                with aud_lock:
                    have = len(aud) // bpf
                    if have < n and not aud_end.is_set():
                        n = have - have % step
                    if n <= 0:
                        return
                    take = min(n, have) * bpf
                    b = bytes(aud[:take])
                    del aud[:take]
                b += bytes([quiet]) * (n * bpf - len(b))
                if snd[0] in PACK12:
                    b = pack12(b)
                send(packet("A", struct.pack(">L", snd_frames[0] * 1000 // rate) + b))
                snd_frames[0] += n
                want -= n
        send(packet("W", struct.pack(">H", 0xFFFF) + b"Fetching the video"))
        self.wfile.flush()
        frame = pw * ph * 3
        base = BASE_THRESH.get(fmt, 8)
        thresh = base
        step, keep_acc = 0, 0.0         # STEPS' place; the frames kept, evenly
        lead_at = []                    # (time, seconds ahead of the picture) each half second
        step_at = top_since = None      # when it last stepped; since when it waits at its most ahead
        steps_log = []
        last_block = -1
        i = shown = late = 0
        start = None
        waited = [0.0, 0.0]             # seconds waiting on ffmpeg, and on the Atari: which was the limit
        why = "ended"
        try:
            while True:
                if stop is not None and stop.is_set():
                    why = "another video asked for"
                    break
                t0 = time.time()
                fr = read_exactly(dec.stdout, frame)
                if start is not None:
                    w = time.time() - t0
                    waited[0] += w
                    if w >= SOURCE_HELD:
                        held[0] += w    # (the source stood still: time the video waited, not frames to leave out)
                if len(fr) < frame:
                    break
                pts = i / fps
                i += 1
                now = time.time()
                if start is None:
                    start = now
                el = now - start - held[0]
                if pts - el > ahead:    # ahead: wait for its time
                    # (in steps, the request's stop looked at: a slow Atari's held clock made this wait
                    # seconds long, and a session the Atari had left kept its place, 1.7's ST:mono rows)
                    end_at = time.time() + pts - el - ahead
                    while time.time() < end_at and not (stop is not None and stop.is_set()):
                        time.sleep(min(0.2, max(0.0, end_at - time.time())))
                    if stop is not None and stop.is_set():
                        return "another video asked for, %d frames of %d" % (shown, i)
                    el = time.time() - start - held[0]
                send_sound(pts + 1 / fps)       # (the sound first: never left out, DESIGN.md 3.4)
                if el - pts > LATE + LEAD and shown:      # behind real time: left out
                    late += 1
                    continue
                # the stream fitted to the link (1.7): the time ahead of the picture watched; falling
                # under STEP_DOWN_LEAD, a step down (a higher threshold, then fewer frames, evenly);
                # STEP_UP_AFTER at the most ahead, a step up
                lead = pts - el
                if not lead_at or now - lead_at[-1][0] >= 0.5:
                    lead_at.append((now, lead, sent[0]))
                    del lead_at[:-8]
                    falling = len(lead_at) >= 4 and lead < lead_at[-4][1] - 0.1
                    # (kbs asked: over it the last 2 s is a step down too, under 0.6 of it at the most
                    # ahead a step up)
                    rate = ((sent[0] - lead_at[-4][2]) / (now - lead_at[-4][0]) / 1024
                            if len(lead_at) >= 4 and now > lead_at[-4][0] else 0)
                    if kbs and rate > kbs:
                        falling, lead = True, min(lead, STEP_DOWN_LEAD - 0.01)
                    told = told_by.now()
                    if told:
                        # (the Atari's own: its video ready, falling, under FIT_LOW a step down,
                        # under FIT_EMPTY one whatever; FIT_HIGH ready counts as the most ahead)
                        ready, rfall, _ = told
                        falling = (rfall and ready < FIT_LOW) or ready < FIT_EMPTY
                        lead = STEP_DOWN_LEAD - 0.01 if falling else ahead
                        if ready < FIT_HIGH:
                            lead = min(lead, ahead - 1)
                    if lead >= ahead - 0.3:
                        top_since = top_since or now
                    else:
                        top_since = None
                    if (shown and lead < STEP_DOWN_LEAD and falling and step < len(STEPS) - 1 and
                            (step_at is None or now - step_at >= STEP_EVERY)):
                        step, step_at = step + 1, now
                        steps_log.append("%.0f s: %d" % (pts, step))
                    elif step and top_since and now - top_since >= STEP_UP_AFTER and now - (step_at or 0) >= STEP_UP_AFTER:
                        step, step_at, top_since = step - 1, now, now
                        steps_log.append("%.0f s: %d" % (pts, step))
                    thresh = base + STEPS[step][0]
                keep_acc += STEPS[step][1]
                if keep_acc < 1 and shown:
                    continue
                keep_acc -= 1
                t0 = time.time()
                # (vq: the book cleared at each 5 s of the video, where the Atari keeps a picture)
                block = int((at + pts) // VQ_CLEAR_S)
                clear = vq and block != last_block
                last_block = block
                whole = bool(sink and sink.take_refresh())     # (udp: a frame lost too late: a whole picture)
                if stop is not None and sink and stop.is_set():
                    sink.stop.set()
                enc.stdin.write(b"F" + bytes([(1 if clear else 0) | (2 if whole else 0)]) +
                                struct.pack(">HL", int(thresh * 16), int(pts * 1000)) +
                                fr)
                enc.stdin.flush()
                while True:
                    p = read_packet(enc.stdout)
                    if p is None:
                        raise Refused(502, "the encoder stopped")
                    send(packet(p[0], p[2], p[1]))
                    if p[0] in ("V", "Q"):
                        break
                self.wfile.flush()
                waited[1] += time.time() - t0
                shown += 1
            if stop is not None and stop.is_set():
                return "another video asked for, %d frames of %d" % (shown, i)
            dec.wait(timeout=5)
            if shown and dec.returncode not in (0, None) and not (stop is not None and stop.is_set()):
                # (1.7: ffmpeg stopped mid-video, the site's refusal past the relay's fresh addresses or its
                # connection gone: said, in the log and to the Atari, not "the end")
                e = re.sub(r"\w+://\S+", "the source", err[-1]) if err else "exit %d" % dec.returncode
                aeragate.say("videogate: ffmpeg stopped: %s" % e[:100])     # (no address in the log)
                send(packet("E", struct.pack(">H", 1) + ("The video stopped at the site: %s" % e[:60]).encode(
                    "latin-1", "replace")))
                why = "ffmpeg stopped: " + e[:60]
            elif not shown:
                e = err[-1] if err else "nothing came"
                send(packet("E", struct.pack(">H", 1) + ("The video can't be played: %s" % e[:80]).encode("latin-1", "replace")))
                why = "failed: " + e[:60]
            else:
                send_sound(i / fps, wait=True)  # (the sound to the last frame's end)
                send(packet("E", struct.pack(">H", 0) + b"The end"))
            self.wfile.flush()
            if sink:
                sink.finish()
            # (1.7: the Atari's K and R lines come on this connection; closed with some of them unread,
            # the kernel resets it, and the stream's last bytes still in the send buffer never reach the
            # Atari: its video stood a moment before its end, ST:mono's rows. Our side shut, what comes
            # read and dropped until the Atari closes, or 10 s)
            fit_stop.set()
            if sink:
                sink.stop.set()
            try:
                self.connection.shutdown(socket.SHUT_WR)
                end_at = time.time() + 10
                while time.time() < end_at:
                    if select.select([self.connection], [], [], 0.5)[0] and not self.connection.recv(4096):
                        break
            except OSError:
                pass
        except (OSError, socket.timeout):
            why = "another video asked for" if stop is not None and stop.is_set() else "the Atari closed it"
        except Refused as e:
            why = e.words
            try:
                send(packet("E", struct.pack(">H", 1) + e.words.encode("latin-1", "replace")))
            except OSError:
                pass
        finally:
            fit_stop.set()
            if sink:
                sink.stop.set()
                sent[1] += sink.wire
                aeragate.say("videogate: %s by UDP: %d datagrams, %d sent again, %d lost said, %d KB/s at the end, "
                             "%d KB/s the most sent in a second%s" %
                             (self.client_address[0], sink.datagrams, sink.again, sink.lost_said, sink.rate // 1024,
                              sink.most // 1024,
                              ", then TCP" if sink.tcp_from is not None else ""))
            for p in (dec, enc):
                try:
                    p.kill()
                except OSError:
                    pass
                p.wait()
            for f in (dec.stdout, enc.stdin, enc.stdout):
                try:
                    f.close()
                except OSError:
                    pass
            if palfile:
                try:
                    os.unlink(palfile)
                except OSError:
                    pass
        rode = [n for n in (Config.relay.drop(u) for u in relayed) if n] if Config.relay else []
        if rode:
            why += " (the site: %s)" % "; ".join(rode)
        # frames left out behind real time, and where the time went: a slow Gateway (ffmpeg's decoding,
        # its load) or the Atari's reading (the network and the Atari)
        stepped = (", stepped to %d (%s)" % (step, ", ".join(steps_log[-6:]))) if steps_log else ""
        if late:
            try:
                load = " %.1f" % os.getloadavg()[0]
            except OSError:
                load = ""
            return "%s, %d frames of %d; %d left out late, %d s waiting on ffmpeg (the Gateway's load%s), %d s on aeravid " \
                   "and the Atari%s" % (why, shown, i, late, waited[0], load, waited[1], stepped)
        return "%s, %d frames of %d%s" % (why, shown, i, stepped)


def parser():
    p = argparse.ArgumentParser(description="video for EVideo through the Gateway")
    p.add_argument("--bind", default="0.0.0.0")
    p.add_argument("--port", type=int, default=8780)
    p.add_argument("--allow", action="append", default=[], help="the Atari's address (again for more)")
    p.add_argument("--allow-local", action="store_true", help="videos on the home network too")
    p.add_argument("--yt-dlp", dest="ytdlp", help="yt-dlp (default /opt/videogate/bin/yt-dlp, else the PATH's)")
    p.add_argument("--ffmpeg", default="ffmpeg")
    p.add_argument("--aeravid", default=os.path.join(HERE, "aeravid"))
    p.add_argument("--jobs", type=int, default=2, help="videos at once")
    p.add_argument("--memory-mb", type=int, default=512, help="ffmpeg's memory")
    p.add_argument("--timeout", type=int, default=30, help="seconds a site may take to answer")
    p.add_argument("--jellyfin-port", type=int, default=8096, help="Jellyfin's port on this computer's loopback")
    p.add_argument("-v", "--verbose", action="store_true")
    return p


def main(argv=None):
    a = parser().parse_args(argv)
    Config.allow, Config.allow_local = a.allow, a.allow_local
    yt = a.ytdlp or ("/opt/videogate/bin/yt-dlp" if os.path.exists("/opt/videogate/bin/yt-dlp") else "yt-dlp")
    Config.ytdlp = shutil.which(yt) or yt
    Config.ffmpeg = shutil.which(a.ffmpeg) or a.ffmpeg
    Config.aeravid = a.aeravid
    Config.jobs = threading.BoundedSemaphore(max(1, a.jobs))
    Config.memory = a.memory_mb << 20
    Config.timeout = a.timeout
    Config.verbose = a.verbose
    Config.jf_port = a.jellyfin_port
    Config.proxy = CheckedProxy(a.allow_local)
    Config.relay = Relay()
    srv = ThreadingHTTPServer((a.bind, a.port), Handler)
    Config.bind, Config.port = a.bind, srv.server_address[1]
    srv.daemon_threads = True
    aeragate.say("videogate %s listening on %s:%d" % (VERSION, a.bind, a.port))
    if not os.access(Config.aeravid, os.X_OK):
        aeragate.say("videogate: no aeravid at %s: build it from aeravid.c" % Config.aeravid)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
