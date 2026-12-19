# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Word documents (.doc, .docx) made PDFs by aera-word, LibreOffice on the
Pi (decided 3 Dec 2026), for the Library (eftpgate) and pdfgate: which
files are Word documents, and the conversion through aera-word's socket,
one at a time, a document someone waits for before the Library's
background work."""

import html
import os
import re
import socket
import threading
import time
import zipfile

SOCKET = "/run/aera-word.sock"          # a document someone waits for
SOCKET_BG = "/run/aera-word-bg.sock"    # the Library's background work (Nice 19, idle I/O)
SECONDS = 120                           # a document's time (decided 3 Dec 2026)
OLE = b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1"
NAMES = (".doc", ".docx")


class WordError(Exception):
    """not made: the words for the Atari"""


class PutOff(Exception):
    """background work that gave way (to a document someone waits for) or
    was stopped: to be done again later"""


def is_word(path, name=None):
    """a .doc with OLE's bytes or a .docx that is a zip with
    word/document.xml, by its name and its bytes"""
    n = (name or path).lower()
    if not n.endswith(NAMES):
        return False
    try:
        with open(path, "rb") as f:
            head = f.read(8)
    except OSError:
        return False
    if n.endswith(".doc"):
        return head == OLE
    if not head.startswith(b"PK\x03\x04"):
        return False
    try:
        with zipfile.ZipFile(path) as z:
            return "word/document.xml" in z.namelist()
    except (zipfile.BadZipFile, OSError):
        return False


TEXT_MOST = 4 << 20             # the text read from one document (bytes of XML: 50 MB unpacked at most)
_PARA = re.compile(r"</w:p>|<w:br\b[^>]*/>|<w:cr\b[^>]*/>")
_TAB = re.compile(r"<w:tab\b[^>]*/>")
_TAG = re.compile(r"<[^>]*>")


def docx_text(path):
    """the words of a .docx as they stand (word/document.xml and its notes),
    paragraphs on their own lines, read here without LibreOffice (decided 19
    Dec 2026: a Word file is searchable as it was stored, its PDF made only
    when EPDF asks); None when it isn't one that can be read"""
    out = []
    try:
        with zipfile.ZipFile(path) as z:
            for name in ("word/document.xml", "word/footnotes.xml", "word/endnotes.xml"):
                try:
                    info = z.getinfo(name)
                except KeyError:
                    continue
                if info.file_size > (50 << 20):
                    continue
                xml = z.read(name)[:TEXT_MOST].decode("utf-8", "replace")
                xml = _PARA.sub("\n", _TAB.sub("\t", xml))
                out.append(html.unescape(_TAG.sub("", xml)))
    except (zipfile.BadZipFile, OSError, RuntimeError, NotImplementedError, ValueError):
        return None
    text = "\n".join(out).strip()
    return text or None


def docx_pages(path):
    """the page count Word wrote in a .docx (docProps/app.xml), or None: an
    estimate until EPDF has opened it and its PDF says"""
    try:
        with zipfile.ZipFile(path) as z:
            xml = z.read("docProps/app.xml")[:65536].decode("utf-8", "replace")
    except (zipfile.BadZipFile, OSError, KeyError, RuntimeError, NotImplementedError, ValueError):
        return None
    m = re.search(r"<Pages>\s*(\d{1,4})\s*</Pages>", xml)
    return int(m.group(1)) or None if m else None


def word_file(path):
    """a Word document by its bytes alone, whatever its name (pdfgate's
    body)"""
    try:
        with open(path, "rb") as f:
            head = f.read(8)
    except OSError:
        return False
    if head == OLE:
        return True
    if not head.startswith(b"PK\x03\x04"):
        return False
    try:
        with zipfile.ZipFile(path) as z:
            return "word/document.xml" in z.namelist()
    except (zipfile.BadZipFile, OSError):
        return False


def word_bytes(data):
    """the same, for a document in memory (pdfgate's body)"""
    if data.startswith(OLE):
        return True
    if not data.startswith(b"PK\x03\x04"):
        return False
    import io
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            return "word/document.xml" in z.namelist()
    except (zipfile.BadZipFile, OSError):
        return False


class Converter:
    """aera-word through its sockets; one conversion at a time in this
    process. A document someone waits for goes first: background work
    waits while one waits or runs, and one under way is put off (its
    connection closed: aera-word stops LibreOffice) for it"""

    def __init__(self, sock=SOCKET, sock_bg=SOCKET_BG, seconds=SECONDS):
        self.sock, self.sock_bg, self.seconds = sock, sock_bg, seconds
        self.cond = threading.Condition()
        self.busy = None                # None, "fg" or "bg"
        self.waiting = 0                # documents someone waits for, not started yet
        self.put_off = threading.Event()

    def available(self):
        """aera-word is installed here (its socket is there)"""
        return os.path.exists(self.sock)

    def to_pdf(self, src, dst, beat=None, background=False, stop=None):
        """the document at src made a PDF at dst; beat() at least every 20
        seconds while it waits or works. WordError with the Atari's words
        if not; PutOff when background work gave way, or stop was set"""
        with self.cond:
            if background:
                while self.busy or self.waiting:
                    if stop is not None and stop.is_set():
                        raise PutOff("stopped")
                    self.cond.wait(5)
                self.put_off.clear()
            else:
                self.waiting += 1
                try:
                    while self.busy:
                        if self.busy == "bg":
                            self.put_off.set()
                        self.cond.wait(10)
                        if beat:
                            beat()
                finally:
                    self.waiting -= 1
            self.busy = "bg" if background else "fg"
        try:
            self._convert(src, dst, beat, self.sock_bg if background else self.sock,
                          (self.put_off, stop) if background else ())
        finally:
            with self.cond:
                self.busy = None
                self.cond.notify_all()

    def _convert(self, src, dst, beat, path, give_way):
        if not os.path.exists(path):
            raise WordError("no LibreOffice on the Gateway")
        c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            try:
                c.connect(path)
            except OSError:
                raise WordError("no LibreOffice on the Gateway") from None
            with open(src, "rb") as f:
                while True:
                    buf = f.read(65536)
                    if not buf:
                        break
                    c.sendall(buf)
            c.shutdown(socket.SHUT_WR)
            start = last = time.monotonic()
            c.settimeout(1)
            got = bytearray()
            while True:
                now = time.monotonic()
                if now - start > self.seconds + 15:
                    raise WordError("the Word file took too long")
                if any(e is not None and e.is_set() for e in give_way):
                    raise PutOff("put off")
                if beat and now - last >= 20:
                    last = now
                    beat()
                try:
                    buf = c.recv(65536)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not buf:
                    break
                got += buf
        finally:
            c.close()
        head, _, body = bytes(got).partition(b"\n")
        if head == b"ok" and body.startswith(b"%PDF-"):
            tmp = dst + ".part"
            with open(tmp, "wb") as f:
                f.write(body)
            os.replace(tmp, dst)
            return
        if head.startswith(b"error "):
            raise WordError(head[6:].decode("utf-8", "replace")[:120])
        raise WordError("LibreOffice couldn't read it")
