#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""webgate - the Gateway's service for EWeb on the Atari.

EWeb on a Falcon makes its own secure connections (TLS 1.2, the curves on
the DSP); the ST edition, EWEBST.PRG, can't, and some sites take TLS 1.3
only. So EWeb, when its gateway is set, sends every request to the Pi in
plain HTTP on your home network, in proxy form:

    GET https://en.wikipedia.org/wiki/Atari_ST HTTP/1.1

and webgate makes the request, checks the server's certificate (TLS 1.2
or 1.3) and hands the answer back as it comes:

  - the server's own compression (gzip, deflate) is passed through as it
    is, and only those are asked for: less to carry over a serial line,
    and EWeb unpacks them;
  - a long answer is passed on a piece at a time (chunked when its length
    isn't known), so a download needn't fit in the Pi's memory either;
  - redirects, cookies and error pages go back as they came: EWeb follows
    them and keeps the cookies itself;
  - X-Gateway-TLS says how the Pi reached the server ("TLS 1.3,
    TLS_AES_128_GCM_SHA256"), for EWeb's info line;
  - one connection per server is kept open and reused;
  - a picture asked for with "X-Gateway-Picture: fit=WIDTH" (EWeb's
    width for the page, in pixels) is decoded here when it is wider than
    that or of a kind the Atari can't read (WebP, AVIF, TIFF, BMP...), and
    sent as a baseline JPEG no wider (a PNG of 256 colours when it has
    transparency or was a GIF or a palette PNG), its own size written in
    it ("webgate natural WxH": a JPEG's comment, a PNG's tEXt) so that the
    page is laid out as with the original. A megabyte of photo becomes a
    few dozen kilobytes, and the Atari decodes it at its size. deep=1: a
    true-colour Atari; a picture made smaller keeps all its colours (a PNG
    not cut to 256, a JPEG of quality 90). Needs
    Pillow (python3-pil); without it pictures pass as they came.
  - a picture asked for with pens ("X-Gateway-Picture: fit=608;
    size=400x300; pens=16; pal=CRC; ed=lj") comes as the Atari's screen
    shows it: the screen's own pens, made here by aerapens (AERA-Atari's
    common/tools/pens: the Atari's own decoder, scaler and dither, so the
    same pens to the bit; ed=lj as EWEB.PRG decodes, tj as EWEBST.PRG),
    as application/x-aera-pens. The colours are EWeb's, sent once to
    http://webgate/palette (2 to 256 of them, R G B bytes; webgate keeps
    the last 16 by their CRC-32); a request naming colours webgate hasn't
    got is answered 409 with "X-Gateway-Palette: need" before anything is
    fetched. A kind the Atari can't read, or a photo its EXIF says is
    turned, is made a PNG first (upright, nothing lost) and then pens.
    aerapens answers on a socket (--pens-socket, /run/webgate-pens.sock:
    systemd starts one a connection, as its own user, with little memory
    and time); X-Gateway-Pens names it ("aerapens COMMON BUILD"), and the
    log says which once. Without it, or when it fails or is too slow, the
    picture comes as above. soft=N (1 to 15; EWeb, decided 22 Nov 2026) asks
    for the softer dither, N sixteenths of each pixel's error passed on
    (common's pic_pal_soft, the request's byte 7), and the answer says
    "X-Gateway-Soft: N"; without it, the whole dither, Floyd-Steinberg.
  - a page's pictures made ahead: EWeb POSTs http://webgate/prefetch, a
    line a picture, "URL<TAB>X-Gateway-Picture<TAB>Cookie" (the cookie
    may be left out), the window's first, after "Referer: " and "Accept: "
    lines for all of them (webgate answers 204 and X-Gateway-Prefetch:
    the number taken; 409 and "X-Gateway-Palette: need" when one names
    colours it hasn't got). webgate fetches and makes them four at a time
    (Prefetch), each as the request will ask for it, and answers that
    request (the address in proxy form and its X-Gateway-Picture alike,
    no If-None-Match or If-Modified-Since) with what was made, once,
    waiting for it if it is being made: a page's pictures come in about
    the time of the slowest four, not one after another. What isn't asked
    for in three minutes goes, 48 MB at most are kept, and the Atari's
    next list drops what of its last hasn't begun.
  - a script asked for with "X-Gateway-Script: TAG" (EWeb's QuickJS's
    bytecode tag) comes compiled, when aerajsc (EWeb's tools/jsc, built
    from EWeb's own QuickJS) has the same tag: QuickJS's bytecode, which
    EWeb reads in a twentieth of the time compiling it takes the 68030,
    as application/x-eweb-qjs with X-Gateway-Script: TAG (EWeb asks for
    them once it has seen http://webgate/scripts answer "aerajsc TAG";
    a server's own X-Gateway- headers never pass), the server's
    other headers (its ETag and dates: EWeb keeps it and asks again with
    them) as they came. aerajsc answers on a socket (--js-socket,
    /run/webgate-js.sock: systemd starts one a connection, as its own
    user, with little memory and time). Without it, with another tag, or
    when the script doesn't compile, the script comes as it came (EWeb
    compiles it itself). The server is asked for it unpacked.

Translation (decided 8 Nov 2026; AERA-Atari standards/TRANSLATION-SERVICE.md):
a GET with "X-Gateway-Translate: to=CODE" whose answer is a document
(text/html, application/xhtml+xml or text/plain, 200) comes translated
into CODE by translategate on this machine (its local socket: the text
goes nowhere else): the text shown, the title, img alt, placeholders,
button labels and title attributes; tags, links, forms, scripts,
styles, code, URLs and numbers as they were; <html lang dir> for CODE.
It comes in UTF-8, with X-Translate-From: the language it was in, and
Cache-Control: no-store (EWeb keeps it in memory only). Already in CODE:
as it came, with X-Translate-Same: 1. At most the first 64 KB of text,
in 90 s; the rest as it was, and X-Translate-Partial: 64K (or the KB
done when the time ran out first). A refusal (no such pair, the service
busy or not there, a page over 4 MB) sends the page as it came, with
X-Translate-Refused: STATUS why. The server is asked for it unpacked and
whole (no If-None-Match or If-Modified-Since); the header goes no
further than webgate. EWeb sends it only to a webgate whose answer to
GET http://webgate/ carries X-Gateway-Translate: 1. Pages through the browser aren't translated.

Snapshots (--browser): a GET with "X-Gateway-Snapshot: 1" is opened in an
ordinary Chromium on the Pi (its own profile: your logins stay there), and
once the page has settled after its scripts ran, its extension
(webgate-ext/) sends the page back as plain HTML: no scripts, each canvas
as a picture, the fields as filled, a <base> so EWeb fetches the
stylesheets and pictures through webgate as usual. X-Gateway-Snapshot-URL
says where the browser ended up. The extension talks to webgate on
127.0.0.1:8281 only. One page at a time: the browser has one tab. The
proxy's rules hold for the browser too: webgate gives it only http and
https addresses outside the home network (unless --allow-local), and the
extension blocks every request into the home network that its address
shows (addresses, single names, .local and the like), so that a link
followed in live view can't lead there either.

Cloudflare's check (--browser): a site behind Cloudflare may answer a
browser it doesn't know with its check, "Just a moment...", a script
for the big browsers that must pass before the site lets it in, which
EWeb can't run (a 403 or 503 with "cf-mitigated: challenge"). The Pi's
browser is used only when EWeb asks for it, with "X-Gateway-Snapshot: 1"
(decided 29 Nov 2026: View > Through the Gateway's browser, ticked):
without it, the check comes to EWeb as it came, its cf-mitigated kept,
and EWeb says how to go through the browser. With it, the page is a
snapshot as above, the browser passing the check by itself (webgate-ext
waits for the page it goes on to); a check that wants a click comes as
a 403 with the browser's page, "cf-mitigated: challenge" and
"X-Gateway-Check: click" (live view, below, ticks it); a browser that
didn't get through in time, as a 504 with "X-Gateway-Check: failed".
Nothing of the browser's pass leaves it (no cookie, no User-Agent:
EWeb's design rules that out).
A picture the check keeps from webgate, on the host the browser's tab
shows (a forum's avatars, 12 Dec 2026), is fetched by the tab's page,
same-origin (webgate-ext), the pass staying in the browser: only a
picture comes back, made as any picture; else the check as it came.

EWeb's cookies (--browser, decided 2 Dec 2026): a snapshot request's
Cookie header (EWeb's cookies for that address) goes to the browser with
the address, and webgate-ext sets each pair for the page's host before
it opens it, so a site EWeb is logged in to is logged in there too; as
session cookies, taken out again once the snapshot is sent: none stays
in the browser. One by the name of a cookie the browser already has for
that address is left out (its own is never replaced).
Cloudflare's own (cf_clearance, __cf_bm, __cflb, cf_chl_*) are left
out: the browser passes the check itself. Nothing of the browser's
cookies comes back to EWeb, and no cookie is logged.

A form through the browser (--browser, decided 2 Dec 2026): a POST with
"X-Gateway-Snapshot: 1", application/x-www-form-urlencoded and a Referer
goes to the browser as the address, the form's fields (name and value,
in order) and the page it is on. webgate-ext opens that page if it isn't
the one shown, sends the fields from it as a form of its own would (so
the site's own checks see its page), and the page after it comes back as
a snapshot. The cookies the site sets then (a login) stay in the
browser; a cookie of EWeb's the site has changed is the site's. Any
other POST goes the plain way. Nothing of the form is logged.

Presses in a snapshot (--browser; EWeb's protocol, decided 7 Dec 2026,
EWeb's docs/DESIGN.md): a snapshot names the page as it stands in the
browser's tab (X-Gateway-Press-Page), and marks each element the page's
scripts take a press of (data-gw-press=N: a menu's button, a tab, Quick
links). EWeb POSTs http://webgate/press, page=TOKEN&el=N, with its
cookies for the page's site (handed to the browser as for a page, and
taken out after); webgate-ext clicks the element in the tab, waits for
the page to be quiet, and webgate answers with what changed
(application/x-gateway-changes: "EWEB-CHANGES 1", then for each part a
line "R PATH TAG BYTES" and its HTML, cleaned as a snapshot is), with
"GO URL" when the press went to another page (its snapshot kept for that
Atari's next snapshot request of URL, 60 s at most), 409 when the tab is
on another page, 404 when there is no such element or nothing changed.
The log names the host and the outcome, never the page, the element or
what changed.

Live view (--browser), for what a snapshot can't do (a CAPTCHA, a login
made by scripts): EWeb opens http://webgate/live (webgate keeps the name
for itself), a page with a picture of the browser's screen as a picture
button, a field to type into and buttons for keys. A click on the picture
is a real click on the Pi's screen (xdotool, in the browser's X display:
the browser runs full screen there), typing real typing; then the page
comes again with a new picture. EWeb gives its page's size with the
first /live (w=W&h=H, in pixels): the picture is then the browser's
view at 1:1, as wide as EWeb's page and three of its screens tall
(webgate-ext sizes the browser's window to it), so EWeb scrolls through
it itself and asks for a new picture only after a click or past its
third screen (decided 30 Oct 2026). Without them, the view is 1024x768,
made 608 pixels wide. The picture button has its height too, and the
picture honours X-Gateway-Picture: asked as pens, it comes as the
Atari's pens, made by aerapens, as any other picture does. http://webgate/live?url=ADDRESS opens
ADDRESS first (https:// when it has no scheme), as the page's Go to
field does; until the browser has opened a page, the page says so and
shows no picture (the extension can't take one of a blank tab). "As a
page" ends with a snapshot of what is shown.

A request that can't be made is answered 502 (403 for the home network,
504 for a server that is too slow) with a line starting "webgate:", which
EWeb shows on its "can't open" page.

Only standard Python 3 is needed, and aeragate.py next to it.
`aera-gateway install web` sets it up as a service.

    webgate.py [--port 8280] [--allow 192.168.1.60] [--allow-local] [--cafile F] [--pens-socket P] [-v]
"""

import argparse
import base64
import binascii
import codecs
import gzip
import html
import http.client
import io
import json
import os
import re
import select
import socket
import ssl
import subprocess
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, parse_qsl, urlsplit, urlunsplit

import aeragate
import translateclient

VERSION = "1.0"

HOP_BY_HOP = {
    "connection", "keep-alive", "proxy-connection", "proxy-authorization",
    "proxy-authenticate", "te", "trailer", "transfer-encoding", "upgrade",
    "host", "content-length", "accept-encoding",
}


def theirs(name, skip=HOP_BY_HOP):
    """a server's header passed on to the Atari: not a hop's, and not one of
    webgate's own (X-Gateway-...), which only webgate may say: EWeb runs
    a script's compiled code only with webgate's X-Gateway-Script"""
    n = name.lower()
    return n not in skip and not n.startswith("x-gateway-")

PIECE = 65536
TAB_FETCH_MAX = 8 << 20     # a picture the browser's tab fetches past Cloudflare's check, at most
TAB_FETCH_WAIT = 20         # seconds webgate waits for it
PICTURE_MAX = 40 << 20  # the most of a picture's file webgate takes in to make smaller
PICTURE_PIXELS = 40_000_000     # and the most pixels it unpacks: a few kilobytes can claim gigabytes
PALETTES_KEPT = 16              # the Ataris' colours kept for pens, the oldest dropped
PENS_TIME = 6                   # seconds aerapens may take (its unit stops it after 5)
PENS_ANSWER_MAX = 6 << 20       # the most of its answer read: 4 megapixels of pens and a mask
PENS_SEEN = [None]              # the aerapens last logged ("aerapens COMMON BUILD")
SCRIPT_MAX = 4 << 20            # the most of a script webgate has compiled (aerajsc's SOURCE_MAX)
JS_TIME = 8                     # seconds aerajsc may take (it stops compiling after 5)
JS_ANSWER_MAX = 16 << 20        # the most of its answer read
JS_SEEN = [None]                # the aerajsc last logged ("aerajsc TAG")
PREFETCH_AT_ONCE = 4            # a page's pictures made ahead at a time
PREFETCH_KEEP = 180             # seconds one is kept for the Atari to ask for
PREFETCH_BYTES = 48 << 20       # what they may take in all
PREFETCH_ITEMS = 100            # the most of a list
PREFETCH_PLAIN_MAX = 1 << 20    # the most of an answer that isn't a picture made that is kept
TRANSLATE_PAGE_MAX = 4 << 20    # the most of a page webgate translates
TRANSLATE_TEXT = 64 << 10       # the most of its text translated (EWeb's proposal, decided 8 Nov 2026)
TRANSLATE_SECONDS = 90          # and the time for it
TRANSLATE_TYPES = ("text/html", "application/xhtml+xml", "text/plain")
RTL = {"he", "ar", "fa", "ur", "yi", "ps", "dv"}


# ------------------------------------------------------------ translation

def translate_want(value):
    """X-Gateway-Translate: to=CODE -> (CODE, None), or (None, why)"""
    m = re.fullmatch(r"\s*to=([a-z]{2,3})\s*", value or "")
    return (m.group(1), None) if m else (None, "webgate: X-Gateway-Translate: %s?" % (value or "").strip()[:12])


KEEP_TEXT = {"script", "style", "textarea", "code", "pre", "kbd", "samp", "var", "svg", "math", "template"}
RAW_TEXT = {"script", "style", "textarea", "title", "xmp", "plaintext"}    # no tags inside
TAG = re.compile(r"<(/?)([A-Za-z][A-Za-z0-9:-]*)((?:\s+[^\s\"'>/=]+(?:\s*=\s*(?:\"[^\"]*\"|'[^']*'|[^\s\"'>]+))?)*)"
                 r"\s*(/?)>")
ATTR = re.compile(r"([^\s\"'>/=]+)(?:(\s*=\s*)(\"[^\"]*\"|'[^']*'|[^\s\"'>]+))?")
WORDS = re.compile(r"[^\W\d_]")
CHARSET = re.compile(rb"""<meta[^>]+charset\s*=\s*["']?\s*([A-Za-z0-9_.:-]+)""", re.I)


def page_text(data, ctype):
    """a document's text (str), from its bytes and its Content-Type"""
    m = re.search(r"charset\s*=\s*[\"']?([A-Za-z0-9_.:-]+)", ctype or "", re.I)
    name = m.group(1) if m else None
    if not name and "html" in (ctype or ""):
        m = CHARSET.search(data[:4096])
        name = m.group(1).decode("ascii") if m else None
    try:
        name = codecs.lookup(name).name if name else None
    except LookupError:
        name = None
    if name:
        return data.decode(name, "replace")
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("cp1252", "replace")


class Slots:
    """the text of a document to be translated, in order, each with where
    it goes back"""

    def __init__(self):
        self.out = []           # the document, a piece at a time
        self.slots = []         # (index in out, the text, before, after, in an attribute)

    def raw(self, piece):
        self.out.append(piece)

    def text(self, raw, attr=False):
        """raw (HTML-escaped) text: kept for translation if it has words"""
        t = html.unescape(raw)
        if not WORDS.search(t):
            self.out.append(raw)
            return
        before, after = re.match(r"\s*", raw).group(), re.search(r"\s*$", raw).group()
        self.slots.append((len(self.out), " ".join(t.split()), before, after, attr))
        self.out.append(raw)

    def put(self, got):
        """the translations, in order (as many as were done)"""
        for (i, _, before, after, attr), t in zip(self.slots, got):
            self.out[i] = html.escape(t, quote=True) if attr else before + html.escape(t, quote=False) + after

    def parts(self):
        return [t for _, t, _, _, _ in self.slots]


def html_slots(doc, to):
    """a page's Slots: the text shown, the title, alt, placeholder, title and
    button labels; <html lang dir> for to, the charset UTF-8. An element
    marked translate="no" (HTML's attribute) is kept as it is, as EWeb's
    Direct path keeps it"""
    sl = Slots()
    i, n, keep, seen_html, look = 0, len(doc), 0, False, 0
    no = []                             # the translate="no" elements open: [name, depth]
    while i < n:
        j = doc.find("<", max(i, look))
        if j < 0:
            j = n
        if j < n and not (doc.startswith(("<!", "<?"), j) or TAG.match(doc, j)):
            look = j + 1                # (a "<" that is text: the text goes on)
            continue
        if j > i:
            (sl.raw if keep else sl.text)(doc[i:j])
        if j >= n:
            break
        if doc.startswith("<!--", j):
            k = doc.find("-->", j + 4)
            k = n if k < 0 else k + 3
            sl.raw(doc[j:k])
            i = k
            continue
        if doc.startswith(("<!", "<?"), j):
            k = doc.find(">", j)
            k = n if k < 0 else k + 1
            sl.raw(doc[j:k])
            i = k
            continue
        m = TAG.match(doc, j)
        end, name, attrs, _ = m.groups()
        low = name.lower()
        i = m.end()
        if end:
            sl.raw(m.group())
            if no and no[-1][0] == low:
                no[-1][1] -= 1
                if not no[-1][1]:
                    no.pop()
                    keep -= 1
            elif low in KEEP_TEXT and low not in RAW_TEXT and keep:
                keep -= 1
            continue
        if low == "html":
            seen_html = True
            attrs = ATTR.sub(lambda a: "" if a.group(1).lower() in ("lang", "dir") else a.group(), attrs).rstrip()
            sl.raw("<%s%s lang=\"%s\" dir=\"%s\">" % (name, attrs, to, "rtl" if to in RTL else "ltr"))
            continue
        if no and no[-1][0] == low and not m.group(4):
            no[-1][1] += 1
        elif not m.group(4) and low not in VOID and translate_no(attrs):
            no.append([low, 1])
            keep += 1
            tag_attrs(sl, m, low, keep)
            continue
        tag_attrs(sl, m, low, keep or translate_no(attrs))
        if low in RAW_TEXT:
            k = re.compile(r"</%s\s*>" % low, re.I).search(doc, i)
            k = k.start() if k else n
            if low == "title" and not keep:
                sl.text(doc[i:k])
            else:
                sl.raw(doc[i:k])
            i = k
            continue
        if low in KEEP_TEXT and not m.group(4):
            keep += 1
    if not seen_html and sl.slots:
        sl.out.insert(0, "<html lang=\"%s\" dir=\"%s\">" % (to, "rtl" if to in RTL else "ltr"))
        sl.slots = [(k + 1,) + tuple(rest) for k, *rest in sl.slots]
    return sl


VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"}


def translate_no(attrs):
    return any(a.group(1).lower() == "translate" and (a.group(3) or "").strip("\"'").strip().lower() == "no"
               for a in ATTR.finditer(attrs))


def tag_attrs(sl, m, low, keep):
    """a start tag: its words (alt, placeholder, title, button labels) for
    translation, a meta's charset made UTF-8"""
    start, attrs, close = m.start(3) - m.start(), m.group(3), m.group()[m.end(3) - m.start():]
    head = m.group()[:start]
    found = {a.group(1).lower(): a for a in ATTR.finditer(attrs)}
    words = {"alt", "placeholder", "title", "aria-label"}
    if low == "input" and found.get("type") and \
            found["type"].group(3).strip("\"'").lower() in ("submit", "button", "reset"):
        words.add("value")
    pos = 0
    for a in ATTR.finditer(attrs):
        k, v = a.group(1).lower(), a.group(3)
        if not v:
            continue
        if low == "meta" and k == "charset":
            sl.raw(head + attrs[pos:a.start(3)])
            sl.raw('"utf-8"')
            head, pos = "", a.end(3)
        elif low == "meta" and k == "content" and "charset" in v.lower():
            sl.raw(head + attrs[pos:a.start(3)])
            sl.raw(re.sub(r"(?i)charset\s*=\s*[A-Za-z0-9_.:-]+", "charset=utf-8", v))
            head, pos = "", a.end(3)
        elif k in words and not keep:
            q = v[0] if v[0] in "\"'" else ""
            sl.raw(head + attrs[pos:a.start(3)] + '"')
            sl.text(v[1:-1] if q else v, attr=True)
            sl.raw('"')
            head, pos = "", a.end(3)
    sl.raw(head + attrs[pos:] + close)


def text_slots(doc):
    """a plain text's Slots: its paragraphs"""
    sl = Slots()
    for k, piece in enumerate(re.split(r"(\n[ \t\r]*\n\s*)", doc)):
        if k % 2 or not WORDS.search(piece):
            sl.raw(piece)
        else:
            sl.slots.append((len(sl.out), piece.strip(), re.match(r"\s*", piece).group(),
                             re.search(r"\s*$", piece).group(), None))
            sl.out.append(piece)
    return sl


def translate_page(data, ctype, to, stop=lambda: False, sock=None):
    """a document translated: (the bytes in UTF-8, the language it was in,
    same, the KB done when not all of it was, else None); Refused,
    Unreachable as translateclient raises them"""
    doc = page_text(data, ctype)
    sl = text_slots(doc) if ctype.startswith("text/plain") else html_slots(doc, to)
    parts, size, cut = sl.parts(), 0, None
    for k, p in enumerate(parts):
        size += len(p.encode("utf-8"))
        if size > TRANSLATE_TEXT:
            parts, cut = parts[:k], "64K"
            break
    if not parts:
        return None, None, True, None
    got, used, done = translateclient.translate_parts(parts, to, seconds=TRANSLATE_SECONDS,
                                                      sock=sock or Config.translate_socket, stop=stop)
    if used == to:
        return None, used, True, None
    if done < len(parts):
        cut = "%dK" % max(1, -(-sum(len(p.encode("utf-8")) for p in parts[:done]) // 1024))
    if ctype.startswith("text/plain"):
        for (i, _, before, after, _), t in zip(sl.slots, got):
            sl.out[i] = before + t + after
    else:
        sl.put(got)
    return "".join(sl.out).encode("utf-8"), used, False, cut


def gone(sock):
    """has the Atari closed its connection? (it sends nothing while waiting)"""
    try:
        r, _, _ = select.select([sock], [], [], 0)
        return bool(r) and sock.recv(1, socket.MSG_PEEK) == b""
    except (OSError, ValueError):
        return True


class Palettes:
    """the colours EWeb sent (http://webgate/palette), by their CRC-32"""

    def __init__(self):
        self.lock = threading.Lock()
        self.kept = {}          # crc -> R G B bytes, oldest first

    def put(self, rgb):
        crc = zlib.crc32(rgb) & 0xFFFFFFFF
        with self.lock:
            self.kept.pop(crc, None)
            self.kept[crc] = rgb
            while len(self.kept) > PALETTES_KEPT:
                del self.kept[next(iter(self.kept))]
        return crc

    def get(self, crc):
        with self.lock:
            return self.kept.get(crc)


PALETTES = Palettes()


def pens_input(data):
    """data as aerapens takes it: a JPEG, PNG or GIF as it came; another
    kind Pillow reads, or a photo its EXIF says is turned, as a PNG
    (upright, nothing lost); None when it can't be had"""
    try:
        from PIL import Image, ImageOps
    except ImportError:
        return data
    try:
        im = Image.open(io.BytesIO(data))
        fmt, (w, h) = im.format, im.size
        if w * h > PICTURE_PIXELS:
            return None
        turned = fmt in ("JPEG", "WEBP", "TIFF", "MPO") and \
            (im.getexif() or {}).get(0x0112, 1) in (2, 3, 4, 5, 6, 7, 8)
        if fmt in ("JPEG", "PNG", "GIF") and not turned:
            return data
        im = ImageOps.exif_transpose(im)
        alpha = im.mode in ("RGBA", "LA", "PA") or "transparency" in im.info
        out = io.BytesIO()
        im.convert("RGBA" if alpha else "RGB").save(out, "PNG", compress_level=1)
        return out.getvalue()
    except Exception:       # Pillow's errors for what isn't a picture it reads are many kinds
        return data


def sock_ask(path, request, wait, most):
    """the answer to request of the tool behind the socket at path
    (systemd starts one a connection), or None (no socket, an error, too
    slow, too long)"""
    if not path or not os.path.exists(path):
        return None
    deadline = time.monotonic() + wait
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(wait)
            s.connect(path)
            s.sendall(request)
            s.shutdown(socket.SHUT_WR)
            parts, size = [], 0
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    return None
                s.settimeout(left)
                b = s.recv(65536)
                if not b:
                    break
                parts.append(b)
                size += len(b)
                if size > most:
                    return None
            return b"".join(parts)
    except OSError:
        return None


def js_ask(source):
    """aerajsc's answer for source (b"": which it is): ("aerajsc TAG",
    the rest) or None"""
    a = sock_ask(Config.js_socket, b"EWJQ\1" + len(source).to_bytes(4, "big") + source, JS_TIME, JS_ANSWER_MAX)
    line, nl, rest = (a or b"").partition(b"\n")
    if not nl or not line.startswith(b"aerajsc ") or len(line) > 200:
        return None
    return line.decode("ascii", "replace"), rest


def js_which():
    """which aerajsc answers on the socket ("aerajsc TAG"), or None"""
    got = js_ask(b"")
    return got[0] if got else None


def compile_script(source, tag):
    """source compiled by aerajsc for tag (EWeb's X-Gateway-Script):
    (bytes, what was done) or (None, why not)"""
    if len(source) > SCRIPT_MAX:
        return None, "too big to compile"
    got = js_ask(source)
    if got is None:
        return None, "not compiled: no aerajsc"
    which, out = got
    if which != JS_SEEN[0]:
        JS_SEEN[0] = which
        aeragate.say("webgate: scripts compiled by %s" % which)
    if which.split(" ", 1)[1] != tag:
        return None, "not compiled: EWeb's QuickJS is %s" % tag
    head = ("EWQJS %s\n" % tag).encode()
    if not out.startswith(head):
        return None, "not compiled"     # (aerajsc's "error ...": a script QuickJS can't compile)
    return out, "compiled, %d KB to %d KB" % ((len(source) + 1023) // 1024, (len(out) + 1023) // 1024)


def pens_ask(request):
    """aerapens' answer to request, over its socket (Config.pens_socket:
    systemd starts one aerapens a connection, with little memory and
    time), or None (no socket, an error, too slow, too long)"""
    return sock_ask(Config.pens_socket, request, PENS_TIME, PENS_ANSWER_MAX)


def pens_request(ed, n, w, h, rgb=b"", data=b"", soft=0):
    """aerapens' request (AERA-Atari, common/tools/pens/aerapens.c): ed
    "l" (EWEB.PRG's decoders), "t" (EWEBST.PRG's) or "v" (which it is);
    soft, byte 7: the dither's share of each pixel's error in sixteenths
    (pic_pal_soft, 1 to 15; 0 the whole of it, Floyd-Steinberg; AERA-Atari
    e6d2e16)"""
    return (b"AEPQ\1" + ed.encode() + bytes([n - 1 if n else 0, soft]) + w.to_bytes(2, "big") +
            h.to_bytes(2, "big") + len(data).to_bytes(4, "big") + rgb + data)


def pens_line(answer):
    """the answer's first line, "aerapens COMMON BUILD", and the rest; or None"""
    line, nl, rest = answer.partition(b"\n")
    if not nl or not line.startswith(b"aerapens ") or len(line) > 200:
        return None
    return line.decode("ascii", "replace"), rest


def pens_which():
    """which aerapens answers on the socket ("aerapens COMMON BUILD"), or None"""
    a = pens_ask(pens_request("v", 0, 1, 0))
    got = pens_line(a) if a else None
    return got[0] if got else None


def make_pens(data, want):
    """data (a picture's file) as the Atari's pens (aerapens), for want
    (picture_ask's): (bytes, what was done, "aerapens COMMON BUILD") or None"""
    rgb = PALETTES.get(want["pal"])
    if rgb is None or len(rgb) // 3 != want["pens"]:
        return None
    data = pens_input(data)
    if data is None:
        return None
    w, h = want["size"] or (want["fit"], 0)
    a = pens_ask(pens_request("l" if want["ed"] == "lj" else "t", want["pens"], w, h, rgb, data, want["soft"]))
    got = pens_line(a) if a else None
    if got is None:
        return None
    which, out = got
    if len(out) < 20 or out[:4] != b"EWPN":
        return None
    pw, ph = int.from_bytes(out[8:10], "big"), int.from_bytes(out[10:12], "big")
    depth, mask = out[5], out[6] & 1
    if depth not in (1, 2, 4, 8) or len(out) != 20 + ph * ((pw * depth + 7) // 8 + (mask and (pw + 7) // 8)):
        return None
    if which != PENS_SEEN[0]:
        PENS_SEEN[0] = which
        aeragate.say("webgate: pictures as pens by %s" % which)
    return out, "pens %dx%d, %d bits%s, natural %dx%d" % (
        pw, ph, depth, ", a mask" if mask else "", int.from_bytes(out[12:14], "big"),
        int.from_bytes(out[14:16], "big")), which


def make_picture(data, fit, deep=False):
    """data (a picture's file) made for a page fit pixels wide: (bytes,
    content type, what was done) or None to send it as it came (no Pillow,
    not a picture, too many pixels, or a JPEG, PNG or GIF the page can show
    as it is). deep: the Atari shows true colour (X-Gateway-Picture's
    deep=1), so a picture with transparency or few colours stays a PNG of
    all its colours (not 256) and a JPEG is written at quality 90"""
    try:
        from PIL import Image, ImageOps, PngImagePlugin
    except ImportError:
        return None
    try:
        im = Image.open(io.BytesIO(data))
        fmt, (w, h) = im.format, im.size
        if fmt in ("JPEG", "PNG", "GIF") and w <= fit or w * h > PICTURE_PIXELS:
            return None
        turned = fmt in ("JPEG", "WEBP", "TIFF", "MPO") and \
            (im.getexif() or {}).get(0x0112, 1) in (5, 6, 7, 8)
        nw, nh = (h, w) if turned else (w, h)       # as browsers show it, upright
        if fmt in ("JPEG", "MPO") and nw > fit:
            im.draft("RGB", (fit, fit) if turned else (fit, max(1, h * fit // w)))
        im = ImageOps.exif_transpose(im)
        flat = fmt == "GIF" or im.mode in ("P", "1", "L", "LA", "PA")
        alpha = im.mode in ("RGBA", "LA", "PA") or "transparency" in im.info
        im = im.convert("RGBA" if alpha else "RGB")
        if nw > fit:
            im = im.resize((fit, max(1, round(nh * fit / nw))), Image.LANCZOS)
        out = io.BytesIO()
        mark = "natural %dx%d" % (nw, nh)
        if alpha or flat:
            info = PngImagePlugin.PngInfo()
            info.add_text("webgate", mark)
            (im if deep else im.quantize(256, method=Image.FASTOCTREE if alpha else Image.MEDIANCUT)).save(
                out, "PNG", optimize=True, pnginfo=info)
            body, ctype = out.getvalue(), "image/png"
        else:
            # a source that wasn't a JPEG has its colours whole: keep them
            # (4:4:4; 4:2:0 smeared coloured text in a WebP, 12 Dec 2026)
            im.save(out, "JPEG", quality=90 if deep else 80, optimize=True, progressive=False,
                    subsampling=2 if fmt in ("JPEG", "MPO") else 0)
            jpg = out.getvalue()
            com = b"webgate " + mark.encode()
            # the comment first, after SOI (Pillow before 9.4 can't write one)
            body = jpg[:2] + b"\xff\xfe" + (len(com) + 2).to_bytes(2, "big") + com + jpg[2:]
            ctype = "image/jpeg"
        return body, ctype, "%s %dx%d to %s %dx%d" % (fmt, nw, nh, ctype[6:].upper(), im.size[0], im.size[1])
    except Exception:       # Pillow's errors for what isn't a picture it reads are many kinds
        return None


class Config:
    allow = []              # client addresses allowed; empty = any on the private networks
    allow_local = False     # may requests go to servers on the local network?
    verbose = False
    timeout = 60
    cafile = None           # the root certificates to check servers against (None: the Pi's)
    browser = False         # snapshots: the Pi's Chromium and webgate-ext are there
    browser_port = 8281     # where webgate-ext asks (127.0.0.1 only)
    snapshot_wait = 60      # seconds a page may take to settle
    live_width = 608        # live view's picture, pixels wide, when EWeb gives no size (its page on a 640-pixel screen)
    live_quality = 0.7      # its JPEG quality: small for STinG, enough to read
    live_settle = 1.0       # seconds the browser has after a click before the next picture
    insecure = False        # tests only: don't check certificates
    pens_socket = "/run/webgate-pens.sock"  # aerapens' socket (systemd's); not there: no pens
    js_socket = "/run/webgate-js.sock"      # aerajsc's socket (systemd's); not there: scripts as they come
    translate_socket = translateclient.SOCKET   # translategate's local socket


def _dial(address, timeout=None, source_address=None):
    """a connection to the address that was checked: without --allow-local
    never one on the home network, even if the name's answer changes"""
    return aeragate.connect(address[0], address[1], timeout, Config.allow_local)


def _proxy(scheme):
    """(host, port) of an upstream proxy from HTTPS_PROXY, for a Pi on a
    network that only goes out through one; None normally."""
    v = os.environ.get(scheme.upper() + "_PROXY") or os.environ.get(scheme + "_proxy")
    if not v:
        return None
    u = urlsplit(v if "://" in v else "http://" + v)
    return (u.hostname, u.port or 8080) if u.hostname else None


class Upstream(threading.local):
    """One kept-open connection per server, per thread (an Atari's
    connection is served by one thread)."""

    def __init__(self):
        self.conns = {}

    def get(self, scheme, host, port):
        key = (scheme, host, port)
        c = self.conns.get(key)
        if c is None:
            if scheme == "https":
                ctx = aeragate.tls_context(Config.cafile)
                if Config.insecure:
                    ctx.check_hostname = False
                    ctx.verify_mode = ssl.CERT_NONE
                proxy = _proxy("https")
                if proxy:
                    # the proxy dials the server, so the home network is
                    # checked here first, as _dial does without one (7.3),
                    # before a connection is kept for it. (The proxy looks
                    # the name up again itself: one whose answer changes in
                    # between can't be caught without breaking the
                    # certificate's name check.)
                    aeragate.lookup(host, port, Config.allow_local)
                    c = http.client.HTTPSConnection(proxy[0], proxy[1], timeout=Config.timeout, context=ctx)
                    c.set_tunnel(host, port)
                else:
                    c = http.client.HTTPSConnection(host, port, timeout=Config.timeout, context=ctx)
                    c._create_connection = _dial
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



# Ubuntu's Chromium snap runs as webgate's own systemd unit (aera-gateway
# puts it here), the others as a system one
SNAP_UNIT = "/var/lib/webgate/.config/systemd/user/webgate-browser.service"


def restart_browser():
    """the command that restarts the Gateway's browser, as it was set up"""
    if os.path.exists(SNAP_UNIT):
        return "sudo systemctl --user -M webgate@ restart webgate-browser"
    return "sudo systemctl restart webgate-browser"

CLOUDFLARE_COOKIES = ("cf_clearance", "__cf_bm", "__cflb")


def browser_cookies(headers):
    """a snapshot request's Cookie headers as [{"name", "value"}] for the
    browser, without Cloudflare's own: its pass is the browser's to make,
    not one another browser made (decided 2 Dec 2026)"""
    out = []
    for h in headers:
        for part in h.split(";"):
            name, eq, value = part.strip().partition("=")
            name = name.strip()
            if not eq or not name or name in CLOUDFLARE_COOKIES or name.startswith("cf_chl_"):
                continue
            out.append({"name": name, "value": value.strip()})
    return out


class Bridge:
    """webgate-ext's side: the address the browser is to open next, and
    the snapshot it sends back. One page at a time."""

    def __init__(self):
        self.turn = threading.Lock()        # one Atari's page at a time
        self.cv = threading.Condition()
        self.wanted = None                  # {"id", "url"} not yet taken by the extension
        self.done = {}                      # id -> snapshot
        self.asked = None                   # the id being waited for
        self.n = 0
        self.shown = None                   # the address the browser last opened (None: none yet)
        self.polled = time.monotonic()      # the extension's last /next, begun or ended
        self.polling = 0                    # its /next waiting now (it is listening)

    GONE = 10   # seconds an address may wait untaken, with no /next, before the extension counts as gone

    def gone(self):
        """the extension isn't asking for addresses: Chromium not running,
        or webgate-ext stopped in it (the live view, 30 Oct 2026: it
        waited the whole minute for a browser that wasn't listening)"""
        return not self.polling and time.monotonic() - self.polled > self.GONE

    def why(self):
        """what to say when the browser didn't answer"""
        if self.gone():
            return ("the Gateway's browser isn't listening (webgate-ext last asked %d s ago); "
                    "on the Raspberry Pi: %s" % (time.monotonic() - self.polled, restart_browser()))
        return "it didn't answer"

    def ask(self, url, wait, **more):
        """url opened in the browser: its snapshot ({"url", "title",
        "html"}), or None. more: shot=WIDTH for a picture of the screen
        ({"pic", "w"}), snap=1 for a snapshot of the page shown now."""
        with self.turn, self.cv:
            self.n += 1
            me = self.n
            self.wanted = dict({"id": str(me), "url": url}, **more)
            self.asked = str(me)
            self.cv.notify_all()
            start = time.monotonic()
            ok = False
            while not ok:
                left = wait - (time.monotonic() - start)
                if left <= 0:
                    break
                ok = self.cv.wait_for(lambda: str(me) in self.done, min(left, 2))
                # not taken, and no /next for a while: no one is listening
                if not ok and self.wanted is not None and self.wanted["id"] == str(me) and \
                        time.monotonic() - start >= self.GONE and self.gone():
                    break
            if self.wanted and self.wanted["id"] == str(me):
                self.wanted = None
            self.asked = None
            got = self.done.pop(str(me), None) if ok else None
            if url and got is not None:
                self.shown = got.get("url") or url
            return got

    def next(self, wait=25):
        """for the extension: the next address, or None after wait seconds"""
        with self.cv:
            self.polled = time.monotonic()
            self.polling += 1
            try:
                self.cv.wait_for(lambda: self.wanted is not None, wait)
            finally:
                self.polling -= 1
            w, self.wanted = self.wanted, None
            self.polled = time.monotonic()
            return w

    def on_host(self, host):
        """the browser's tab is on that host (it has passed its check)"""
        return bool(host) and self.shown is not None and urlsplit(self.shown).hostname == host

    def give(self, id, snap):
        """what the extension sent; one that came too late is dropped"""
        with self.cv:
            if id == self.asked:
                self.done[id] = snap
                self.cv.notify_all()


BRIDGE = Bridge()

# presses in a snapshot (EWeb's protocol, decided 7 Dec 2026)
PRESS_PAGE = re.compile(r"[0-9A-Fa-f-]{1,23}\Z")
PRESS_TYPE = "application/x-gateway-changes"
PRESS_MOST = 32         # parts of a page a press's answer names at most


class Pressed:
    """the page a press went to, as the browser shows it: kept for the one
    Atari that pressed, for its next snapshot request of that very
    address within KEEP seconds, so that the browser doesn't open it again"""
    KEEP = 60

    def __init__(self):
        self.lock = threading.Lock()
        self.kept = {}          # Atari's address -> (url, snapshot, when)

    def keep(self, who, url, snap):
        with self.lock:
            self.kept[who] = (url, snap, time.monotonic())

    def take(self, who, url):
        with self.lock:
            k = self.kept.get(who)
            if k is None or k[0] != url or time.monotonic() - k[2] > self.KEEP:
                return None
            del self.kept[who]
            return k[1]


PRESSED = Pressed()


class Answer:
    """an answer to send the Atari as it is: status, reason, header
    (name, value) pairs without Content-Length, the body, a note for the
    log"""

    def __init__(self, status, reason, headers, data, note=""):
        self.status, self.reason, self.headers, self.data, self.note = status, reason, headers, data, note


def picture_answer(resp, conn, u, port, want):
    """a picture that came (resp, 200, not packed) as the Atari's pens
    (make_pens), else as the page can show it (make_picture), or as it
    came: an Answer, or why not (a str for a 502)"""
    try:
        data = resp.read(PICTURE_MAX + 1)
    except (OSError, http.client.HTTPException):
        UP.drop(u.scheme, u.hostname, port)
        return "webgate: %s closed the connection\n" % u.hostname
    if len(data) > PICTURE_MAX:
        UP.drop(u.scheme, u.hostname, port)
        return "webgate: the picture from %s is too big\n" % u.hostname
    if resp.will_close:
        UP.drop(u.scheme, u.hostname, port)
    data, headers, note = picture_made(data, want, resp.getheaders())
    tls = tls_of(conn)
    if tls:
        headers.append(("X-Gateway-TLS", tls))
    return Answer(resp.status, resp.reason, headers, data, note)


def picture_made(data, want, theirs_headers):
    """a picture's bytes as the Atari's pens (make_pens), else as the page
    can show it (make_picture), or as they came: (data, headers, note)"""
    pens = make_pens(data, want) if want["pens"] else None
    made = (pens[0], "application/x-aera-pens", pens[1]) if pens else make_picture(data, want["fit"], want["deep"])
    skip = HOP_BY_HOP | ({"content-type", "content-length"} if made else set())
    headers = [(k, v) for k, v in theirs_headers if theirs(k, skip)]
    if made:
        data = made[0]
        headers += [("Content-Type", made[1]), ("X-Gateway-Picture", made[2])]
    if pens:
        headers.append(("X-Gateway-Pens", pens[2]))    # which aerapens made them, for tracing
        if want["soft"]:
            headers.append(("X-Gateway-Soft", str(want["soft"])))   # made with that share (byte 7)
    return data, headers, " (%s)" % made[2] if made else ""


def picture_want(value):
    """X-Gateway-Picture: fit=WIDTH (0: none), and for pens size=WxH
    (None: fit wide at most), pens=N, pal=CRC (8 hex digits), ed=lj or
    tj, deep=1 (a true-colour screen: make_picture), soft=N (the pens'
    dither softer: N sixteenths of each pixel's error passed on, 1 to 15;
    EWeb, decided 22 Nov 2026): a dict; pens 0 when they weren't asked for, or
    not right; soft 0 for the whole dither"""
    want = {"fit": 0, "size": None, "pens": 0, "pal": None, "ed": "lj", "deep": False, "soft": 0}
    for part in (value or "").split(";"):
        k, _, v = part.strip().partition("=")
        if k == "fit" and v.isdigit() and 16 <= int(v) <= 4096:
            want["fit"] = int(v)
        elif k == "size":
            w, _, h = v.partition("x")
            if w.isdigit() and h.isdigit() and 1 <= int(w) <= 4096 and 1 <= int(h) <= 4096:
                want["size"] = (int(w), int(h))
        elif k == "pens" and v.isdigit() and 2 <= int(v) <= 256:
            want["pens"] = int(v)
        elif k == "pal" and len(v) == 8 and all(c in "0123456789abcdefABCDEF" for c in v):
            want["pal"] = int(v, 16)
        elif k == "ed" and v in ("lj", "tj"):
            want["ed"] = v
        elif k == "deep":
            want["deep"] = v == "1"
        elif k == "soft" and v.isdigit() and 1 <= int(v) <= 15:
            want["soft"] = int(v)
    if not want["fit"] or want["pal"] is None:
        want["pens"] = 0
    return want


class Prefetch:
    """A page's pictures made ahead (POST http://webgate/prefetch): EWeb
    names them as it will ask for them, the window's first, and they are
    fetched and made PREFETCH_AT_ONCE at a time, so that each of its
    requests is answered at once instead of in turn. Kept by (the Atari,
    the address, its X-Gateway-Picture) until asked for, PREFETCH_KEEP
    seconds at most, PREFETCH_BYTES in all; an Atari's next list drops
    what of its last hasn't begun."""

    def __init__(self):
        self.lock = threading.Lock()
        self.jobs = {}          # key -> {"done": Event, "answer": Answer or None, "t", "size", "how"}
        self.queue = []         # keys waiting for a worker, in order
        self.workers = 0

    def _trim(self):
        now = time.time()
        for k in [k for k, j in self.jobs.items() if now - j["t"] > PREFETCH_KEEP and j["done"].is_set()]:
            del self.jobs[k]
        total = sum(j["size"] for j in self.jobs.values())
        for k in sorted((k for k, j in self.jobs.items() if j["done"].is_set()), key=lambda k: self.jobs[k]["t"]):
            if total <= PREFETCH_BYTES:
                break
            total -= self.jobs[k]["size"]
            del self.jobs[k]

    def add(self, client, items, headers):
        """items: (url, X-Gateway-Picture, cookie) in the order to make
        them; headers: what every request carries (User-Agent, Referer,
        Accept...). The number queued"""
        n = 0
        with self.lock:
            # the last list's pictures not begun: not wanted now
            for k in [k for k in self.queue if k[0] == client]:
                self.queue.remove(k)
                self.jobs.pop(k, None)
            self._trim()
            for url, pic, cookie in items:
                key = (client, url, pic)
                if key in self.jobs:
                    continue
                self.jobs[key] = {"done": threading.Event(), "answer": None, "t": time.time(), "size": 0,
                                  "how": (url, pic, cookie, headers)}
                self.queue.append(key)
                n += 1
            while self.workers < min(PREFETCH_AT_ONCE, len(self.queue)):
                self.workers += 1
                threading.Thread(target=self._work, daemon=True).start()
        return n

    def _work(self):
        while True:
            with self.lock:
                if not self.queue:
                    self.workers -= 1
                    return
                key = self.queue.pop(0)
                job = self.jobs.get(key)
            if job is None:
                continue
            try:
                a = make_ahead(*job["how"])
            except Exception:       # (anything: the Atari's own request then fetches it)
                a = None
            if Config.verbose:      # who connected where (7.3), the host only, as note() says it
                try:
                    u = urlsplit(job["how"][0])
                    where = "%s://%s:%d" % (u.scheme, u.hostname, u.port or (443 if u.scheme == "https" else 80))
                except ValueError:  # (a port that isn't one: make_ahead fetched nothing)
                    where = "-"
                aeragate.say("%s GET %s -> %s (fetched ahead)" % (
                    key[0], where, "%d, %d bytes" % (a.status, len(a.data)) if a else "not made"))
            with self.lock:
                job["answer"] = a
                job["size"] = len(a.data) if a else 0
                job["t"] = time.time()
                job["done"].set()
                self._trim()

    def take(self, client, url, pic):
        """the answer made ahead for this request (waited for while it is
        being made), gone from the store; None: there is none"""
        key = (client, url, pic)
        with self.lock:
            job = self.jobs.get(key)
            if job is None:
                return None
            if key in self.queue:
                # not begun: made by this request itself, at once
                self.queue.remove(key)
                del self.jobs[key]
                return None
        if not job["done"].wait(Config.timeout + PENS_TIME):
            return None
        with self.lock:
            self.jobs.pop(key, None)
        return job["answer"]


PREFETCH = Prefetch()


def make_ahead(url, pic, cookie, headers):
    """a picture fetched and made as the Atari would ask for it: an Answer
    (whatever the server said, a picture made, an error page), or None
    when it couldn't be fetched (the Atari's own request tries then)"""
    u = urlsplit(url)
    if u.scheme not in ("http", "https") or not u.hostname:
        return None
    port = u.port or (443 if u.scheme == "https" else 80)
    path = (u.path or "/") + ("?" + u.query if u.query else "")
    want = picture_want(pic)
    if want["pens"] and PALETTES.get(want["pal"]) is None:
        return None
    h = dict(headers)
    h["Host"] = u.netloc.rsplit("@", 1)[-1]
    h["Accept-Encoding"] = "identity"
    if cookie:
        h["Cookie"] = cookie
    for attempt in (1, 2):
        try:
            conn = UP.get(u.scheme, u.hostname, port)
            conn.request("GET", path, headers=h)
            resp = conn.getresponse()
            break
        except (http.client.RemoteDisconnected, BrokenPipeError, ConnectionResetError,
                http.client.CannotSendRequest, http.client.ResponseNotReady):
            UP.drop(u.scheme, u.hostname, port)
            if attempt == 2:
                return None
        except (OSError, http.client.HTTPException, aeragate.HomeNetwork):
            UP.drop(u.scheme, u.hostname, port)
            return None
    if want["fit"] and resp.status == 200 and \
            (resp.getheader("Content-Type") or "").lower().startswith("image/") and \
            (resp.getheader("Content-Encoding") or "identity").lower() == "identity":
        a = picture_answer(resp, conn, u, port, want)
        return a if isinstance(a, Answer) else None
    # anything else (a redirect, an error, a type left as it is): kept as
    # it came when it is small, else left to the Atari's own request
    try:
        data = resp.read(PREFETCH_PLAIN_MAX + 1)
    except (OSError, http.client.HTTPException):
        UP.drop(u.scheme, u.hostname, port)
        return None
    if resp.will_close:
        UP.drop(u.scheme, u.hostname, port)
    if len(data) > PREFETCH_PLAIN_MAX or (resp.getheader("Transfer-Encoding") or "").lower() not in ("", "identity"):
        UP.drop(u.scheme, u.hostname, port)
        return None
    headers = [(k, v) for k, v in resp.getheaders() if theirs(k)]
    tls = tls_of(conn)
    if tls:
        headers.append(("X-Gateway-TLS", tls))
    return Answer(resp.status, resp.reason, headers, data)


def tls_of(conn):
    """how conn reached its server: "TLS 1.3, TLS_AES_128_GCM_SHA256", or
    "" for plain HTTP"""
    s = getattr(conn, "sock", None)
    if not isinstance(s, ssl.SSLSocket):
        return ""
    v = (s.version() or "TLS").replace("TLSv", "TLS ")
    c = s.cipher()
    return "%s, %s" % (v, c[0]) if c else v


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "webgate/" + VERSION
    # each answer goes out at once (TCP_NODELAY): its head and body are two
    # writes, and with Nagle every answer on a kept-open connection waited for
    # the Atari's delayed ACK, about 44 ms a piece, picture or prefetch.
    # ExtHandler (webgate-ext's 127.0.0.1 server) takes it from here
    disable_nagle_algorithm = True

    where = "-"             # the server a request goes to, for the log
    for_browser = False     # ExtHandler: the Pi's own browser, not an Atari

    def log_message(self, fmt, *args):
        # only http.server's own errors come here (log_request is quiet), and
        # their text can hold the request line, with what a form sent in it: the
        # status alone (7.3: never a path)
        if Config.verbose:
            if fmt.startswith("Request timed out"):
                aeragate.say("%s timed out" % self.address_string())
            else:
                code = int(args[0]) if args and isinstance(args[0], int) else "-"   # (3.9: an HTTPStatus)
                aeragate.say("%s refused: %s" % (self.address_string(), code))

    def log_request(self, code="-", size="-"):
        # the request line has the whole address, with what a form sent
        # in it: note() logs the server only (7.3)
        pass

    def note(self, status, size, more=""):
        # (the dashboard's speeds: what went to the Atari and how long it took,
        # figures only, 16 Dec 2026; the browser's own requests aren't the Atari's)
        t0 = getattr(self, "t0", None)
        if size > 0 and t0 is not None and not getattr(self, "for_browser", False):
            aeragate.tell_rate(self.client_address[0], "out", size, max(1, int((time.monotonic() - t0) * 1000)))
        if Config.verbose:
            aeragate.say("%s %s %s -> %d, %d bytes%s" % (
                self.address_string(), self.command, self.where, status, size, more))

    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, BrokenPipeError, socket.timeout):
            pass        # the Atari went away (reset, switched off, Esc): nothing to say

    def do_GET(self):
        self.proxy()

    do_HEAD = do_POST = do_GET

    def reply(self, status, text, ctype="text/plain; charset=utf-8", extra=()):
        body = text.encode("utf-8")
        self.send_response(status)
        for k, v in extra:
            self.send_header(k, v)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)
        # (noted once written: its time to the dashboard is the answer's whole, EWeb's review, 16 Dec 2026)
        self.note(status, len(body), ": " + text.strip() if status >= 400 else "")

    def proxy(self):
        self.where = "-"
        self.t0 = time.monotonic()
        if not (_local(self.client_address[0]) if self.for_browser else
                aeragate.client_ok(self.client_address[0], Config.allow)):
            self.reply(403, "webgate: this address may not use the gateway\n")
            return
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else None
        if self.path.startswith("/"):
            self.reply(200, "webgate %s is running. Put this address in EWeb's gateway setting.\n" % VERSION)
            return
        u = urlsplit(self.path)
        if not self.for_browser and u.hostname == "webgate" and u.path.startswith("/live"):
            self.live(u)
            return
        if not self.for_browser and u.hostname == "webgate" and u.path == "/palette":
            self.palette(body)
            return
        if not self.for_browser and u.hostname == "webgate" and u.path == "/prefetch":
            self.prefetch(body)
            return
        if not self.for_browser and u.hostname == "webgate" and u.path == "/press":
            self.press(body)
            return
        if not self.for_browser and u.hostname == "webgate" and u.path in ("", "/"):
            # what this webgate takes: X-Gateway-Translate: 1 (EWeb sends
            # the header only to a webgate that says so, which takes it out)
            self.send_body(200, b"webgate %s\n" % VERSION.encode(), "text/plain", [("X-Gateway-Translate", "1")])
            self.note(200, 0, " (webgate)")
            return
        if not self.for_browser and u.hostname == "webgate" and u.path == "/scripts":
            # which scripts webgate compiles: "aerajsc TAG" (EWeb asks for
            # them compiled only of a webgate that answers this, one that
            # drops the servers' own X-Gateway- headers)
            which = js_which()
            if which:
                self.send_body(200, which.encode() + b"\n", "text/plain")
            else:
                self.send_body(404, b"webgate: no aerajsc\n", "text/plain")
            self.note(200 if which else 404, 0, " (%s)" % (which or "no aerajsc"))
            return
        if u.scheme not in ("http", "https") or not u.hostname:
            self.reply(400, "webgate: expected a request like GET https://host/path\n")
            return
        port = u.port or (443 if u.scheme == "https" else 80)
        self.where = "%s://%s:%d" % (u.scheme, u.hostname, port)
        path = (u.path or "/") + ("?" + u.query if u.query else "")
        if not self.for_browser and self.headers.get("X-Gateway-Snapshot") == "1" and \
                (self.command == "GET" and self.a_page(u, port, path) or
                 self.command == "POST" and self.form_for_browser()):
            self.snapshot(u, body)
            return
        want = self.picture_ask()
        if want["pens"] and PALETTES.get(want["pal"]) is None:
            # colours webgate hasn't got: EWeb sends them, then asks again
            self.send_body(409, b"webgate: send the colours first\n", "text/plain", [("X-Gateway-Palette", "need")])
            self.note(409, 0, " (no colours %08x)" % want["pal"])
            return
        if want["fit"] and self.command in ("GET", "HEAD") and not self.for_browser and \
                not self.headers.get("If-None-Match") and not self.headers.get("If-Modified-Since"):
            a = PREFETCH.take(self.client_address[0], self.path, self.headers.get("X-Gateway-Picture") or "")
            if a is not None:
                self.send_answer(a, " (made ahead)")
                return
        # webgate's own headers (X-Gateway-...) are for webgate alone, in any
        # case: never passed on to the server (7.3; X-Gateway-Picture's
        # colours would tell an Atari apart)
        headers = {k: v for k, v in self.headers.items()
                   if k.lower() not in HOP_BY_HOP and not k.lower().startswith("x-gateway-")}
        headers["Host"] = u.netloc.rsplit("@", 1)[-1]
        # what the Atari unpacks itself, and nothing it can't
        asked = (self.headers.get("Accept-Encoding") or "").lower()
        headers["Accept-Encoding"] = ", ".join(e for e in ("gzip", "deflate") if e in asked) or "identity"
        script = self.headers.get("X-Gateway-Script") if self.command == "GET" and not self.for_browser else None
        tr = self.headers.get("X-Gateway-Translate") if self.command == "GET" and not self.for_browser else None
        if tr is not None:
            # (translated here: the page whole and unpacked)
            for k in ("If-None-Match", "If-Modified-Since"):
                headers.pop(k, None)
            headers["Accept-Encoding"] = "identity"
        if script:
            headers["Accept-Encoding"] = "identity"     # (compiled here: it comes unpacked)
        for attempt in (1, 2):
            try:
                conn = UP.get(u.scheme, u.hostname, port)
                conn.request(self.command, path, body=body, headers=headers)
                resp = conn.getresponse()
                break
            except ssl.SSLCertVerificationError as e:
                UP.drop(u.scheme, u.hostname, port)
                self.reply(502, "webgate: %s has an untrusted certificate (%s)\n" % (u.hostname, e.verify_message))
                return
            except aeragate.HomeNetwork:
                UP.drop(u.scheme, u.hostname, port)
                self.reply(403, "webgate: won't connect to the local network (%s)\n" % u.hostname)
                return
            except socket.gaierror:
                UP.drop(u.scheme, u.hostname, port)
                self.reply(502, "webgate: can't find %s\n" % u.hostname)
                return
            except (http.client.RemoteDisconnected, BrokenPipeError, ConnectionResetError,
                    http.client.CannotSendRequest, http.client.ResponseNotReady):
                UP.drop(u.scheme, u.hostname, port)    # a kept connection went stale
                if attempt == 2:
                    self.reply(502, "webgate: %s closed the connection\n" % u.hostname)
                    return
            except (OSError, http.client.HTTPException) as e:
                UP.drop(u.scheme, u.hostname, port)
                self.reply(504 if isinstance(e, socket.timeout) else 502,
                           "webgate: can't reach %s (%s)\n" % (u.hostname, e))
                return
        if Config.browser and not self.for_browser and self.command == "GET" and resp.status in (403, 503) and \
                (resp.getheader("cf-mitigated") or "").lower() == "challenge" and \
                (want["fit"] or (self.headers.get("Accept") or "").lower().startswith("image/")) and \
                BRIDGE.on_host(u.hostname):
            self.through_tab(resp, conn, u, port, want)
        elif want["fit"] and self.command == "GET" and resp.status == 200 and \
                (resp.getheader("Content-Type") or "").lower().startswith("image/") and \
                (resp.getheader("Content-Encoding") or "identity").lower() == "identity":
            self.picture(resp, conn, u, port, want)
        elif script and resp.status == 200 and \
                (resp.getheader("Content-Encoding") or "identity").lower() == "identity":
            self.script(resp, conn, u, port, script.strip())
        elif tr is not None and resp.status == 200 and \
                (resp.getheader("Content-Type") or "").split(";")[0].strip().lower() in TRANSLATE_TYPES and \
                (resp.getheader("Content-Encoding") or "identity").lower() == "identity":
            self.translated(resp, conn, u, port, tr)
        else:
            self.pass_on(resp, conn, u, port)

    def through_tab(self, resp, conn, u, port, want):
        """a picture Cloudflare's check kept from webgate, on the host the
        browser's tab has passed it on (an avatar on a forum, 12 Dec 2026):
        fetched by the tab itself, same-origin, so the pass never leaves
        the browser; only a picture comes back (TAB_FETCH_MAX at most),
        made as any picture. Otherwise the check as it came"""
        try:
            first = resp.read(64 << 10)
        except (OSError, http.client.HTTPException):
            first = b""
        UP.drop(u.scheme, u.hostname, port)
        check = Answer(resp.status, resp.reason, [(k, v) for k, v in resp.getheaders() if theirs(k)], first)
        got = BRIDGE.ask("", TAB_FETCH_WAIT, fetch=urlunsplit(u))
        data = None
        if got and got.get("status") == 200 and str(got.get("type") or "").lower().startswith("image/") and \
                urlsplit(str(got.get("url") or "")).hostname == u.hostname:
            try:
                data = base64.b64decode(str(got.get("b64") or ""), validate=True)
            except (ValueError, binascii.Error):
                data = None
        if not data or len(data) > TAB_FETCH_MAX:
            self.send_answer(check, " (the check: the tab didn't fetch it)")
            return
        kind = str(got["type"]).split(";")[0].strip()
        if want["fit"]:
            data, headers, note = picture_made(data, want, [("Content-Type", kind)])
        else:
            headers, note = [("Content-Type", kind)], ""
        self.send_answer(Answer(200, "OK", headers, data, " (through the browser's tab)" + note))

    def picture_ask(self):
        """this request's X-Gateway-Picture (picture_want)"""
        return picture_want(self.headers.get("X-Gateway-Picture"))

    def prefetch(self, body):
        """a page's pictures to make ahead (Prefetch): the body's lines,
        "Name: value" for what each request carries (Referer, Accept),
        then one a picture, "URL<TAB>X-Gateway-Picture<TAB>Cookie" (the
        cookie may be left out), in the order EWeb will ask for them.
        204 with X-Gateway-Prefetch: the number taken; 409 with
        X-Gateway-Palette: need when one names colours webgate hasn't got"""
        if self.command != "POST" or body is None or len(body) > 256 << 10:
            self.reply(400, "webgate: the pictures to make ahead are a POST of lines\n")
            return
        headers = {k: v for k, v in self.headers.items()
                   if k.lower() in ("user-agent", "accept-language")}
        items = []
        for line in body.decode("utf-8", "replace").split("\n"):
            line = line.rstrip("\r")
            if "\t" not in line and ": " in line:
                k, _, v = line.partition(": ")
                if k.lower() in ("referer", "accept"):
                    headers[k] = v
                continue
            parts = line.split("\t")
            if len(parts) < 2 or len(items) >= PREFETCH_ITEMS:
                continue
            u = urlsplit(parts[0])
            if u.scheme not in ("http", "https") or not u.hostname:
                continue
            want = picture_want(parts[1])
            if not want["fit"]:
                continue
            if want["pens"] and PALETTES.get(want["pal"]) is None:
                self.send_body(409, b"webgate: send the colours first\n", "text/plain",
                               [("X-Gateway-Palette", "need")])
                self.note(409, 0, " (no colours %08x)" % want["pal"])
                return
            items.append((parts[0], parts[1], parts[2] if len(parts) > 2 else ""))
        n = PREFETCH.add(self.client_address[0], items, headers)
        self.send_body(204, b"", "text/plain", [("X-Gateway-Prefetch", str(n))])
        self.note(204, 0, " (%d pictures to make ahead)" % n)

    def palette(self, body):
        """EWeb's colours for pens: 2 to 256, R G B bytes each"""
        if self.command != "POST" or body is None or not 6 <= len(body) <= 768 or len(body) % 3:
            self.reply(400, "webgate: the colours are 2 to 256 of R G B bytes\n")
            return
        crc = PALETTES.put(bytes(body))
        self.send_body(204, b"", "text/plain", [("X-Gateway-Palette", "%08x" % crc)])
        self.note(204, 0, " (colours %08x, %d)" % (crc, len(body) // 3))

    def picture(self, resp, conn, u, port, want):
        """a picture as the Atari's pens (make_pens), else as the page can
        show it (make_picture), or as it came"""
        a = picture_answer(resp, conn, u, port, want)
        if isinstance(a, str):
            self.reply(502, a)
        else:
            self.send_answer(a)

    def script(self, resp, conn, u, port, tag):
        """a script compiled for EWeb (compile_script), or as it came"""
        try:
            data = resp.read(SCRIPT_MAX + 1)
        except (OSError, http.client.HTTPException):
            UP.drop(u.scheme, u.hostname, port)
            self.reply(502, "webgate: %s closed the connection\n" % u.hostname)
            return
        if len(data) > SCRIPT_MAX:
            # (more than is compiled: the rest as it comes)
            self.pass_on(resp, conn, u, port, first=data)
            return
        if resp.will_close:
            UP.drop(u.scheme, u.hostname, port)
        made, what = compile_script(data, tag)
        skip = HOP_BY_HOP | ({"content-type", "content-length"} if made else {"content-length"})
        headers = [(k, v) for k, v in resp.getheaders() if theirs(k, skip)]
        if made:
            data = made
            headers += [("Content-Type", "application/x-eweb-qjs"), ("X-Gateway-Script", tag)]
        tls = tls_of(conn)
        if tls:
            headers.append(("X-Gateway-TLS", tls))
        self.send_answer(Answer(resp.status, resp.reason, headers, data, " (%s)" % what))

    def translated(self, resp, conn, u, port, value):
        """a document translated for EWeb (translate_page), or as it came
        with X-Translate-Refused: STATUS why"""
        to, why = translate_want(value)
        if to is None:
            self.pass_on(resp, conn, u, port, extra=(("X-Translate-Refused", "400 " + why),))
            return
        try:
            data = resp.read(TRANSLATE_PAGE_MAX + 1)
        except (OSError, http.client.HTTPException):
            UP.drop(u.scheme, u.hostname, port)
            self.reply(502, "webgate: %s closed the connection\n" % u.hostname)
            return
        if len(data) > TRANSLATE_PAGE_MAX:
            self.pass_on(resp, conn, u, port, first=data, extra=(
                ("X-Translate-Refused", "413 webgate: the page is over %d MB" % (TRANSLATE_PAGE_MAX >> 20)),))
            return
        if resp.will_close:
            UP.drop(u.scheme, u.hostname, port)
        ctype = resp.getheader("Content-Type") or ""
        refused = None
        t0 = time.monotonic()
        try:
            made, used, same, cut = translate_page(data, ctype.lower(), to, lambda: gone(self.connection))
        except translateclient.Refused as e:
            refused = "%d %s" % (e.status, e.line)
        except translateclient.TimedOut:
            refused = "504 webgate: the translation took over %d s" % TRANSLATE_SECONDS
        except translateclient.Unreachable:
            refused = "503 webgate: the translation service isn't running"
        headers = [(k, v) for k, v in resp.getheaders() if theirs(k, HOP_BY_HOP | {"content-length"})]
        tls = tls_of(conn)
        if tls:
            headers.append(("X-Gateway-TLS", tls))
        if refused or same:
            headers += [("X-Translate-Refused", refused)] if refused else \
                [("X-Translate-From", used or to), ("X-Translate-Same", "1")]
            self.send_answer(Answer(resp.status, resp.reason, headers, data,
                                    " (not translated: %s)" % refused.split()[0] if refused else " (in %s already)" % to))
            return
        drop = {"content-type", "content-language", "etag", "last-modified", "cache-control", "expires", "pragma"}
        headers = [(k, v) for k, v in headers if k.lower() not in drop]
        headers += [("Content-Type", ctype.split(";")[0].strip() + "; charset=utf-8"),
                    ("Cache-Control", "no-store"), ("X-Translate-From", used)]
        if cut:
            headers.append(("X-Translate-Partial", cut))
        self.send_answer(Answer(resp.status, resp.reason, headers, made, " (translated %s>%s%s in %.1f s)" % (
            used, to, ", " + cut if cut else "", time.monotonic() - t0)))

    def send_answer(self, a, more=""):
        """an Answer (a picture made, or one made ahead: Prefetch)"""
        self.send_response(a.status, a.reason)
        for k, v in a.headers:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(a.data)))
        self.end_headers()
        sent = len(a.data)
        try:
            if self.command != "HEAD":
                self.wfile.write(a.data)
        except OSError:
            self.close_connection = True
            sent = 0                        # (not sent: nothing to the dashboard, the log says 0)
        self.note(a.status, sent, a.note + more)

    # ------------------------------------------------------------ live view

    def send_body(self, status, body, ctype, extra=()):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def again(self):
        """after a click or keys: the live page again, with a new picture"""
        time.sleep(Config.live_settle)
        self.send_body(303, b"", "text/plain", [("Location", "http://webgate/live?n=%d&pic=1" % int(time.time() * 10))])

    def xdo(self, *args):
        """real input on the browser's screen"""
        try:
            subprocess.run(["xdotool"] + list(args), timeout=10, check=False,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return True
        except (OSError, subprocess.SubprocessError):
            return False

    def live(self, u):
        if not Config.browser:
            self.reply(501, "webgate: live view needs the Gateway's browser (webgate --browser)\n")
            return
        a = parse_qs(u.query, keep_blank_values=True)
        part = u.path[len("/live"):]
        if part == "/shot.jpg":
            # live view's picture as pens: with pens asked for, it comes as the Atari's screen
            # shows it, nothing left for it to decode (decided 30 Oct 2026)
            want = self.picture_ask()
            if want["pens"] and PALETTES.get(want["pal"]) is None:
                self.send_body(409, b"webgate: send the colours first\n", "text/plain", [("X-Gateway-Palette", "need")])
                self.note(409, 0, " (no colours %08x)" % want["pal"])
                return
            r = LIVE.get("shot") if a.get("n", [""])[0] == str(LIVE.get("shot_n")) else None
            if r is None:
                r = live_shot()     # (an older page's picture asked for: the screen as it is now)
            if not r or not r.get("pic"):
                why = (r or {}).get("why") or BRIDGE.why()
                self.reply(504, "webgate: the browser's screen didn't come: %s\n" % why[:200])
                return
            pens = make_pens(r["pic"], want) if want["pens"] else None
            if pens:
                self.send_body(200, pens[0], "application/x-aera-pens",
                               [("X-Gateway-Picture", pens[1]), ("X-Gateway-Pens", pens[2])] +
                               ([("X-Gateway-Soft", str(want["soft"]))] if want["soft"] else []))
            else:
                self.send_body(200, r["pic"], "image/jpeg")
            return
        if part == "/click":
            try:
                x, y = int(a.get("at.x", ["0"])[0]), int(a.get("at.y", ["0"])[0])
            except ValueError:
                x = y = 0
            pic = LIVE.get("pic") or Config.live_width
            k = LIVE.get("full", pic) / float(pic)       # 1 when the picture is the view at 1:1
            self.xdo("mousemove", str(LIVE.get("ox", 0) + int(x * k)), str(LIVE.get("oy", 0) + int(y * k)),
                     "click", "1")
            self.again()
            return
        if part == "/type":
            t = a.get("t", [""])[0]
            if t:
                self.xdo("type", "--delay", "40", "--", t)
            if "enter" in a:
                self.xdo("key", "Return")
            self.again()
            return
        if part == "/key":
            k = a.get("k", [""])[0]
            if k in LIVE_KEYS:
                self.xdo("key", LIVE_KEYS[k])
            self.again()
            return
        if part == "/page":
            snap = BRIDGE.ask("", Config.snapshot_wait, snap=1)
            if snap is None:
                self.reply(504, "webgate: the browser's page didn't come: %s\n" % BRIDGE.why())
                return
            self.send_snap(snap, snap.get("url") or self.path)
            return
        try:
            ew, eh = int(a.get("w", ["0"])[0] or 0), int(a.get("h", ["0"])[0] or 0)
        except ValueError:
            ew = eh = 0
        if ew and eh:
            LIVE["page"] = (ew, eh)         # EWeb's page, kept for the 303s and shot.jpg
        url = a.get("url", [""])[0].strip()
        if url and "://" not in url:
            url = "https://" + url          # (Go to's "www.example.com")
        title = "the Gateway's browser"
        typing = False
        if url and not self.browser_may_open(url):
            return
        if url:
            snap = BRIDGE.ask(url, Config.snapshot_wait)
            if snap:
                title = snap.get("title") or url
        n = live_n()
        if BRIDGE.gone():
            why = BRIDGE.why()
            screen = LIVE_GONE % {"why": html.escape(why[0].upper() + why[1:], quote=False)}
        elif BRIDGE.shown is None:
            # nothing open in the browser yet (live view from a page that
            # isn't on the web, or a webgate just started): no screen to
            # show (the extension can't take a blank tab's), so Go to first
            # (decided 28 Oct 2026: an address typed into the page's field
            # went nowhere, and its picture never came)
            screen = LIVE_NONE
        else:
            vw, vh, pw = live_size()
            # the picture first, kept for shot.jpg: the page then has its
            # links (an image map: EWeb shows the pointing hand over them)
            # and says when a field there has the keyboard (EWeb sends what
            # is typed there); and it comes once the browser's screen is
            # there to show (decided 21 Nov 2026)
            # (pic=1: EWeb's live view and the 303 after a click or keys)
            shot = live_shot() if a.get("pic") else None
            if shot and shot.get("pic"):
                LIVE.update(shot=shot, shot_n=n)
            typing = bool(shot and shot.get("typing"))
            # its height too, so that EWeb knows the size it shows it at
            # and asks for its pens at that size once
            screen = LIVE_SCREEN % {"n": n, "w": pw, "h": vh * pw // vw, "map": live_map(shot)}
        page = LIVE_PAGE % {"title": html.escape(title), "screen": screen,
                            "url": html.escape(BRIDGE.shown or "", quote=True), "n": n,
                            "meta": LIVE_TYPING if typing else ""}
        self.send_body(200, page.encode("utf-8"), "text/html; charset=utf-8")

    def browser_may_open(self, url, quiet=False):
        """may the Pi's browser open url? The proxy's rules (7.3): http and
        https only, nowhere in the home network without --allow-local. When
        not, the Atari has been answered (quiet: not yet)."""
        u = urlsplit(url)
        if u.scheme not in ("http", "https") or not u.hostname:
            if not quiet:
                self.reply(400, "webgate: expected a request like GET https://host/path\n")
            return False
        if Config.allow_local:
            return True
        try:
            aeragate.lookup(u.hostname, u.port or (443 if u.scheme == "https" else 80), False)
        except aeragate.HomeNetwork:
            if not quiet:
                self.reply(403, "webgate: won't connect to the local network (%s)\n" % u.hostname)
            return False
        except (socket.gaierror, UnicodeError, ValueError):
            if not quiet:
                self.reply(502, "webgate: can't find %s\n" % u.hostname)
            return False
        return True

    def form_for_browser(self):
        """a POST that goes through the Gateway's browser with
        X-Gateway-Snapshot: 1 (decided 2 Dec 2026): a form as a page sends
        it (application/x-www-form-urlencoded), from the page it is on
        (Referer); any other the plain way"""
        kind = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
        page = urlsplit(self.headers.get("Referer") or "")
        return kind == "application/x-www-form-urlencoded" and page.scheme in ("http", "https") and \
            bool(page.hostname)

    def a_page(self, u, port, path):
        """is what the address gives a page for the browser to show? A HEAD
        asks first (a fault reported 7 Dec 2026: a 2 MB file opened through
        the Pi's browser, which saved it and never settled, an answer only at
        snapshot_wait's 60 s): a file, a picture or plain text comes the
        plain way, as EWeb shows or saves it; a page, a redirect, a check or
        anything the HEAD doesn't say goes to the browser as before"""
        headers = {k: v for k, v in self.headers.items()
                   if k.lower() not in HOP_BY_HOP and not k.lower().startswith("x-gateway-")}
        headers["Host"] = u.netloc.rsplit("@", 1)[-1]
        try:
            conn = UP.get(u.scheme, u.hostname, port)
            conn.request("HEAD", path, headers=headers)
            resp = conn.getresponse()
            resp.read()
            if resp.will_close:
                UP.drop(u.scheme, u.hostname, port)
        except (OSError, http.client.HTTPException, aeragate.HomeNetwork):
            UP.drop(u.scheme, u.hostname, port)
            return True
        if not 200 <= resp.status < 300:
            return True
        ctype = (resp.getheader("Content-Type") or "").split(";")[0].strip().lower()
        attach = (resp.getheader("Content-Disposition") or "").strip().lower().startswith("attachment")
        return not attach and (ctype in ("", "text/html", "application/xhtml+xml") or ctype.endswith("+xml"))

    def snapshot(self, u, body=None):
        """the page as the Pi's browser shows it, after its scripts ran; for
        a form (a POST), the page after it, the form sent by the browser
        from the page it is on"""
        if not Config.browser:
            self.reply(501, "webgate: snapshots need the Gateway's browser (webgate --browser)\n")
            return
        if not self.browser_may_open(self.path):
            return
        if self.command == "GET":
            kept = PRESSED.take(self.client_address[0], self.path)
            if kept is not None:
                # the page a press went to, as the browser shows it now
                self.send_snap(kept, self.path, " (the page a press went to)")
                return
        more, why = {}, " (a snapshot)"
        if self.command == "POST":
            page = self.headers.get("Referer")
            if not self.browser_may_open(page):
                return
            charset = "utf-8"
            for p in (self.headers.get("Content-Type") or "").split(";")[1:]:
                k, _, v = p.strip().partition("=")
                if k.lower() == "charset" and v.strip('"'):
                    charset = v.strip('"')
            try:
                pairs = parse_qsl((body or b"").decode("ascii", "replace"), keep_blank_values=True,
                                  encoding=charset, errors="replace")
            except LookupError:         # a charset Python doesn't know
                pairs = parse_qsl((body or b"").decode("ascii", "replace"), keep_blank_values=True,
                                  errors="replace")
            more["form"] = [{"name": n, "value": v} for n, v in pairs]
            more["from"] = page
            why = " (a form, through the browser)"
        cookies = browser_cookies(self.headers.get_all("Cookie") or [])
        if cookies:
            more["cookies"] = cookies
        snap = BRIDGE.ask(self.path, Config.snapshot_wait, **more)
        if snap is None:
            if BRIDGE.gone():
                self.reply(504, "webgate: %s\n" % BRIDGE.why())
            else:                       # (Cloudflare's check, or a slow page: EWeb says it didn't get through)
                self.reply(504, "webgate: the browser didn't finish %s in %d s\n" % (u.hostname, Config.snapshot_wait),
                           extra=(("X-Gateway-Check", "failed"),))
            return
        if snap.get("challenge"):
            # Cloudflare's check, which wants a click: as a check, which EWeb
            # knows by its cf-mitigated, with live view to click it
            self.send_snap(snap, self.path, " (Cloudflare's check wants a click)", status=403,
                           extra=(("cf-mitigated", "challenge"), ("X-Gateway-Check", "click")))
            return
        self.send_snap(snap, self.path, why)

    def send_snap(self, snap, url, why=" (a snapshot)", status=200, extra=()):
        """a snapshot to the Atari, with the address it came from (its
        <base href> says the same for the page's own links)"""
        body = (snap.get("html") or "").encode("utf-8")
        packed = "gzip" in (self.headers.get("Accept-Encoding") or "").lower()
        if packed:
            body = gzip.compress(body, 6)
        self.send_response(status)
        for k, v in extra:
            self.send_header(k, v)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        if packed:
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Gateway-Snapshot-URL", snap.get("url") or url)
        if PRESS_PAGE.match(str(snap.get("press") or "")):
            # the page as it stands in the browser's tab, whose presses
            # are done there (POST http://webgate/press)
            self.send_header("X-Gateway-Press-Page", snap["press"])
        self.end_headers()
        self.wfile.write(body)
        self.note(status, len(body), why)

    def press(self, body):
        """POST http://webgate/press, page=TOKEN&el=N (EWeb's protocol,
        decided 7 Dec 2026: EWeb's docs/DESIGN.md, "Presses in a
        snapshot"): element N of the snapshot TOKEN, which the page's
        scripts take a press of (data-gw-press), clicked in the browser's
        tab. The answer: what changed (application/x-gateway-changes), GO
        and the address it went to (whose snapshot is kept for the Atari's
        next snapshot request of it), 409 when the tab is on another page,
        404 when there is no such element or nothing changed (the click is
        then EWeb's own). The log names the host and the outcome only"""
        if not Config.browser:
            self.reply(404, "webgate: presses need the Gateway's browser (webgate --browser)\n")
            return
        q = dict(parse_qsl((body or b"").decode("ascii", "replace")))
        page, el = q.get("page", ""), q.get("el", "")
        if not PRESS_PAGE.match(page) or not el.isdigit() or len(el) > 9:
            self.reply(400, "webgate: expected page=TOKEN&el=N\n")
            return
        more = {"press": {"page": page, "el": int(el)}}
        cookies = browser_cookies(self.headers.get_all("Cookie") or [])
        if cookies:
            more["cookies"] = cookies
        got = BRIDGE.ask("", Config.snapshot_wait, **more)
        if got is None:
            self.reply(504, "webgate: %s\n" % BRIDGE.why())
            return
        host = urlsplit(str(got.get("url") or "")).hostname or "-"
        self.where = host
        if got.get("gone"):
            self.reply(409, "webgate: the browser is on another page\n")
            return
        if got.get("html") is not None:
            # it went to a page (or changed more than a part says): its
            # snapshot kept for the Atari, which asks for it next; only an
            # address the browser may open (7.3)
            url = str(got.get("url") or "")
            if not self.browser_may_open(url, quiet=True):
                self.reply(403, "webgate: won't show that page\n")
                return
            PRESSED.keep(self.client_address[0], url, got)
            out = b"EWEB-CHANGES 1\nGO " + url.encode("utf-8", "replace") + b"\n"
            self.send_body(200, out, PRESS_TYPE)
            self.note(200, len(out), " (a press: GO)")
            return
        changes = got.get("changes") or []
        out = [b"EWEB-CHANGES 1\n"]
        for c in changes[:PRESS_MOST] if isinstance(changes, list) else []:
            try:
                path, tag, html = str(c["path"]), str(c["tag"]), str(c["html"]).encode("utf-8")
            except (KeyError, TypeError):
                continue
            if not re.fullmatch(r"\d+(\.\d+)*", path) or not re.fullmatch(r"[A-Za-z][A-Za-z0-9:_-]{0,40}", tag):
                continue
            out.append(b"R %s %s %d\n" % (path.encode(), tag.lower().encode(), len(html)) + html + b"\n")
        if len(out) == 1:
            self.reply(404, "webgate: nothing to press there\n")
            return
        data = b"".join(out)
        packed = "gzip" in (self.headers.get("Accept-Encoding") or "").lower()
        self.send_response(200)
        self.send_header("Content-Type", PRESS_TYPE)
        if packed:
            data = gzip.compress(data, 6)
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)
        # (how long the page took to be quiet, and why the answer grew, if it
        # did: the press's own numbers, never what it changed)
        ms = got.get("ms")
        ms = " in %d ms" % ms if isinstance(ms, int) and 0 <= ms < 10 ** 6 else ""
        why = {"parts": ", too many parts: what holds them", "half": ", over half the page: the body"}.get(got.get("why"), "")
        self.note(200, len(data), " (a press: %d changed%s%s)" % (len(out) - 1, ms, why))

    def pass_on(self, resp, conn, u, port, first=b"", extra=()):
        """the answer to the Atari as it comes, a piece at a time (first:
        the start of its body, read already; extra: more headers)"""
        clen = resp.getheader("Content-Length")
        known = clen is not None and clen.strip().isdigit() and resp.chunked is False
        empty = self.command == "HEAD" or resp.status in (204, 304) or 100 <= resp.status < 200
        self.send_response(resp.status, resp.reason)
        for k, v in resp.getheaders():
            if theirs(k):
                self.send_header(k, v)
        tls = tls_of(conn)
        if tls:
            self.send_header("X-Gateway-TLS", tls)
        for k, v in extra:
            self.send_header(k, v)
        if empty:
            self.send_header("Content-Length", "0")
        elif known:
            self.send_header("Content-Length", clen.strip())
        else:
            self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        sent = 0
        try:
            while not empty:
                piece, first = first or resp.read(PIECE), b""
                if not piece:
                    break
                sent += len(piece)
                self.wfile.write(piece if known else b"%x\r\n%s\r\n" % (len(piece), piece))
            if not empty and not known:
                self.wfile.write(b"0\r\n\r\n")
            resp.read()
        except (OSError, http.client.HTTPException):
            # the server or the Atari went away halfway: neither connection
            # can carry another answer
            UP.drop(u.scheme, u.hostname, port)
            self.close_connection = True
        if resp.will_close:
            UP.drop(u.scheme, u.hostname, port)
        self.note(resp.status, sent)


LIVE = {}           # EWeb's page size (page), and the last picture's place and scale (ox, oy, full, pic)
LIVE_VIEW = (1024, 768)     # the browser's view when EWeb gives no size (as the screen was before 1.16)
LIVE_ROW = 30               # the Go to row above the picture, in EWeb's first screen



LIVE_N = threading.Lock()


def live_n():
    """a number for this page's picture, one no earlier page had: the time
    in tenths of a second (so that EWeb's cache keeps no older picture after
    a restart), and one more than the last when two pages come in the same
    tenth (without Nagle's waits they do, and the second showed the first
    one's picture)"""
    with LIVE_N:
        n = max(int(time.time() * 10), LIVE.get("last_n", 0) + 1)
        LIVE["last_n"] = n
    return n

def live_shot():
    """the browser's screen now ({"pic", "w", "ox", "oy", "areas", "typing"}),
    its place and scale kept for the clicks on it, or None"""
    vw, vh, pw = live_size()
    r = BRIDGE.ask("", 20, shot=pw, w=vw, h=vh, quality=Config.live_quality)
    if r and r.get("pic"):
        # where the picture is on the X screen, and how much smaller
        LIVE.update(full=r.get("w") or pw, pic=min(pw, r.get("w") or pw), ox=r.get("ox", 0), oy=r.get("oy", 0))
    return r


def live_map(shot):
    """the picture's links as <area>s (the extension's boxes, in the page's
    CSS px from the view's corner, made the picture's px): a click on one is
    a click at its middle, as a click on the picture is a click where it is"""
    if not shot or not shot.get("areas"):
        return ""
    full = shot.get("w") or 0
    pic = LIVE.get("pic") or full
    dpr = shot.get("dpr") or 1
    if not full or not pic:
        return ""
    k = dpr * pic / float(full)         # CSS px to the picture's px
    out = []
    for b in shot["areas"][:400]:
        try:
            x0, y0 = int(b[0] * k), int(b[1] * k)
            x1, y1 = int((b[0] + b[2]) * k), int((b[1] + b[3]) * k)
        except (TypeError, ValueError, IndexError):
            continue
        if x1 - x0 < 2 or y1 - y0 < 2:
            continue
        out.append('<area shape=rect coords="%d,%d,%d,%d" href="http://webgate/live/click?at.x=%d&amp;at.y=%d" alt="">'
                   % (x0, y0, x1, y1, (x0 + x1) // 2, (y0 + y1) // 2))
    return "\n".join(out)


def live_size():
    """(the browser's view width and height, the picture's width): EWeb's
    page (LIVE["page"]: W, H) as the view at 1:1, PW = W less the body's
    margin and the picture's border, VH = three of its screens less the
    Go to row; else today's 1024x768 made live_width wide"""
    if "page" not in LIVE:
        return LIVE_VIEW[0], LIVE_VIEW[1], Config.live_width
    w, h = LIVE["page"]
    pw = max(320, min(1260, w - 10))
    vh = 3 * max(200, min(1000, h - 40)) - LIVE_ROW
    return pw, vh, pw


# live view's keys: what EWeb's buttons send, what xdotool presses
LIVE_KEYS = {"enter": "Return", "tab": "Tab", "backspace": "BackSpace", "esc": "Escape",
             "up": "Page_Up", "down": "Page_Down", "back": "alt+Left", "reload": "F5"}

LIVE_SCREEN = """<form action="http://webgate/live/click"><input type=image name=at width=%(w)d
 height=%(h)d src="http://webgate/live/shot.jpg?n=%(n)d" alt="the Gateway's browser" usemap="#live"></form>
<map name=live>%(map)s</map>"""

# a field of the browser's page has the keyboard: EWeb sends what is typed
# there (/live/type)
LIVE_TYPING = '<meta name="aera-live" content="typing">'

LIVE_NONE = """<p><b>The Gateway's browser has no page open yet.</b> Put an address in the field above and
 choose Go to; then its screen shows here, and a click on it is a click there.</p>"""

LIVE_GONE = """<p><b>%(why)s.</b></p>"""

LIVE_PAGE = """<!DOCTYPE html><html><head><meta charset=utf-8>%(meta)s<title>Live: %(title)s</title>
<style>body{margin:4px;font-family:sans-serif;background:#fff}form{display:inline;margin:0}
p{margin:4px 0}input[type=image]{border:1px solid #888}</style></head><body>
<p><form action="http://webgate/live"><input name=url size=40 value="%(url)s">
 <input type=submit value="Go to"></form></p>
%(screen)s
<p><form action="http://webgate/live/type"><input name=t size=40> <input type=submit value=Type>
 <input type=submit name=enter value="Type and Enter"></form></p>
<p><form action="http://webgate/live/key"><button name=k value=enter>Enter</button>
 <button name=k value=tab>Tab</button> <button name=k value=backspace>Backspace</button>
 <button name=k value=esc>Esc</button> <button name=k value=up>Page up</button>
 <button name=k value=down>Page down</button> <button name=k value=back>Back</button>
 <button name=k value=reload>Reload</button></form>
 <a href="http://webgate/live?n=%(n)d">Picture again</a> &middot; <a href="http://webgate/live/page">As a page</a></p>
</body></html>
"""


def _local(addr):
    """the Pi itself (127.0.0.1, ::1): the only one its browser's proxy serves"""
    ip = aeragate._ip(addr)
    return ip is not None and ip.is_loopback


class ExtHandler(Handler):
    """127.0.0.1 only. webgate-ext talks here (/next, /config, /shot,
    /snapshot), and the Pi's browser goes out through here, as through
    a proxy (--proxy-server): its pages and what they load in proxy form,
    https and websockets as CONNECT tunnels. Every connection is made by
    webgate to the address it checked, so the browser reaches the home
    network only with --allow-local, whatever a name's answer says (7.3)."""
    for_browser = True

    def answer(self, status, body=b"", ctype="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def from_a_page(self):
        """Is this bridge request from a page the browser opened (an <img>,
        a fetch, a form), not from webgate-ext? Pages can't set these
        headers, and Chromium always sends Sec-Fetch-Site to 127.0.0.1;
        the extension's own say "none" and chrome-extension://."""
        site, origin = self.headers.get("Sec-Fetch-Site"), self.headers.get("Origin")
        if (site is not None and site != "none") or (origin is not None and not origin.startswith("chrome-extension://")):
            self.answer(403)
            return True
        return False

    def do_GET(self):
        if not self.path.startswith("/"):
            self.proxy()            # the browser, going out
            return
        if self.from_a_page():
            return
        if self.path.startswith("/config"):
            # what the extension blocks: the home network, unless --allow-local
            self.answer(200, json.dumps({"allow_local": Config.allow_local}).encode())
            return
        if self.path.startswith("/next"):
            w = BRIDGE.next()
            if w is None:
                self.answer(204)
            else:
                self.answer(200, json.dumps(w).encode())
        else:
            self.answer(404)

    def do_POST(self):
        if not self.path.startswith("/"):
            self.proxy()
            return
        if self.from_a_page():
            return
        n = int(self.headers.get("Content-Length") or 0)
        data = self.rfile.read(n) if n else b""
        q = urlsplit(self.path)
        if q.path == "/shot":
            a = parse_qs(q.query)
            def num(k):
                v = a.get(k, ["0"])[0]
                return int(v) if v.lstrip("-").isdigit() else 0
            shot = {"pic": data, "w": num("w"), "ox": max(0, num("ox")), "oy": max(0, num("oy")),
                    "why": a.get("why", [""])[0]}
            try:
                # the page's links and fields in the view (CSS px), and
                # whether a field has the keyboard (X-Live-Areas, JSON)
                more = json.loads(self.headers.get("X-Live-Areas") or "{}")
                if isinstance(more, dict):
                    shot.update(areas=[b for b in more.get("areas") or [] if isinstance(b, list) and len(b) == 4],
                                typing=bool(more.get("typing")), dpr=min(16.0, max(0.25, float(more.get("dpr") or 1))))
            except (ValueError, TypeError):
                pass
            BRIDGE.give(a.get("id", [""])[0], shot)
            self.answer(200, b"{}")
            return
        if q.path != "/snapshot" or not q.query.startswith("id="):
            self.answer(404)
            return
        try:
            snap = json.loads(data.decode("utf-8"))
        except ValueError:
            self.answer(400)
            return
        BRIDGE.give(q.query[3:], snap)
        self.answer(200, b"{}")

    def do_HEAD(self):
        self.proxy()

    do_PUT = do_DELETE = do_OPTIONS = do_PATCH = do_HEAD

    def do_CONNECT(self):
        """a tunnel for the browser (https, websockets), to the address
        webgate checked: one look-up, and the connection to what it said"""
        if not _local(self.client_address[0]):
            self.reply(403, "webgate: this address may not use the gateway\n")
            return
        host, _, port = self.path.rpartition(":")
        host = host.strip("[]")
        if not host or not port.isdigit():
            self.reply(400, "webgate: expected CONNECT host:port\n")
            return
        port = int(port)
        self.where = "%s:%d" % (host, port)
        try:
            up = aeragate.connect(host, port, Config.timeout, Config.allow_local)
        except aeragate.HomeNetwork:
            self.reply(403, "webgate: won't connect to the local network (%s)\n" % host)
            return
        except (socket.gaierror, UnicodeError, ValueError):
            self.reply(502, "webgate: can't find %s\n" % host)
            return
        except OSError as e:
            self.reply(504 if isinstance(e, socket.timeout) else 502, "webgate: can't reach %s (%s)\n" % (host, e))
            return
        self.close_connection = True
        try:
            self.send_response(200, "Connection established")
            self.end_headers()
            self.note(200, 0, " (a tunnel)")
            aeragate.relay(self.connection, up, 300, 60)
        except OSError:
            pass
        finally:
            up.close()


def parser():
    """the command line (aera-gateway reads a service's settings with it)"""
    ap = argparse.ArgumentParser(description="HTTP and HTTPS gateway for EWeb on the Atari")
    ap.add_argument("--port", type=int, default=8280)
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--allow", action="append", default=[],
                    help="only this Atari's address may use the gateway (may repeat)")
    ap.add_argument("--allow-local", action="store_true",
                    help="also forward to servers on the local network")
    ap.add_argument("--cafile", help="check servers against these root certificates, not the Pi's")
    ap.add_argument("--browser", action="store_true",
                    help="snapshots: the Pi's Chromium with webgate-ext is running")
    ap.add_argument("--browser-port", type=int, default=8281, help="where webgate-ext asks (127.0.0.1 only)")
    ap.add_argument("--pens-socket", default="/run/webgate-pens.sock",
                    help="aerapens' socket, for pictures as the Atari's pens (not there: none)")
    ap.add_argument("--js-socket", default="/run/webgate-js.sock",
                    help="aerajsc's socket, for scripts compiled for EWeb (not there: none)")
    ap.add_argument("--insecure", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("-v", "--verbose", action="store_true")
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    Config.allow = a.allow
    Config.allow_local = a.allow_local
    Config.verbose = a.verbose
    Config.cafile = a.cafile
    Config.insecure = a.insecure
    Config.browser = a.browser
    Config.browser_port = a.browser_port
    Config.pens_socket = a.pens_socket
    Config.js_socket = a.js_socket
    srv = ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.daemon_threads = True
    if a.browser:
        ext = ThreadingHTTPServer(("127.0.0.1", a.browser_port), ExtHandler)
        ext.daemon_threads = True
        threading.Thread(target=ext.serve_forever, daemon=True).start()
    aeragate.say("webgate %s listening on %s:%d" % (VERSION, a.bind, a.port))
    # once, at the start: which aerapens makes pens, if any
    PENS_SEEN[0] = pens_which()
    aeragate.say("webgate: pictures as pens by %s" % PENS_SEEN[0] if PENS_SEEN[0] else
                 "webgate: no pictures as pens (nothing answers on %s)" % Config.pens_socket)
    JS_SEEN[0] = js_which()
    aeragate.say("webgate: scripts compiled by %s" % JS_SEEN[0] if JS_SEEN[0] else
                 "webgate: no scripts compiled (nothing answers on %s)" % Config.js_socket)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
