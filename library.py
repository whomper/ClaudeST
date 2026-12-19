# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""library - the Library, the family's Document Repository on the Pi
(decided 1 Dec 2026; its protocol is EPDF's docs/LIBRARY.md, reviewed by
EFTP, eftpgate's owner), served by eftpgate as a site of its own: USER
library.

The Library is a folder tree on the Pi (eftpgate --library ROOT). Each
document is one PDF in it, its master. The Atari is sent an optimised copy,
a variant, made from the master by aerapdf for the options the Atari names
(pdfgate's, the same checks), and kept in ROOT/.aera/variants/. The index
is STATE/library.db: SQLite with FTS5 (Python's own), each document's id
(the same through renames and moves), path, size, time, version (one up at
every store), pages, title and kind, and each page's text for searching.
ROOT/.aera/ is the Pi's own: never listed, never written by the Atari but
for its edit's files.

This module is the Library and its backend; eftpgate.py is the FTP side
(its SITE commands, 112 progress lines and the Library's rules for RETR,
STOR, DELE and RNFR). Standard Python 3 only; aerapdf, pdftext and pdfedit
built from pdf/ (EPDF's sources).
"""

import binascii
import ctypes
import ctypes.util
import hashlib
import json
import os
import posixpath
import re
import secrets
import select
import shutil
import sqlite3
import subprocess
import threading
import time
import unicodedata

import word as wordmod

KINDS = ("master", "master-pages", "optimised")
AERA = ".aera"                  # ROOT/.aera: the Pi's own
CR_LF = re.compile(r"[\r\n]")
# a new name (STOR, MKD, RNTO; decided 2 Dec 2026, EPDF's docs/LIBRARY.md
# "Long names"): up to 127 characters of UTF-8 as given, without the
# characters a PC or a Mac can't take in a name (the share), nor control ones
NAME_MOST = 127
VERSIONS_KEPT = 5               # a document's replaced masters kept in the trash (decided 3 Dec 2026)
NAME_BAD = re.compile(r'[\\/:*?"<>|\x00-\x1f\x7f]')
TOKEN = re.compile(r"[0-9a-f]{16}")
EDIT_FILE = re.compile(r"/\.aera/edit/([0-9a-f]{16})-([1-9][0-9]{0,2})\.pdf")
RESCAN = 300                    # seconds between checks of the tree against the index (with inotify)
RESCAN_BLIND = 50               # the same without inotify: a file dropped in is found within a minute
SETTLE = 5                      # seconds a file's size and time hold still before it is taken (still being copied)
QUIET = 2                       # seconds without a change in the tree before it is checked
# what a PC or a Mac leaves in a shared folder: never a document
LITTER = re.compile(r"^(\..*|Thumbs\.db|desktop\.ini|Icon\r)$", re.I)
LOGIN_RESCAN = 60               # a login checks the tree when the last check is older than this
LOGIN_WAIT = 10                 # seconds a login waits for that check, at most
# (translate: each page's text also translated, by translategate on the Pi,
# as pdfgate's translate=; a translated copy is a variant of its own:
# decided 7 Dec 2026, EPDF's request, so that text the Atari's characters
# lack is translated from the document itself)
VARIANT_OPTIONS = ("pages", "photos", "pictures", "page_width", "picture_width", "double", "pens", "column", "aspect",
                   "thumbs", "keep", "translate", "truecolour")


LOCKED = "locked"                # Tools.index: a PDF that needs a password
LIST_MOST = 50                  # lines a request at most (SITE SEARCH, FIND, TRASH LIST)
RECENT_MOST = 50                # SITE FIND RECENT: the last documents opened
STATES = ("ready", "making", "locked")    # AERA.state, in SITE SORT state's order
DOC_COLS = "id, path, size, mtime, version, pages, title, kind, plain, locked, conv, added, opened"


class Watcher:
    """the tree's changes as Linux tells them (inotify, through ctypes:
    standard Python), so that a file dropped into the folder by any means
    (the share, a copy on the Pi) is found within seconds (decided 2 Dec
    2026). make() is None where there is no inotify: the tree is then
    checked every RESCAN_BLIND seconds"""
    MASK = 0x8 | 0x40 | 0x80 | 0x100 | 0x200 | 0x400 | 0x800 | 0x4   # close-write, moves, create, delete, attrib
    ONLYDIR = 0x01000000

    def __init__(self, libc, fd):
        self.libc, self.fd, self.watched = libc, fd, set()

    @classmethod
    def make(cls):
        try:
            libc = ctypes.CDLL(ctypes.util.find_library("c") or "libc.so.6", use_errno=True)
            fd = libc.inotify_init1(0o4000 | 0o2000000)     # IN_NONBLOCK | IN_CLOEXEC
        except (OSError, AttributeError):
            return None
        return cls(libc, fd) if fd >= 0 else None

    def add(self, dirs):
        """watch these folders too (each check of the tree gives them all)"""
        for d in dirs:
            if d not in self.watched and \
                    self.libc.inotify_add_watch(self.fd, os.fsencode(d), self.MASK | self.ONLYDIR) >= 0:
                self.watched.add(d)

    def forget(self, gone):
        self.watched -= set(gone)

    def wait(self, seconds):
        """True if the tree changed within seconds (the news read and dropped)"""
        try:
            ready = select.select([self.fd], [], [], seconds)[0]
        except (OSError, ValueError):
            return False
        if not ready:
            return False
        while True:
            try:
                if not os.read(self.fd, 65536):
                    break
            except BlockingIOError:
                break
            except OSError:
                break
        return True


class LibError(Exception):
    """a reply for the Atari: code and words"""

    def __init__(self, code, text):
        super().__init__(text)
        self.code = code
        self.text = text


def norm(vpath):
    """a virtual path, absolute and normal ("//x" and "x" are "/x": POSIX's
    normpath keeps a leading "//")"""
    return posixpath.normpath("/" + vpath.lstrip("/"))


def is_pdf(path):
    try:
        with open(path, "rb") as f:
            return f.read(1024).lstrip(b"\x00\t\n\r ").startswith(b"%PDF-")
    except OSError:
        return False


def is_picture(path, name=None):
    """a JPEG by its name and its bytes: one the Library makes into a PDF
    with aerapdf (EPDF opens it, decided 3 Dec 2026); other pictures stay
    plain files"""
    if not (name or path).lower().endswith((".jpg", ".jpeg")):
        return False
    try:
        with open(path, "rb") as f:
            return f.read(3) == b"\xff\xd8\xff"
    except OSError:
        return False


def kind_by_bytes(path):
    """master, master-pages or optimised, by the catalog's /AERA entry
    (EPDF's converted PDF: docs/CONVERTED-PDF.md), when pdftext doesn't say"""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return "master"
    if b"/AERA" not in data:
        return "master"
    return "master-pages" if b"/Original" in data else "optimised"


def fts_query(words):
    """the Atari's words as an FTS5 query: each word a phrase of its own,
    all of them wanted (no operator of FTS5's from what was typed)"""
    toks = [w for w in re.findall(r"\w+", words, re.UNICODE)][:16]
    return " ".join('"%s"' % t.replace('"', '""') for t in toks)


class Tools:
    """the programs the Library runs: aerapdf (variants), pdftext (the
    index's text), pdfedit (SITE EDIT)"""

    def __init__(self, aerapdf, pdftext, pdfedit, fonts):
        self.aerapdf, self.pdftext, self.pdfedit, self.fonts = aerapdf, pdftext, pdfedit, fonts
        self.keeps = {}                 # (aerapdf, its mtime) -> it has --keep-password

    def keeps_password(self):
        """aerapdf writes a protected master's copy under its password
        (--keep-password, EPDF 2.61): asked once for each aerapdf"""
        try:
            k = (self.aerapdf, os.stat(self.aerapdf).st_mtime)
        except OSError:
            return False
        if k not in self.keeps:
            try:
                r = subprocess.run([self.aerapdf, "--keep-password", "in.pdf", "out.pdf"], stdin=subprocess.DEVNULL,
                                   capture_output=True, timeout=20)
                self.keeps[k] = b"needs --password-fd" in r.stderr
            except (OSError, subprocess.SubprocessError):
                self.keeps[k] = False
        return self.keeps[k]

    def index(self, path):
        """(pages, kind, title, [each page's text]) of a PDF, LOCKED for one
        that needs a password (pdftext's exit 5, as aerapdf's), or None"""
        try:
            r = subprocess.run([self.pdftext, "--index", path], stdin=subprocess.DEVNULL, capture_output=True,
                               timeout=600)
        except (OSError, subprocess.SubprocessError):
            return None
        if r.returncode == 5:
            return LOCKED
        out = r.stdout.decode("utf-8", "replace")
        head, _, rest = out.partition("\n")
        m = re.match(r"pages (\d+) kind (master|master-pages|optimised)(?: title ?(.*))?$", head)
        if r.returncode == 0 and m:
            texts = rest.split("\f")[1:] if "\f" in rest else []
            return int(m.group(1)), m.group(2), (m.group(3) or "").strip(), texts
        return self.index_by_page(path)        # (a pdftext without --index takes it for a file's name)

    def index_by_page(self, path, most=5000):
        """the same from a pdftext without --index (EPDF 2.51's): one run a
        page, until the reader says the page isn't there"""
        texts = []
        for n in range(1, most + 1):
            try:
                r = subprocess.run([self.pdftext, path, str(n)], stdin=subprocess.DEVNULL, capture_output=True,
                                   timeout=120)
            except (OSError, subprocess.SubprocessError):
                return None
            if r.returncode != 0 or b"not read" in r.stderr:     # (past the last page: "page N not read")
                if n == 1:
                    return None
                break
            texts.append(r.stdout.decode("utf-8", "replace"))
        return len(texts), kind_by_bytes(path), "", texts


class Library:
    """the tree, the index and the variants, shared by every session"""

    def __init__(self, root, state, tools, password=None, other="keep", cache_mb=1024, pdfgate=None,
                 word=None, log=None):
        self.root = os.path.realpath(root)
        self.tools = tools
        self.password = password        # its hash (dashadmin's), or None: any password
        self.other = other              # a STOR that isn't a PDF: "refuse" (553) or "keep" (a plain file)
        self.word = word                # a word.Converter: Word files made PDFs (decided 3 Dec 2026), or None
        self.log = log or (lambda text: None)
        self.cache_bytes = cache_mb << 20
        self.flags = pdfgate.flags if pdfgate else None
        self.limits = pdfgate.limits if pdfgate else None   # (aerapdf's memory and time, as pdfgate gives them)
        self.lock = threading.RLock()
        for d in ("variants", "incoming", "trash", "edit"):
            os.makedirs(os.path.join(self.root, AERA, d), exist_ok=True)
        self.db = sqlite3.connect(os.path.join(state, "library.db"), check_same_thread=False)
        with self.lock:
            self.db.executescript("""
                CREATE TABLE IF NOT EXISTS docs (id INTEGER PRIMARY KEY, path TEXT UNIQUE NOT NULL,
                    size INTEGER, mtime REAL, version INTEGER NOT NULL DEFAULT 1, pages INTEGER,
                    title TEXT DEFAULT '', kind TEXT DEFAULT 'master', plain INTEGER DEFAULT 0,
                    indexed INTEGER DEFAULT 0);
                CREATE VIRTUAL TABLE IF NOT EXISTS text USING fts5(title, body, doc UNINDEXED, page UNINDEXED);
            """)
            cols = [r[1] for r in self.db.execute("PRAGMA table_info(docs)")]
            if "sha" not in cols:
                self.db.execute("ALTER TABLE docs ADD COLUMN sha TEXT")     # (a move known by its contents)
            self.db.execute("CREATE TABLE IF NOT EXISTS versions (doc INTEGER NOT NULL, file TEXT NOT NULL, "
                            "at REAL NOT NULL)")     # (a document's replaced masters in the trash)
            if "conv" not in cols:      # (a Word file: 0 to be made a PDF, 1 made, 2 failed for this version)
                self.db.execute("ALTER TABLE docs ADD COLUMN conv INTEGER DEFAULT 0")
            if "locked" not in cols:
                self.db.execute("ALTER TABLE docs ADD COLUMN locked INTEGER DEFAULT 0")   # (needs a password)
            if "added" not in cols:     # (AERA.added: its id's first store; known before as its time)
                self.db.execute("ALTER TABLE docs ADD COLUMN added REAL")
            if "opened" not in cols:    # (SITE FIND RECENT: its last RETR)
                self.db.execute("ALTER TABLE docs ADD COLUMN opened REAL")
            self.db.execute("UPDATE docs SET added = mtime WHERE added IS NULL")
            # (what the trash holds: a replaced master or a deleted document,
            # by its name in .aera/trash; SITE TRASH, decided 3 Dec 2026)
            self.db.execute("CREATE TABLE IF NOT EXISTS trash (file TEXT PRIMARY KEY, doc INTEGER, version INTEGER, "
                            "at REAL, pages INTEGER, size INTEGER, path TEXT, added REAL)")
            for doc, vp in self.db.execute("SELECT id, path FROM docs WHERE plain = 1").fetchall():
                if self.is_document(os.path.join(self.root, vp.lstrip("/")), pdf=False):
                    # (a plain file before 3 Dec 2026, or before LibreOffice was here)
                    self.db.execute("UPDATE docs SET plain = 0, indexed = 0 WHERE id = ?", (doc,))
            self.db.commit()
        self.changed = threading.Event()
        self.scanned = 0.0
        self.scanning = threading.Lock()
        self.unsettled = False          # the last check left a file still being copied
        self.watcher = Watcher.make()
        self.dirs = []                  # the folders the last check saw
        self.making = {}                # (id, version, variant key) -> how many are making it (AERA.state)
        self.later = []                 # SITE PREPARE LATER's queue: (id, version, options)
        self.later_go = threading.Condition(self.lock)
        self.worker = None
        self.titles = {}                # path -> its name's words (SITE FIND TITLE)

    def word_on(self):
        """Word files are documents here: aera-word is installed"""
        return self.word is not None and self.word.available()

    def is_word(self, path, name=None):
        return self.word_on() and wordmod.is_word(path, name)

    def is_document(self, path, name=None, pdf=True):
        """a PDF, a JPEG or (with aera-word) a Word file: not a plain file"""
        return (pdf and is_pdf(path)) or is_picture(path, name) or self.is_word(path, name)

    # ---- the tree
    def real(self, vpath):
        """a virtual path (/Manuals/x.pdf) -> the file in ROOT; refused when
        it leaves ROOT, by .. or a link (550)"""
        vpath = norm(vpath)
        if CR_LF.search(vpath):
            raise LibError(553, "a name with a line end")
        full = os.path.join(self.root, vpath.lstrip("/"))
        real = os.path.realpath(full)
        if real != self.root and not real.startswith(self.root + os.sep):
            raise LibError(550, "outside the Library")
        return real

    def hidden(self, vpath):
        parts = [p for p in norm(vpath).split("/") if p]
        return bool(parts) and parts[0] == AERA

    def vpath(self, real):
        return "/" + os.path.relpath(real, self.root).replace(os.sep, "/")

    def walk(self, seen_dirs=None):
        """(vpath, size, mtime, pdf) of every document file in the tree
        (seen_dirs gets its folders)"""
        for d, dirs, files in os.walk(self.root):
            if seen_dirs is not None:
                seen_dirs.append(d)
            if d == self.root:
                dirs[:] = [x for x in dirs if x != AERA]
            dirs[:] = [x for x in dirs if not CR_LF.search(x) and not LITTER.match(x)
                       and not os.path.islink(os.path.join(d, x))]
            for f in files:
                p = os.path.join(d, f)
                if CR_LF.search(f) or LITTER.match(f) or os.path.islink(p):
                    continue
                try:
                    st = os.stat(p)
                except OSError:
                    continue
                pdf = f.lower().endswith(".pdf") or self.is_document(p)
                if pdf or self.other == "keep":
                    yield self.vpath(p), st.st_size, st.st_mtime, pdf

    def scan(self):
        """the tree against the index, by size and time: new and changed
        files found (copied on by other means), those gone forgotten. The
        walk, the slow part on an SD card, holds no lock, so sessions go on;
        what it found is checked again under the lock, so a store, move or
        delete made meanwhile stands"""
        if not self.scanning.acquire(blocking=False):
            return                      # (one scan at a time; the one running will do)
        try:
            dirs = []
            found = {vp: (size, mtime, pdf) for vp, size, mtime, pdf in self.walk(dirs)}
            moves = self.find_moves(found)
            unsettled = False
            with self.lock:
                known = {r[0]: r[1:] for r in self.db.execute("SELECT path, id, size, mtime FROM docs")}
                for new, old, doc, size, mtime in moves:
                    # (moved or renamed, the contents the same: the same id; still so now?)
                    if new in known or old not in known or known[old][0] != doc or \
                            os.path.lexists(self.on_disk(old)):
                        continue
                    self.db.execute("UPDATE docs SET path = ?, size = ?, mtime = ? WHERE id = ?",
                                    (new, size, mtime, doc))
                    known[new] = (doc, size, mtime)
                    del known[old]
                for vp, (size, mtime, pdf) in found.items():
                    k = known.get(vp)
                    if k is not None and (k[1], k[2]) == (size, mtime):
                        continue
                    try:                # (as it is now, not as the walk saw it)
                        st = os.stat(self.on_disk(vp))
                    except OSError:
                        continue
                    size, mtime = st.st_size, st.st_mtime
                    if time.time() - mtime < SETTLE:
                        unsettled = True        # (still being copied: taken once it holds still)
                        continue
                    if k is None:
                        self.db.execute("INSERT INTO docs (id, path, size, mtime, plain, added) "
                                        "VALUES (?, ?, ?, ?, ?, ?)",
                                        (self.new_id(), vp, size, mtime, 0 if pdf else 1, time.time()))
                    elif (k[1], k[2]) != (size, mtime):
                        self.db.execute("UPDATE docs SET size = ?, mtime = ?, version = version + 1, "
                                        "indexed = 0, conv = 0 WHERE id = ?", (size, mtime, k[0]))
                        self.drop_variants(k[0])
                for vp, k in known.items():
                    if vp not in found and not os.path.lexists(self.on_disk(vp)):
                        self.forget(k[0])
                self.db.commit()
                self.scanned = time.time()
                self.unsettled = unsettled
                self.dirs = dirs
        finally:
            self.scanning.release()
        if self.watcher:
            self.watcher.forget(set(self.watcher.watched) - set(dirs))
            self.watcher.add(dirs)
        self.changed.set()

    def find_moves(self, found):
        """[(new path, old path, id, size, mtime)]: files new to the index
        whose contents are a document's that is gone from its place (a
        move or rename by the share or on the Pi: the same id). Hashed
        outside the lock; checked again under it"""
        with self.lock:
            rows = self.db.execute("SELECT path, id, size, mtime, sha FROM docs").fetchall()
        known = {r[0] for r in rows}
        gone = [r for r in rows if r[0] not in found]
        if not gone:
            return []
        out, taken = [], set()
        for vp, (size, mtime, _) in found.items():
            if vp in known:
                continue
            same = [g for g in gone if g[2] == size and g[1] not in taken]
            if not same:
                continue
            sha = None
            for g in same:
                if g[4]:
                    sha = sha or file_sha(self.on_disk(vp))
                    if sha != g[4]:
                        continue
                elif g[3] != mtime:     # (not hashed yet: the same size and time)
                    continue
                out.append((vp, g[0], g[1], size, mtime))
                taken.add(g[1])
                break
        return out

    def on_disk(self, vpath):
        """an indexed path's file in ROOT (the index holds only checked paths)"""
        return os.path.join(self.root, vpath.lstrip("/"))

    def scan_if_due(self):
        if time.time() - self.scanned > (RESCAN if self.watcher else RESCAN_BLIND):
            self.scan()

    def scan_at_login(self):
        """at login, the tree checked unless it was a moment ago,
        waited for at most LOGIN_WAIT seconds: a big tree goes on in the
        background, and the login isn't kept waiting"""
        def run():
            try:
                if time.time() - self.scanned > LOGIN_RESCAN:
                    self.scan()
            except (sqlite3.Error, OSError):
                pass
        t = threading.Thread(target=run, daemon=True)
        t.start()
        t.join(LOGIN_WAIT)

    def new_id(self):
        """an id no document has had that the trash still knows (under the
        lock): a restore takes its own back"""
        a = self.db.execute("SELECT max(id) FROM docs").fetchone()[0] or 0
        b = self.db.execute("SELECT max(doc) FROM trash").fetchone()[0] or 0
        return max(a, b) + 1

    def forget(self, doc):
        self.db.execute("DELETE FROM versions WHERE doc = ?", (doc,))     # (its files stay in the trash)
        self.db.execute("DELETE FROM docs WHERE id = ?", (doc,))
        self.db.execute("DELETE FROM text WHERE doc = ?", (doc,))
        self.drop_variants(doc)

    def count(self):
        with self.lock:
            return self.db.execute("SELECT count(*) FROM docs").fetchone()[0]

    def doc(self, vpath=None, doc_id=None):
        """the index's row for a path or an id: a dict, or None"""
        with self.lock:
            if doc_id is not None:
                r = self.db.execute("SELECT %s FROM docs WHERE id = ?" % DOC_COLS, (doc_id,)).fetchone()
            else:
                r = self.db.execute("SELECT %s FROM docs WHERE path = ?" % DOC_COLS, (norm(vpath),)).fetchone()
        if r is None:
            return None
        return dict(zip(DOC_COLS.split(", "), r))

    # ---- the index's text
    def index_one(self, doc):
        """one document's pages, kind, title and text into the index"""
        d = self.doc(doc_id=doc)
        if d is None:
            return
        real = os.path.join(self.root, d["path"].lstrip("/"))
        sha = file_sha(real)
        if d["plain"]:
            with self.lock:
                self.db.execute("UPDATE docs SET sha = ?, indexed = 1 WHERE id = ? AND version = ?",
                                (sha, doc, d["version"]))
                self.db.commit()
            return
        picture = is_picture(real)
        word = not picture and self.is_word(real)
        made = self.word_pdf(d) if word else None
        if word and not os.path.exists(made):
            made = None
        got = None if picture or (word and not made) else self.tools.index(made or real)
        native = written = None
        if word and not made and real.lower().endswith(".docx"):
            native = wordmod.docx_text(real)        # (its words read here: no PDF made for the index)
            written = wordmod.docx_pages(real)      # (the pages Word counted, until its PDF says)
        locked = got == LOCKED
        if picture:
            # (a JPEG: one page, indexed by its name alone; decided 3 Dec 2026)
            pages, kind, title, texts = 1, "picture", "", []
        elif word:
            # (a Word file: by its name until LibreOffice has made it a PDF,
            # then by that PDF's pages; decided 3 Dec 2026)
            pages, kind, title, texts = (written if native else None, "word", "", [native] if native else []) if got is None or locked else \
                (got[0], "word", got[2], got[3])
        elif got is None or locked:
            # (a protected master: indexed by its name alone, no text and no
            # title from it, AERA.locked=1; decided 1 Dec 2026)
            pages, kind, title, texts = None, "master" if locked else kind_by_bytes(real), "", []
        else:
            pages, kind, title, texts = got
        with self.lock:
            now = self.doc(doc_id=doc)
            if now is None or now["version"] != d["version"]:
                return                  # (it changed meanwhile: the next pass)
            self.db.execute("DELETE FROM text WHERE doc = ?", (doc,))
            self.db.execute("INSERT INTO text (title, body, doc, page) VALUES (?, ?, ?, 0)",
                            (title or posixpath.basename(d["path"]), "", doc))
            self.db.executemany("INSERT INTO text (title, body, doc, page) VALUES ('', ?, ?, ?)",
                                [(t, doc, i + 1) for i, t in enumerate(texts) if t.strip()])
            self.db.execute("UPDATE docs SET pages = ?, kind = ?, title = ?, sha = ?, locked = ?, indexed = 1 "
                            "WHERE id = ?", (pages, kind, title, sha, 1 if locked else 0, doc))
            if made:
                self.db.execute("UPDATE docs SET conv = 1 WHERE id = ?", (doc,))
            self.db.commit()

    def index_waiting(self, stop=None):
        while stop is None or not stop.is_set():
            with self.lock:
                r = self.db.execute("SELECT id FROM docs WHERE indexed = 0 LIMIT 1").fetchone()
            if r is None:
                return
            self.index_one(r[0])

    def indexer(self, stop):
        """the background: the tree checked when it changes (inotify: once
        it has been quiet a moment), every few minutes besides, and what's
        new read into the index; a file still being copied is looked at
        again once it may have settled"""
        self.scanned = 0.0              # (at start: anything missed while eftpgate was off)
        while not stop.is_set():
            try:
                self.scan_if_due()
                self.index_waiting(stop)
                self.read_old_waiting(stop)
            except (sqlite3.Error, OSError):
                pass
            if self.wait_for_change(stop) or self.unsettled:
                self.scanned = 0.0      # (due now)

    def read_old_waiting(self, stop):
        """the words of the old .doc files (a .docx is read as it is; a .doc
        only LibreOffice reads), so that a search finds them (decided 19 Dec
        2026): one at a time at the lowest priority (aera-word-bg), its text
        and pages indexed, and the PDF it made thrown away: the Library
        keeps the file as it was stored, and has its PDF made again when
        EPDF asks. One that fails is marked and not tried again until it
        changes. Gives way to a document someone waits for"""
        if not self.word_on():
            return
        told = False
        while not stop.is_set():
            if told:
                self.scan_if_due()
                self.index_waiting(stop)
            with self.lock:
                rows = self.db.execute("SELECT id, path FROM docs WHERE kind = 'word' AND plain = 0 AND conv = 0 "
                                       "ORDER BY id").fetchall()
            rows = [r for r in rows if r[1].lower().endswith(".doc")]
            if not rows:
                if told:
                    self.log("no old Word file left to read")
                return
            if not told:
                self.log("%d old Word file%s in the Library to read" % (len(rows), "" if len(rows) == 1 else "s"))
                told = True
            d = self.doc(doc_id=rows[0][0])
            try:
                out = self.word_master(d, background=True, stop=stop)
                if self.doc(doc_id=d["id"])["version"] == d["version"]:
                    try:
                        os.remove(out)          # (its words are in the index: the file stays as stored)
                    except OSError:
                        pass
            except wordmod.PutOff:
                return                  # (again on the next round)
            except LibError:
                pass                    # (marked: not tried again until it changes)

    def wait_for_change(self, stop, seconds=30):
        """True when the tree changed (and has been quiet QUIET seconds);
        False after seconds, at a store's news, or after SETTLE seconds
        when a file was still being copied"""
        end = time.time() + (SETTLE if self.unsettled else seconds)
        while time.time() < end and not stop.is_set():
            if self.changed.is_set():
                self.changed.clear()
                return False
            if self.watcher is None:
                self.changed.wait(min(1, max(0, end - time.time())))
                continue
            if self.watcher.wait(min(1, max(0, end - time.time()))):
                quiet_from = time.time()
                while time.time() - quiet_from < 20 and self.watcher.wait(QUIET):
                    pass
                return True
        return False

    # ---- searching
    def search(self, folder, words, start, count):
        """(total, [(id, version, pages, best page, path, snippet)]), best
        first, in folder and the folders under it. The snippet: about 12
        words around the best page's best match, each matched word between
        STX and ETX, an ellipsis where it was cut (EPDF's LIBRARY.md)"""
        q = fts_query(words)
        if not q:
            return 0, []
        folder = norm(folder)
        prefix = "/" if folder == "/" else folder + "/"
        with self.lock:
            # (ranked here, not by SQL: bm25() can't be grouped or joined,
            # and bullseye's SQLite 3.34 has no MATERIALIZED to help it)
            paths = {i: p for i, p in self.db.execute("SELECT id, path FROM docs")}
            rank, page = {}, {}         # doc -> its best rank; doc -> (rank, the page of its best page's rank)
            for doc, pg, r in self.db.execute("SELECT doc, page, bm25(text) FROM text WHERE text MATCH ?", (q,)):
                p = paths.get(doc)
                if p is None or not p.startswith(prefix):
                    continue
                rank[doc] = min(r, rank.get(doc, r))
                if pg and (doc not in page or r < page[doc][0]):
                    page[doc] = (r, pg)
            ranked = sorted(rank, key=rank.get)
            out = []
            for doc in ranked[start:start + count]:
                d = self.doc(doc_id=doc)
                pg = page.get(doc, (0, 0))[1]
                r = self.db.execute("SELECT snippet(text, -1, char(2), char(3), '\u2026', 12) FROM text "
                                    "WHERE text MATCH ? AND doc = ? AND page = ?", (q, doc, pg)).fetchone()
                snip = re.sub(r"[\t\r\n]", " ", r[0]) if r and r[0] else ""
                out.append((d["id"], d["version"], d["pages"] or 0, pg or 1, d["path"], snip))
        return len(ranked), out

    # ---- the Library window's lists (EPDF's LIBRARY.md, option B)
    def state(self, d, opts):
        """AERA.state of d for a session's variant: "ready" (it opens at
        once), "making" (being prepared), "locked" (the password comes with
        PREPARE), or None"""
        if d["plain"]:
            return None
        if not opts or d["kind"] == "optimised":
            return "locked" if d["locked"] else "ready"     # (the master as it is)
        if d["locked"]:
            # (its copy kept under its password, EPDF 2.61: ready once made)
            return "ready" if os.path.exists(self.variant_path(d, opts)) else "locked"
        key = (d["id"], d["version"], self.variant_key(opts))
        with self.lock:
            if self.making.get(key) or key in [(i, v, self.variant_key(o)) for i, v, o in self.later]:
                return "making"
        return "ready" if os.path.exists(self.variant_path(d, opts)) else None

    def title_words(self, vpath):
        """a name's words, case and accents gone (as FTS5's unicode61 with
        remove_diacritics)"""
        w = self.titles.get(vpath)
        if w is None:
            w = fold_words(posixpath.basename(vpath))
            if len(self.titles) > 100000:
                self.titles.clear()
            self.titles[vpath] = w
        return w

    def find_title(self, folder, words):
        """the documents in folder and those under it whose names hold every
        word, the last one a prefix (no words: all of them)"""
        want = fold_words(words)
        prefix = "/" if norm(folder) == "/" else norm(folder) + "/"
        with self.lock:
            rows = self.db.execute("SELECT id, path FROM docs WHERE plain = 0 AND substr(path, 1, ?) = ?",
                                   (len(prefix), prefix)).fetchall()
        out = []
        for doc, vp in rows:
            have = self.title_words(vp)
            if all(w in have for w in want[:-1]) and (not want or any(h.startswith(want[-1]) for h in have)):
                out.append(doc)
        return out

    def find_recent(self, folder):
        """the documents last opened in folder and those under it, newest
        first, RECENT_MOST at most"""
        prefix = "/" if norm(folder) == "/" else norm(folder) + "/"
        with self.lock:
            return [r[0] for r in self.db.execute(
                "SELECT id FROM docs WHERE plain = 0 AND opened IS NOT NULL AND substr(path, 1, ?) = ? "
                "ORDER BY opened DESC LIMIT ?", (len(prefix), prefix, RECENT_MOST))]

    def opened(self, doc):
        with self.lock:
            self.db.execute("UPDATE docs SET opened = ? WHERE id = ?", (time.time(), doc))
            self.db.commit()

    # ---- SITE PREPARE LATER: one at a time, in the background
    def prepare_later(self, d, opts):
        with self.lock:
            job = (d["id"], d["version"], dict(opts))
            if job not in self.later:
                self.later.append(job)
            if self.worker is None or not self.worker.is_alive():
                self.worker = threading.Thread(target=self.later_work, daemon=True)
                self.worker.start()
            self.later_go.notify()

    def later_work(self):
        while True:
            with self.lock:
                while not self.later:
                    if not self.later_go.wait(60):
                        if not self.later:
                            self.worker = None
                            return
                doc, ver, opts = self.later[0]
            try:
                d = self.doc(doc_id=doc)
                if d is not None and d["version"] == ver:
                    f, once = self.make_variant(d, opts, lambda done, total: None)
                    if once:
                        os.remove(f)
            except (LibError, OSError, sqlite3.Error) as e:
                # (logged; an ordinary PREPARE says why: LIBRARY.md)
                self.log("a document queued to be made failed: %s" % (e.args[-1] if e.args else e))
            finally:
                with self.lock:
                    if self.later and self.later[0][:2] == (doc, ver):
                        self.later.pop(0)

    # ---- the trash (SITE TRASH, decided 3 Dec 2026)
    def to_trash(self, vpath, real):
        """a document or folder moved to the trash, kept in its rows with
        its id, so it can be restored"""
        with self.lock:
            d = None if os.path.isdir(real) else self.doc(vpath)
            dest = self.trash_name(os.path.basename(real))
            size = 0 if os.path.isdir(real) else os.path.getsize(real)
            shutil.move(real, dest)
            self.trash_row(dest, d, vpath, size)
            self.trashed(vpath)

    def trash_row(self, dest, d, vpath, size):
        self.db.execute("INSERT OR REPLACE INTO trash (file, doc, version, at, pages, size, path, added) "
                        "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                        (os.path.basename(dest), d["id"] if d else 0, d["version"] if d else 0, time.time(),
                         (d["pages"] or 0) if d else 0, size, vpath, d["added"] if d else None))
        self.db.commit()

    def trash_list(self):
        """[(name, id, version, when, pages, size, path)], newest first:
        what .aera/trash holds, with its rows (one put there otherwise: its
        name and time alone)"""
        base = os.path.join(self.root, AERA, "trash")
        with self.lock:
            rows = {r[0]: r[1:] for r in self.db.execute(
                "SELECT file, doc, version, at, pages, size, path FROM trash")}
            out = []
            for n in os.listdir(base):
                if CR_LF.search(n) or "\t" in n:
                    continue
                r = rows.get(n)
                if r is None:
                    m = re.fullmatch(r"(\d{8}-\d{6}) [0-9a-f]{6} (.+)", n)
                    try:
                        at = time.mktime(time.strptime(m.group(1), "%Y%m%d-%H%M%S")) if m else None
                        st = os.stat(os.path.join(base, n))
                    except (ValueError, OSError):
                        continue
                    r = (0, 0, at or st.st_mtime, 0, 0 if os.path.isdir(os.path.join(base, n)) else st.st_size,
                         "/" + (m.group(2) if m else n))
                out.append((n,) + tuple(r))
        out.sort(key=lambda r: (-r[3], r[0]))
        return out

    def trash_restore(self, name):
        """an item of the trash put back: (id, version, path). A document at
        its path as a new version of its id (the master there to the trash
        in its turn), at its id's place if it has moved since, or under
        "NAME 2" when its folder is gone (at the top) or the name is another
        id's"""
        base = os.path.join(self.root, AERA, "trash")
        if "/" in name or name in ("", ".", "..") or CR_LF.search(name):
            raise LibError(550, "not in the trash")
        src = os.path.join(base, name)
        if not os.path.lexists(src) or os.path.islink(src):
            raise LibError(550, "not in the trash")
        item = [r for r in self.trash_list() if r[0] == name][0]
        _, doc, ver, _, _, _, vp = item
        folder = os.path.isdir(src)
        with self.lock:
            added = (self.db.execute("SELECT added FROM trash WHERE file = ?", (name,)).fetchone() or (None,))[0]
            self.db.execute("DELETE FROM trash WHERE file = ?", (name,))
            self.db.execute("DELETE FROM versions WHERE file = ?", (name,))
            alive = self.doc(doc_id=doc) if doc else None
            if alive is not None and not folder:
                vp = alive["path"]
                real = self.real(vp)
                self.put_in_place(vp, src, real)
                doc, ver = self.record(vp, real)
            else:
                vp = norm(vp)
                if not os.path.isdir(self.real(posixpath.dirname(vp))):
                    vp = "/" + posixpath.basename(vp)
                vp = self.free_name(vp)
                real = self.real(vp)
                os.rename(src, real)
                if folder:
                    doc, ver = 0, 0
                else:
                    now = time.time()
                    os.utime(real, (now, now))
                    st = os.stat(real)
                    if doc and not self.db.execute("SELECT 1 FROM docs WHERE id = ?", (doc,)).fetchone():
                        ver += 1
                    else:
                        doc, ver = self.new_id(), 1
                    self.db.execute("INSERT INTO docs (id, path, size, mtime, version, plain, added) "
                                    "VALUES (?, ?, ?, ?, ?, ?, ?)",
                                    (doc, vp, st.st_size, st.st_mtime, ver, 0 if self.is_document(real) else 1,
                                     added or now))
            self.db.commit()
        if folder:
            self.scan()
        else:
            self.finish(doc, real)
        return doc, ver, vp

    def free_name(self, vp):
        """vp, or "NAME 2", "NAME 3"... when vp is taken"""
        stem, ext = posixpath.splitext(vp)
        n = 1
        while os.path.lexists(self.real(vp)):
            n += 1
            vp = "%s %d%s" % (stem, n, ext)
        return vp

    def trash_empty(self):
        """everything in the trash removed for good: how many"""
        base = os.path.join(self.root, AERA, "trash")
        n = 0
        with self.lock:
            for name in os.listdir(base):
                p = os.path.join(base, name)
                try:
                    if os.path.isdir(p) and not os.path.islink(p):
                        shutil.rmtree(p)
                    else:
                        os.remove(p)
                    n += 1
                except OSError:
                    pass
            self.db.execute("DELETE FROM trash")
            self.db.execute("DELETE FROM versions")
            self.db.commit()
        return n

    # ---- storing
    def stored(self, vpath, real):
        """a file put in place by the Library: (id, version, kind)"""
        doc, ver = self.record(vpath, real)
        return doc, ver, self.finish(doc, real)

    def record(self, vpath, real):
        """a file put in place: its row, the version one up, its variants
        gone; (id, version). Quick: under the Library's lock"""
        st = os.stat(real)
        pdf = self.is_document(real)
        with self.lock:
            d = self.doc(vpath)
            if d is None:
                doc, ver = self.new_id(), 1
                self.db.execute("INSERT INTO docs (id, path, size, mtime, plain, added) VALUES (?, ?, ?, ?, ?, ?)",
                                (doc, vpath, st.st_size, st.st_mtime, 0 if pdf else 1, time.time()))
            else:
                doc, ver = d["id"], d["version"] + 1
                self.db.execute("UPDATE docs SET size = ?, mtime = ?, version = ?, indexed = 0, plain = ?, conv = 0 "
                                "WHERE id = ?", (st.st_size, st.st_mtime, ver, 0 if pdf else 1, doc))
                self.drop_variants(doc)
            self.db.commit()
        return doc, ver

    def finish(self, doc, real):
        """its text and kind read into the index (pdftext: not under the
        lock); the kind"""
        if not self.is_document(real):
            return "plain"
        self.index_one(doc)
        d = self.doc(doc_id=doc)
        return d["kind"] if d else kind_by_bytes(real)

    def moved(self, a, b):
        """a document or a folder renamed or moved: the same ids"""
        with self.lock:
            self.db.execute("UPDATE docs SET path = ? WHERE path = ?", (b, a))
            pre = a.rstrip("/") + "/"
            for doc, p in self.db.execute("SELECT id, path FROM docs WHERE substr(path, 1, ?) = ?",
                                          (len(pre), pre)).fetchall():
                self.db.execute("UPDATE docs SET path = ? WHERE id = ?", (b.rstrip("/") + "/" + p[len(pre):], doc))
            self.db.commit()

    def trashed(self, vpath):
        """a document or a folder moved to the trash: forgotten by the index"""
        with self.lock:
            pre = vpath.rstrip("/") + "/"
            for (doc,) in self.db.execute("SELECT id FROM docs WHERE path = ? OR substr(path, 1, ?) = ?",
                                          (vpath, len(pre), pre)).fetchall():
                self.forget(doc)
            self.db.commit()

    def put_in_place(self, vpath, tmp, real):
        """a stored or edited master put in place of the one there (under the
        lock): the one it replaces kept in the trash, the document's last
        VERSIONS_KEPT there, older ones removed for good (decided 3 Dec
        2026). The new one takes the name at once (the old one is linked
        into the trash first), so nobody sees the name missing"""
        d = self.doc(vpath)
        if os.path.isfile(real):
            dest = self.trash_name(os.path.basename(real))
            try:
                os.link(real, dest)
            except OSError:
                shutil.copy2(real, dest)        # (a file system without hard links)
            if d is not None:
                self.db.execute("INSERT INTO versions (doc, file, at) VALUES (?, ?, ?)",
                                (d["id"], os.path.basename(dest), time.time()))
            self.trash_row(dest, d, vpath, os.path.getsize(dest))
        os.replace(tmp, real)
        now = time.time()
        os.utime(real, (now, now))              # (the Pi's time: the index tells changes made elsewhere)
        if d is not None:
            old = self.db.execute("SELECT rowid, file FROM versions WHERE doc = ? ORDER BY at DESC, rowid DESC "
                                  "LIMIT -1 OFFSET ?", (d["id"], VERSIONS_KEPT)).fetchall()
            for rowid, name in old:
                try:
                    os.remove(os.path.join(self.root, AERA, "trash", name))
                except OSError:
                    pass
                self.db.execute("DELETE FROM versions WHERE rowid = ?", (rowid,))
                self.db.execute("DELETE FROM trash WHERE file = ?", (name,))
            self.db.commit()

    def trash_name(self, name):
        """a name in the trash that no other has"""
        base = os.path.join(self.root, AERA, "trash")
        stamp = time.strftime("%Y%m%d-%H%M%S")
        while True:
            p = os.path.join(base, "%s %s %s" % (stamp, secrets.token_hex(3), name))
            if not os.path.exists(p):
                return p

    # ---- variants
    def variant_key(self, opts):
        return hashlib.sha256(json.dumps(sorted(opts.items())).encode()).hexdigest()[:16]

    def variant_path(self, d, opts):
        return os.path.join(self.root, AERA, "variants", "%d-%d-%s.pdf" % (d["id"], d["version"],
                                                                            self.variant_key(opts)))

    def drop_variants(self, doc):
        base = os.path.join(self.root, AERA, "variants")
        try:
            names = os.listdir(base)
        except OSError:
            return
        for n in names:
            if n.startswith("%d-" % doc):
                try:
                    os.remove(os.path.join(base, n))
                except OSError:
                    pass

    def trim_cache(self, keep=None):
        """the oldest variants removed while the cache passes its size"""
        base = os.path.join(self.root, AERA, "variants")
        files = []
        for n in os.listdir(base):
            p = os.path.join(base, n)
            try:
                st = os.stat(p)
            except OSError:
                continue
            files.append((st.st_atime, st.st_size, p))
        total = sum(f[1] for f in files)
        for _, size, p in sorted(files):
            if total <= self.cache_bytes:
                break
            if p == keep:
                continue
            try:
                os.remove(p)
                total -= size
            except OSError:
                pass

    def word_pdf(self, d):
        """where a Word file's PDF (LibreOffice's, before aerapdf) is kept:
        with its variants, gone with them when it changes"""
        return os.path.join(self.root, AERA, "variants", "%d-%d-word.pdf" % (d["id"], d["version"]))

    def word_master(self, d, progress=None, background=False, stop=None):
        """a Word file's PDF: from the cache, or made by aera-word now (and
        its text indexed). LibError(451) with the Atari's words if it can't
        be; PutOff for background work that gave way"""
        out = self.word_pdf(d)
        if os.path.exists(out):
            os.utime(out)
            return out
        if not self.word_on():
            raise LibError(451, "no LibreOffice on the Gateway")
        real = os.path.join(self.root, d["path"].lstrip("/"))
        beat = (lambda: progress(None, None)) if progress else None
        t0 = time.monotonic()
        try:
            self.word.to_pdf(real, out, beat=beat, background=background, stop=stop)
        except wordmod.WordError as e:
            with self.lock:
                self.db.execute("UPDATE docs SET conv = 2 WHERE id = ? AND version = ?", (d["id"], d["version"]))
                self.db.commit()
            raise LibError(451, str(e)) from None
        now = self.doc(doc_id=d["id"])
        if now is None or now["version"] != d["version"]:
            try:
                os.remove(out)          # (it changed meanwhile)
            except OSError:
                pass
            raise LibError(450, "changed elsewhere %d" % (now["version"] if now else 0))
        self.log("made a Word file a PDF in %.0f s" % (time.monotonic() - t0))
        self.index_one(d["id"])
        self.trim_cache(keep=out)
        return out

    def make_variant(self, d, opts, progress, seconds=600, password=None):
        """make_variant_now's, with AERA.state "making" for others meanwhile"""
        key = (d["id"], d["version"], self.variant_key(opts))
        with self.lock:
            self.making[key] = self.making.get(key, 0) + 1
        try:
            return self.make_variant_now(d, opts, progress, seconds, password)
        finally:
            with self.lock:
                self.making[key] -= 1
                if not self.making[key]:
                    del self.making[key]

    def make_variant_now(self, d, opts, progress, seconds=600, password=None):
        """the variant of d for opts: its file, made if it isn't in the
        cache. progress(done, total) at most every half second, and a call
        at least every 30 seconds (the 112 lines). With password (a
        bytearray, for a protected master: decided 1 Dec 2026), aerapdf
        has it through a pipe. An aerapdf with --keep-password (EPDF 2.61,
        LIBRARY.md "The protected copy", decided 3 Dec 2026) writes the
        variant under that password, AES-256, cached as any; an older one
        writes it without, made for this one RETR and not kept in the
        cache: (file, True) then, else (file, False)"""
        real = os.path.join(self.root, d["path"].lstrip("/"))
        if d["kind"] == "optimised" or d["plain"]:
            return real, False          # (its own master: sent as it is)
        if d["kind"] == "word":
            real = self.word_master(d, progress)    # (LibreOffice's PDF, then aerapdf as for any)
            d = self.doc(doc_id=d["id"]) or d
        out = self.variant_path(d, opts)
        if os.path.exists(out):
            os.utime(out)               # (used: the last the cache removes)
            return out, False
        keep = password is not None and self.tools.keeps_password()
        once = password is not None and not keep
        if once:
            out = os.path.join(os.path.dirname(out), "once-" + secrets.token_hex(8) + ".pdf")
        got, why = self.flags("&".join("%s=%s" % kv for kv in sorted(opts.items())))
        if got is None:
            raise LibError(501, "the variant: %s" % why)
        args = got[0]                   # (pdfgate's flags: (aerapdf's flags, the name))
        tmp = out + ".part-" + secrets.token_hex(4)
        cmd = [self.tools.aerapdf, "--progress", "--fonts", self.tools.fonts] + args
        fds = ()
        if password is not None:
            fds = os.pipe()
            cmd += (["--keep-password"] if keep else []) + ["--password-fd", str(fds[0])]
        cmd += [real, tmp]
        try:
            p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.PIPE, pass_fds=fds[:1])
        except OSError:
            for fd in fds:
                os.close(fd)
            raise LibError(451, "no aerapdf on the Gateway")
        if fds:
            # (as pdfgate: the password, the pipe closed, the bytes wiped)
            os.close(fds[0])
            try:
                os.write(fds[1], password)
            except OSError:
                pass
            os.close(fds[1])
            wipe(password)
        if self.limits:
            try:
                self.limits(p.pid)
            except OSError:
                p.kill()
                p.wait()
                raise LibError(451, "no limits for aerapdf")
        said, last = "", [time.monotonic()]
        pages = d["pages"] or 0
        stop = threading.Event()

        def beat():                     # a 112 at least every 30 seconds, whatever aerapdf says
            while not stop.wait(20):
                if time.monotonic() - last[0] >= 20:
                    last[0] = time.monotonic()
                    progress(None, None)
        t = threading.Thread(target=beat, daemon=True)
        t.start()
        timer = threading.Timer(seconds, p.kill)
        timer.start()
        try:
            for line in p.stderr:
                line = line.decode("utf-8", "replace").strip()
                m = re.fullmatch(r"progress (\d+) (\d+)", line)
                if m:
                    now = time.monotonic()
                    if now - last[0] >= 0.5:
                        last[0] = now
                        done, total = int(m.group(1)), int(m.group(2))
                        if pages and total == 1000:
                            done, total = done * pages // 1000, pages
                        progress(done, total)
                elif line:
                    said = line
            p.wait()
        finally:
            stop.set()
            timer.cancel()
        if p.returncode != 0 or not os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
            if p.returncode == 5 or (password is not None and p.returncode == 2 and re.fullmatch(r"econvert: .*\?", said)):
                # (as pdfgate: 2 with "econvert: ARG?" is an aerapdf before --password-fd)
                raise LibError(450, "the PDF needs a password")
            raise LibError(451, "aerapdf: %s" % (said[:200] or "it stopped"))
        os.replace(tmp, out)
        if once:
            return out, True
        self.trim_cache(keep=out)
        return out, False


def fold_words(text):
    """text's words, lower case, accents gone"""
    t = unicodedata.normalize("NFKD", text.casefold())
    t = "".join(c for c in t if not unicodedata.combining(c))
    return re.findall(r"\w+", t, re.UNICODE)


def file_sha(path):
    """a file's SHA-256 (its contents, to know a move by), or None"""
    h = hashlib.sha256()
    try:
        with open(path, "rb") as f:
            while True:
                b = f.read(1 << 20)
                if not b:
                    break
                h.update(b)
    except OSError:
        return None
    return h.hexdigest()


def wipe(secret):
    """a bytearray's bytes overwritten with zeros (a password once used)"""
    if isinstance(secret, bytearray):
        secret[:] = bytes(len(secret))


class LibraryBackend:
    """one session's view of the Library: paths in ROOT only, .aera hidden"""

    text_newlines = False

    def __init__(self, lib):
        self.lib = lib

    def describe(self):
        return "the Library"

    def home(self):
        return "/"

    def check(self, vpath, write=False, edit_token=None):
        if self.lib.hidden(vpath):
            m = EDIT_FILE.fullmatch(norm(vpath))
            if not (write and m and edit_token and m.group(1) == edit_token):
                raise LibError(550, "that's the Library's own")
        return self.lib.real(vpath)

    def isdir(self, vpath):
        try:
            return os.path.isdir(self.check(vpath))
        except LibError:
            return False

    def listdir(self, vpath):
        real = self.check(vpath)
        out = []
        for n in os.listdir(real):
            if CR_LF.search(n) or LITTER.match(n) or (real == self.lib.root and n == AERA):
                continue                # (nor what a PC or a Mac leaves behind in the share)
            p = os.path.join(real, n)
            if os.path.islink(p):
                rp = os.path.realpath(p)
                if rp != self.lib.root and not rp.startswith(self.lib.root + os.sep):
                    continue
            try:
                st = os.stat(p)
            except OSError:
                continue
            out.append((n, st))
        return out

    def size(self, vpath):
        return os.stat(self.check(vpath)).st_size

    def mtime(self, vpath):
        return os.stat(self.check(vpath)).st_mtime

    def noop(self):
        pass

    def close(self):
        pass


def fmt_time(t):
    return time.strftime("%Y%m%d%H%M%S", time.gmtime(t))


class LibraryCommands:
    """the Library's FTP commands, for eftpgate's Session once it has logged
    in to the Library (lib_CMD in place of do_CMD); every relayed login keeps
    eftpgate's own. The session gives reply(), data(), path(), note(),
    self.back (a LibraryBackend), self.rest and self.rnfr"""

    def lpath(self, arg):
        """the Library's path for a command's argument: only its line end is
        not its own, so a name may end (or start) with a space (RFC 3659; a
        folder named so was listed and then refused, 4 Dec 2026)"""
        p = arg if arg.strip() else "."
        return posixpath.normpath(posixpath.join(self.cwd, p)).replace("//", "/")

    def lib_setup(self, lib):
        self.lib = lib
        self.variant = {}               # the session's variant: {} is "original", the masters
        self.prepared = {}              # vpath -> (id, version, file, once) made for this variant
        self.password = None            # SITE VARIANT password=: for the next PREPARE alone
        self.order = ("name", False)    # SITE SORT: the field, descending
        self.base = None                # SITE BASE: None, "ANY" or a version (0: new)
        self.edit_token = None

    def lib_cleanup(self):
        if getattr(self, "edit_token", None):
            self.lib_drop_edit(self.edit_token)
        self.lib_unprepare()
        wipe(getattr(self, "password", None))
        self.password = None

    def lib_unprepare(self, vp=None):
        """forget what was prepared (vp's alone, or all), removing a variant
        made for one RETR (a protected master's, never kept)"""
        for k in ([vp] if vp is not None else list(getattr(self, "prepared", {}))):
            p = self.prepared.pop(k, None)
            if p and p[3]:
                try:
                    os.remove(p[2])
                except OSError:
                    pass

    def lib_drop_edit(self, token):
        base = os.path.join(self.lib.root, AERA, "edit")
        for n in os.listdir(base):
            if n.startswith(token + "-"):
                try:
                    os.remove(os.path.join(base, n))
                except OSError:
                    pass

    # ---- what the Library has
    def lib_FEAT(self, arg):
        # (no MFMT: a file's time is the Pi's, set at each store)
        self.reply(211, "Features:\n MLSD\n MLST type*;size*;modify*;AERA.id*;AERA.ver*;AERA.pages*;AERA.locked*;AERA.kind*;AERA.added*;AERA.state*;\n SIZE\n MDTM\n"
                        " REST STREAM\n UTF8\n EPSV\n PASV\nEnd")

    def lib_MFMT(self, arg):
        raise LibError(502, "the Library sets a file's time itself")

    def lib_SYST(self, arg):
        self.reply(215, "UNIX Type: L8 (eftpgate, the Library)")

    # ---- listings
    def lib_entry(self, isdir, n, st, d, shown=None):
        """(isdir, name, stat, the MLSD line, the row, its state)"""
        facts = ["type=%s" % ("dir" if isdir else "file")]
        if not isdir:
            facts.append("size=%d" % st.st_size)
        facts.append("modify=" + fmt_time(st.st_mtime))
        state = None
        if d and not d["plain"]:      # (a plain file: listed as any file, no AERA facts)
            facts += ["AERA.id=%d" % d["id"], "AERA.ver=%d" % d["version"]]
            if d["kind"] in ("picture", "word"):
                # (a JPEG or a Word file the Pi makes a PDF: decided 3 Dec 2026)
                facts.append("AERA.kind=" + d["kind"])
            if d["pages"]:
                facts.append("AERA.pages=%d" % d["pages"])
            if d["locked"]:
                facts.append("AERA.locked=1")     # (needs a password: decided 1 Dec 2026)
            # (the Library window's, at the end: EPDF's LIBRARY.md, option B)
            facts.append("AERA.added=" + fmt_time(d["added"] or d["mtime"] or st.st_mtime))
            state = self.lib.state(d, self.variant)
            if state:
                facts.append("AERA.state=" + state)
        return (isdir, n, st, ";".join(facts) + "; " + (shown or n), d, state)

    def lib_sorted(self, entries):
        """folders first by name, then the session's SITE SORT order"""
        field, desc = self.order
        key = {"name": lambda e: e[1].casefold(), "modify": lambda e: e[2].st_mtime,
               "size": lambda e: e[2].st_size,
               "pages": lambda e: (e[4] or {}).get("pages") or 0,
               "added": lambda e: (e[4] or {}).get("added") or e[2].st_mtime,
               "state": lambda e: STATES.index(e[5]) if e[5] in STATES else len(STATES)}[field]
        dirs = sorted((e for e in entries if e[0]), key=lambda e: e[1].casefold())
        files = sorted((e for e in entries if not e[0]), key=lambda e: e[1].casefold())
        files.sort(key=key, reverse=desc)            # (ties by name)
        return dirs + files

    def lib_entries(self, vpath):
        out = []
        for n, st in self.back.listdir(vpath):
            isdir = os.path.isdir(os.path.join(self.lib.real(vpath), n))
            d = None if isdir else self.lib.doc(posixpath.join(norm(vpath), n))
            out.append(self.lib_entry(isdir, n, st, d))
        return self.lib_sorted(out)

    def lib_listing(self, arg, line):
        # (LIST's flags, "-la" and the like, before the path; the path whole,
        # spaces and all: a folder with a space in its name was listed and then
        # refused, 4 Dec 2026)
        while arg.startswith("-"):
            _, _, arg = arg.partition(" ")
        vp = self.lpath(arg)
        self.lib.scan_if_due()
        self.send_lines([line(e) for e in self.lib_entries(vp)])

    def lib_MLSD(self, arg):
        self.lib_listing(arg, lambda e: e[3])

    def lib_NLST(self, arg):
        self.lib_listing(arg, lambda e: e[1])

    def lib_LIST(self, arg):
        self.lib_listing(arg, lambda e: "%s 1 owner group %12d %s %s" % (
            "drwxr-xr-x" if e[0] else "-rw-r--r--", 0 if e[0] else e[2].st_size,
            time.strftime("%b %d %H:%M", time.gmtime(e[2].st_mtime)), e[1]))

    def lib_MLST(self, arg):
        vp = self.lpath(arg)
        parent, name = posixpath.split(vp)
        for e in self.lib_entries(parent or "/"):
            if e[1] == name:
                self.reply(250, "Listing %s\n %s\nEnd" % (vp, e[3]))
                return
        raise LibError(550, "not there")

    # ---- folders, moves, the trash
    def lib_new_name(self, vp):
        """a name the Library may give a new document or folder: 553 if not"""
        name = posixpath.basename(norm(vp))
        if NAME_BAD.search(name):
            raise LibError(553, 'a name can\'t have \\ / : * ? " < > | or a control character')
        if len(name) > NAME_MOST:
            raise LibError(553, "a name of %d characters at most" % NAME_MOST)
        if name in ("", ".", ".."):
            raise LibError(553, "no name")
        # (what the Library neither lists nor indexes: never accepted, so nothing goes in unseen)
        if name.startswith("."):
            raise LibError(553, "a name can't start with a dot")
        if LITTER.match(name):
            raise LibError(553, "that name is the system's")

    def lib_MKD(self, arg):
        vp = self.lpath(arg)
        self.lib_new_name(vp)
        os.mkdir(self.back.check(vp))
        self.reply(257, '"%s" made' % vp.replace('"', '""'))

    def lib_RMD(self, arg):
        vp = self.lpath(arg)
        real = self.back.check(vp)
        if real == self.lib.root:
            raise LibError(550, "not the Library itself")
        if not os.path.isdir(real):
            raise LibError(550, "no such folder")
        if os.listdir(real):
            self.lib.to_trash(norm(vp), real)       # (a folder that isn't empty)
        else:
            os.rmdir(real)
            self.lib.trashed(vp)
        self.reply(250, "folder deleted")

    def lib_DELE(self, arg):
        vp = self.lpath(arg)
        real = self.back.check(vp)
        if not os.path.isfile(real):
            raise LibError(550, "no such document")
        self.lib.to_trash(norm(vp), real)
        self.note("moved a document to the trash")
        self.reply(250, "moved to the trash")

    def lib_RNTO(self, arg):
        if not self.rnfr:
            raise LibError(503, "RNFR first")
        a, self.rnfr = self.rnfr, None
        b = self.lpath(arg)
        self.lib_new_name(b)
        ra, rb = self.back.check(a), self.back.check(b)
        if not os.path.exists(ra):
            raise LibError(550, "no such file or folder")
        if os.path.exists(rb):
            raise LibError(550, "already there")
        os.rename(ra, rb)
        self.lib.moved(norm(a), norm(b))
        self.reply(250, "renamed")

    # ---- SITE
    def lib_SITE(self, arg):
        word, _, rest = arg.lstrip().partition(" ")
        fn = getattr(self, "site_" + word.upper(), None)
        if fn is None:
            raise LibError(504, "SITE SORT, SEARCH, FIND, VARIANT, PREPARE, BASE, EDIT or TRASH")
        fn(rest)                        # (a path's own spaces kept: each SITE takes its words itself)

    def site_SORT(self, arg):
        w = arg.lower().split()
        if not w or w[0] not in ("name", "modify", "size", "pages", "added", "state") or \
                (len(w) > 1 and w[1] not in ("asc", "desc")):
            raise LibError(501, "SITE SORT name|modify|size|pages|added|state [asc|desc]")
        self.order = (w[0], len(w) > 1 and w[1] == "desc")
        self.reply(200, "sorted by %s" % w[0])

    def site_BASE(self, arg):
        a = arg.strip().upper()
        if a == "ANY":
            self.base = "ANY"
        elif a.isdigit():
            self.base = int(a)
        else:
            raise LibError(501, "SITE BASE VERSION, 0 or ANY")
        self.reply(200, "base %s" % a)

    def site_VARIANT(self, arg):
        if arg.strip().upper() == "RESET":
            self.variant = {}
            wipe(self.password)
            self.password = None
            self.lib_unprepare()
            self.reply(200, "variant original")
            return
        for part in arg.strip().split("&"):
            k, eq, v = part.partition("=")
            if eq and k == "password":
                # a protected master's password (decided 1 Dec 2026): Base64
                # in lines of their own, the variant's last, pieces of 480
                # at most joined (EFTP's review); held apart from the
                # variant's options, for the next PREPARE alone; never
                # logged or echoed (eftpgate logs the command word only)
                if self.password is None:
                    self.password = bytearray()
                self.password += v.strip().encode("ascii", "replace")
                del v
                continue
            if not eq or k not in VARIANT_OPTIONS:
                raise LibError(501, "no option %s" % k[:20])
            self.variant[k] = self.variant.get(k, "") + v       # (a value that runs on: its parts joined)
        self.lib_unprepare()
        self.reply(200, "variant set")

    def site_SEARCH(self, arg):
        w = arg.split(None, 2)
        if len(w) < 3 or not w[0].isdigit() or not w[1].isdigit():
            raise LibError(501, "SITE SEARCH FROM COUNT words")
        start, count = int(w[0]), min(int(w[1]), LIST_MOST)
        total, rows = self.lib.search(self.cwd, w[2], start, count)
        self.reply(150, "the results")
        self.lib_send(["%d\t%d\t%d\t%d\t%s\t%s" % r for r in rows])
        self.note("searched the Library")
        self.reply(226, "found %d" % total)

    def lib_send(self, lines):
        c = self.data()
        try:
            c.sendall("".join(l + "\r\n" for l in lines).encode("utf-8", "replace"))
        finally:
            c.close()

    def lib_range(self, w, usage):
        if len(w) < 2 or not w[0].isdigit() or not w[1].isdigit():
            raise LibError(501, usage)
        return int(w[0]), min(int(w[1]), LIST_MOST)

    def site_FIND(self, arg):
        """the Library window's All documents, titles as typed (the last word
        a prefix) and Recent: MLSD lines, the path from here before the name"""
        w = arg.split()
        what = w[0].upper() if w else ""
        if what == "TITLE":
            start, count = self.lib_range(w[1:], "SITE FIND TITLE FROM COUNT [words]")
            ids = self.lib.find_title(self.cwd, " ".join(w[3:]))
        elif what == "RECENT":
            start, count = self.lib_range(w[1:], "SITE FIND RECENT FROM COUNT")
            ids = self.lib.find_recent(self.cwd)
        else:
            raise LibError(501, "SITE FIND TITLE FROM COUNT [words] or SITE FIND RECENT FROM COUNT")
        here = norm(self.cwd)
        out = []
        for doc in ids:
            d = self.lib.doc(doc_id=doc)
            if d is None:
                continue
            try:
                st = os.stat(self.lib.on_disk(d["path"]))
            except OSError:
                continue
            out.append(self.lib_entry(False, posixpath.basename(d["path"]), st, d,
                                      posixpath.relpath(d["path"], here)))
        if what == "TITLE":
            out = self.lib_sorted(out)
        self.reply(150, "the documents")
        self.lib_send([e[3] for e in out[start:start + count]])
        if what == "TITLE":
            self.reply(226, "found %d ready %d" % (len(out), sum(1 for e in out if e[5] == "ready")))
        else:
            self.reply(226, "found %d" % len(out))

    def site_TRASH(self, arg):
        w = arg.split(None, 1)
        what = w[0].upper() if w else ""
        if what == "LIST":
            start, count = self.lib_range(arg.split()[1:], "SITE TRASH LIST FROM COUNT")
            rows = self.lib.trash_list()
            self.reply(150, "the trash")
            self.lib_send(["%s\t%d\t%d\t%s\t%d\t%d\t%s" % (r[0], r[1], r[2], fmt_time(r[3]), r[4], r[5], r[6])
                           for r in rows[start:start + count]])
            self.reply(226, "found %d" % len(rows))
        elif what == "RESTORE" and len(w) > 1:
            doc, ver, vp = self.lib.trash_restore(w[1])
            self.note("restored a document from the trash")
            self.reply(226, "restored %d %d %s" % (doc, ver, vp))
        elif what == "EMPTY":
            n = self.lib.trash_empty()
            self.note("emptied the trash")
            self.reply(226, "emptied %d" % n)
        else:
            raise LibError(501, "SITE TRASH LIST FROM COUNT, RESTORE NAME or EMPTY")

    def site_PREPARE(self, arg):
        if arg[:6].upper() == "LATER ":
            return self.lib_prepare_later(arg[6:])
        b64, self.password = self.password, None            # (this PREPARE's alone)
        password = None
        try:
            if b64 is not None:
                try:
                    password = bytearray(binascii.a2b_base64(bytes(b64)))
                except binascii.Error:
                    raise LibError(501, "the password isn't Base64") from None
            self.lib_prepare(arg, password)
        finally:
            wipe(b64)
            wipe(password)

    def lib_prepare_later(self, arg):
        """the session's variant queued for a path, made one at a time once
        the store's index work is done; answered at once (LIBRARY.md)"""
        vp = self.lpath(arg)
        self.back.check(vp)
        d = self.lib.doc(vp)
        if d is None or d["plain"]:
            raise LibError(550, "no such document")
        if d["locked"]:
            raise LibError(450, "protected: the password comes with PREPARE")
        if self.lib.state(d, self.variant) is None:
            self.lib.prepare_later(d, self.variant)
        self.reply(200, "queued")

    def lib_prepare(self, arg, password):
        vp = self.lpath(arg)
        self.back.check(vp)
        d = self.lib.doc(vp)
        if d is None:
            self.lib.scan()
            d = self.lib.doc(vp)
        if d is None:
            raise LibError(550, "no such document")
        self.lib_unprepare(vp)
        if not self.variant:
            self.prepared[vp] = (d["id"], d["version"], self.lib.real(vp), False)
            self.reply(200, "ready %d %d %d" % (d["id"], d["version"], d["size"]))
            return
        if not d["pages"] and not d["plain"]:
            self.lib.index_one(d["id"])
            d = self.lib.doc(doc_id=d["id"])

        def progress(done, total):
            self.reply(112, "work %d of %d" % (done, total) if done is not None else "work")
        t0 = time.monotonic()
        f, once = self.lib.make_variant(d, self.variant, progress, password=password)
        self.prepared[vp] = (d["id"], d["version"], f, once)
        self.note("prepared a document in %.0f s" % (time.monotonic() - t0))
        self.reply(200, "ready %d %d %d" % (d["id"], d["version"], os.path.getsize(f)))

    # ---- sending
    def lib_RETR(self, arg):
        vp = self.lpath(arg)
        rest, self.rest = self.rest, 0
        m = re.fullmatch(r"/\.aera/trash/([^/]+)", norm(vp))
        if m:
            # (a version in the trash, as it is, to be looked at before a restore)
            base = os.path.join(self.lib.root, AERA, "trash")
            src = os.path.join(base, m.group(1))
            if m.group(1) in (".", "..") or os.path.islink(src) or not os.path.isfile(src):
                raise LibError(550, "not in the trash")
            return self.lib_send_file(src, rest, None)
        real = self.back.check(vp)
        if self.variant:
            p = self.prepared.get(vp)
            d = self.lib.doc(vp)
            if not p or not d or (p[0], p[1]) != (d["id"], d["version"]) or not os.path.exists(p[2]):
                raise LibError(450, "SITE PREPARE first")
            src = p[2]
        else:
            src = real
        if not os.path.isfile(src):
            raise LibError(550, "no such document")
        self.lib_send_file(src, rest, vp)

    def lib_send_file(self, src, rest, vp):
        with open(src, "rb") as f:
            f.seek(rest)
            self.reply(150, "sending")
            c = self.data()
            ok = False
            try:
                while True:
                    buf = f.read(65536)
                    if not buf:
                        break
                    c.sendall(buf)
                ok = True
            except OSError:
                ok = False
            finally:
                c.close()
        if vp is not None:
            if self.variant and self.prepared.get(vp, (0, 0, "", False))[3]:
                self.lib_unprepare(vp)      # (a protected master's variant: sent once, not kept)
            d = self.lib.doc(vp)
            if ok and d and not d["plain"]:
                self.lib.opened(d["id"])    # (SITE FIND RECENT)
        self.reply(226 if ok else 426, "sent" if ok else "the transfer stopped")

    # ---- storing
    def lib_APPE(self, arg):
        raise LibError(554, "can't resume here: send it whole")

    def lib_check_base(self, vp, base):
        """the store's base against the master: 450 if it changed elsewhere"""
        d = self.lib.doc(vp)
        exists = os.path.exists(self.lib.real(vp))
        now = d["version"] if d else 0
        if base is None or base == "ANY":
            return
        if base == 0:
            if exists:
                raise LibError(450, "already there %d" % now)
        elif now != base:
            raise LibError(450, "changed elsewhere %d" % now)

    def lib_receive(self, dest):
        """the data connection into dest; True when it came whole"""
        self.reply(150, "ready")
        c = self.data()
        ok = False
        try:
            with open(dest, "wb") as f:
                while True:
                    buf = c.recv(65536)
                    if not buf:
                        break
                    f.write(buf)
            ok = True
        except OSError:
            ok = False
        finally:
            c.close()
        return ok

    def lib_not_over_a_source(self, real):
        """a PDF never saved over a photo or a Word file (made from it):
        refused before the data comes, and EPDF asks for another name
        (decided 3 Dec 2026)"""
        if is_picture(real):
            raise LibError(553, "a picture: save it under another name")
        if self.lib.is_word(real):
            raise LibError(553, "a Word file: save it under another name")

    def lib_STOR(self, arg):
        vp = self.lpath(arg)
        rest, self.rest = self.rest, 0
        base, self.base = self.base, None
        if rest:
            raise LibError(554, "can't resume here: send it whole")
        if self.lib.hidden(vp):                       # an edit's sent file: /.aera/edit/TOKEN-N.pdf
            real = self.back.check(vp, write=True, edit_token=self.edit_token)
            if not self.lib_receive(real + ".part"):
                raise LibError(426, "the transfer stopped")
            os.replace(real + ".part", real)
            self.reply(226, "stored")
            return
        real = self.back.check(vp)
        if not os.path.isdir(os.path.dirname(real)):
            raise LibError(550, "no such folder")
        if os.path.isdir(real):
            raise LibError(550, "that's a folder")
        if not os.path.exists(real):
            self.lib_new_name(vp)       # (one already there keeps its name)
        self.lib_check_base(vp, base)
        self.lib_not_over_a_source(real)
        tmp = os.path.join(self.lib.root, AERA, "incoming", secrets.token_hex(8))
        try:
            if not self.lib_receive(tmp):
                raise LibError(426, "the transfer stopped: nothing was stored")
            if not self.lib.is_document(tmp, vp) and self.lib.other != "keep":
                raise LibError(553, "the Library keeps PDFs")
            with self.lib.lock:
                self.lib_check_base(vp, base)
                self.lib.put_in_place(norm(vp), tmp, real)
                doc, ver = self.lib.record(norm(vp), real)
            kind = self.lib.finish(doc, real)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)
        self.note("stored a document (%d KB)" % (os.path.getsize(real) >> 10))
        self.reply(226, "stored %d %d %s" % (doc, ver, kind))

    # ---- editing
    def site_EDIT(self, arg):
        w = arg.split(None, 1)
        if w and w[0].upper() == "BEGIN":
            if self.edit_token:
                self.lib_drop_edit(self.edit_token)
            self.edit_token = secrets.token_hex(8)
            self.reply(200, self.edit_token)
            return
        if len(w) < 2 or not TOKEN.fullmatch(w[0]) or w[0] != self.edit_token:
            raise LibError(501, "SITE EDIT BEGIN, then SITE EDIT TOKEN path")
        token, vp = w[0], self.lpath(w[1])
        base, self.base = self.base, None
        real = self.back.check(vp)
        d = self.lib.doc(vp)
        new = d is None or not os.path.isfile(real)
        if new:
            # a new document from others' pages ("Save as" an edit, decided 2 Dec
            # 2026): built here from their masters, never from the Atari's
            # variant; with BASE 0 only, as a STOR of a new one
            if base != 0 or os.path.isdir(real):
                raise LibError(550, "no such document")
            if not os.path.isdir(os.path.dirname(real)):
                raise LibError(550, "no such folder")
            self.lib_new_name(vp)
        self.lib_check_base(vp, base)
        if not new:
            self.lib_not_over_a_source(real)
        self.reply(150, "send the page list")
        c = self.data()
        listed = b""
        try:
            while len(listed) < 65536:
                buf = c.recv(8192)
                if not buf:
                    break
                listed += buf
        finally:
            c.close()
        args = []
        for line in listed.decode("utf-8", "replace").splitlines():
            m = re.fullmatch(r"\s*(M|A([1-9][0-9]{0,2})|L ([0-9]+))\s+([0-9]+(?:-[0-9]*)?)\s*", line)
            if not line.strip():
                continue
            if not m:
                raise LibError(501, "the page list: a line that isn't one")
            if m.group(1) == "M":
                if new:
                    raise LibError(501, "the page list: M for a document that isn't there yet")
                src = real
            elif m.group(2):
                src = os.path.join(self.lib.root, AERA, "edit", "%s-%s.pdf" % (token, m.group(2)))
            else:
                o = self.lib.doc(doc_id=int(m.group(3)))
                if o is None:
                    raise LibError(550, "no Library document %s" % m.group(3))
                src = self.lib.real(o["path"])
                if is_picture(src):
                    # (a photo inserted, decided 3 Dec 2026: its page from
                    # aerapdf, the JPEG kept in it as it is)
                    src, _ = self.lib.make_variant(o, {"keep": "1"}, lambda done, total: self.reply(112, "work"))
                elif o["kind"] == "word" and not o["plain"]:
                    # (a Word file's pages: LibreOffice's PDF, decided 3 Dec 2026)
                    src = self.lib.word_master(o, lambda done, total: self.reply(112, "work"))
            if not os.path.isfile(src):
                raise LibError(550, "the page list names a file that isn't there")
            if args and args[-2] == src:
                args[-1] += "," + m.group(4)            # (runs of the same file: one entry)
            else:
                args += [src, m.group(4)]
        if not args:
            raise LibError(501, "the page list is empty")
        if len(args) // 2 > 16:
            raise LibError(501, "the page list names too many runs (16 at most)")
        tmp = os.path.join(self.lib.root, AERA, "incoming", secrets.token_hex(8) + ".pdf")
        try:
            p = subprocess.Popen([self.lib.tools.pdfedit, tmp] + args, stdin=subprocess.DEVNULL,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        except OSError:
            raise LibError(451, "no pdfedit on the Gateway")
        while True:
            try:
                _, err = p.communicate(timeout=20)
                break
            except subprocess.TimeoutExpired:
                self.reply(112, "work")             # (a 112 at least every 30 seconds)
        try:
            if p.returncode != 0 or not os.path.exists(tmp):
                raise LibError(451, "pdfedit: %s" % (err.decode("utf-8", "replace").strip()[-200:] or "it stopped"))
            with self.lib.lock:
                self.lib_check_base(vp, base)
                self.lib.put_in_place(norm(vp), tmp, real)
                doc, ver = self.lib.record(norm(vp), real)
            kind = self.lib.finish(doc, real)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)
        self.lib_drop_edit(token)
        self.edit_token = None
        self.note("edited a document")
        self.reply(226, "stored %d %d %s" % (doc, ver, kind))
