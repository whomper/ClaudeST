#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""backupgate - the Gateway's backup service, for EBackup on the Atari.

EBackup backs up the folders and files of any Atari (an ST, STE, TT,
Falcon or FireBee, under TOS, MiNT or MagiC) to the Gateway (decided 8 Dec
2026). This keeps them: each backup set's versions in a folder of its own
under the store, named at install (the Gateway's own storage by default,
another disk if given). A version is a folder of the files as they were; a file that
did not change since the version before is a hard link to it there, so a
version costs only what changed, and removing an old version frees only
what no other version shares. Up to N versions are kept (the Atari sends
its setting, 5 by default); a file deleted on the Atari stays in the
versions that have it until they expire.

The Atari speaks plain HTTP/1.1 on the home network, port 8980 (a request
and its answer a piece at a time; common's http.c keeps the connection):

    GET  /v1/                          is it there, and which version
    GET  /v1/ataris                    every Atari's sets: restore onto a new disk
    GET  /v1/sets?a=ATARI              one Atari's sets
    GET  /v1/versions?a=&s=            a set's versions, newest first
    GET  /v1/manifest?a=&s=[&v=]       a version's files (the newest without v):
                                       Compare is this one answer
    GET  /v1/file?a=&s=&v=&p=          a file of a version, Range for a piece
    GET  /v1/history?a=&s=&p=          the versions that hold a file, newest
                                       first: version TAB size TAB date TAB
                                       time TAB crc (Restore's versions)
    GET  /v1/counts?a=&s=              every path any version holds, and in
                                       how many: count TAB path (Compare's
                                       Ver. column)
    POST /v1/begin?a=&s=               start (or go on with) a backup: the
                                       files already safe, to be skipped, as
                                       a manifest ("EBACKUP 1 partial N")
    POST /v1/put?a=&s=&p=&off=&size=&date=&time=&attr=[&crc=]
                                       a piece of a file, or the whole of it
                                       (1.3); the last one with its CRC-32,
                                       or without it (1.3) for the
                                       Gateway's own: "safe" once on the disk
    POST /v1/list?a=&s=[&first=1]      every file now on the Atari, in pieces,
                                       a line each: size TAB date TAB time
                                       TAB attributes TAB path
    POST /v1/commit?a=&s=&keep=N       the backup made a version: the files
                                       not sent linked from the version
                                       before, the oldest beyond N removed;
                                       409 and the paths still missing
    POST /v1/abort?a=&s=               the backup dropped

a is the Atari's name, s the set's; p is a path as the Atari writes it
(C:\\DOCS\\LETTER.TXT), in its own character set, sent percent-encoded and
kept byte for byte. A manifest is text, a line for each file:

    EBACKUP 1 <version> <files>
    <size> TAB <date> TAB <time> TAB <attributes> TAB <crc32, 8 hex> TAB <path>

date and time as GEMDOS gives them (16 bits each, in decimal), the
attributes without the archive bit. The answer to a put is "at N" (go on
from byte N), or "safe" when the file is whole, its CRC right and its bytes written:
only then does EBackup clear the file's archive bit. A put at the wrong
offset is refused with 409 "at N", so a backup cut short goes on where the
Gateway has it.

The store's layout:

    STORE/<atari>/<set>/<version>/MANIFEST       (versions: 2026-12-08_180000)
    STORE/<atari>/<set>/<version>/C/DOCS/LETTER.TXT
    STORE/<atari>/<set>/.partial/                the backup under way

The store is the folder --store names (the installer's recipe fills it
in: /var/lib/backupgate by default, or a folder on another disk), and
backupgate writes nowhere else. The disk may be shared with other uses (a
Mac's Time Machine on a big USB disk): nothing outside the store is
touched, and a put that would leave less than --reserve MB free on the
disk is refused (507), so a backup never fills the disk for the others.
It needs a file system with hard links (ext4: not a FAT or exFAT disk),
and says so and stops at its start where the store has none.

The log names who backed up, how many files and bytes, never a file's name
or a set's (7.3). Standard Python 3 only, and aeragate.py next to it.
`aera-gateway install backup` sets it up as a service.

    backupgate.py --store DIR [--port 8980] [--reserve 1024] [--allow 192.168.1.60] [-v]
"""

import argparse
import errno
import os
import re
import shutil
import socket
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

import aeragate

VERSION = "1.7"

PIECE_MAX = 1 << 20         # the most a put carries in memory (EBackup 0.8 and before send 8 to 32 KB); a bigger
                            # one, a whole file (EBackup 0.9), goes to the disk as it comes
STREAM_PIECE = 1 << 16      # a whole file's body read and written this much at a time
LIST_MAX = 1 << 20          # the most a list piece carries
FILE_MAX = 0x7FFFFFFF       # a GEMDOS file's size is a long
KEEP_MAX = 99
NAME_RE = re.compile(r"^[^\x00-\x1f/\\:*?\"<>|\x7f]{1,32}$")
VERSION_RE = re.compile(r"^\d{4}-\d\d-\d\d_\d{6}(-\d{3})?$")
PARTIAL = ".partial"


class Config:
    allow = []              # the Ataris' addresses; empty: anyone on the home network
    store = None            # --store: no path of its own
    reserve = 1024 << 20    # bytes left free on the disk for its other uses
    verbose = False


class Refused(Exception):
    """an answer other than 200, with its words"""

    def __init__(self, status, text):
        super().__init__(text)
        self.status = status
        self.text = text


# one lock a set: a set's requests one at a time (the Atari sends one
# after another; this keeps two Ataris of the same name apart)
_locks = {}
_locks_lock = threading.Lock()

# a backup's pieces, timed on the Gateway's side (said at its commit, or at the next begin when it was cut short):
# how long they took to arrive, to be stored, and the Gateway's wait for the Atari between them. Counts and times
# only, never a name (7.3)
_times = {}
_times_lock = threading.Lock()


def times_add(key, nbytes, arriving, storing, waiting):
    with _times_lock:
        t = _times.setdefault(key, [0, 0, 0.0, 0.0, 0.0])
        t[0] += 1
        t[1] += nbytes
        t[2] += arriving
        t[3] += storing
        t[4] += waiting


def times_said(key, what):
    """the backup's pieces in a line, and forgotten; "" when it had none"""
    with _times_lock:
        t = _times.pop(key, None)
    if not t or not t[0]:
        return ""
    n, nbytes, arriving, storing, waiting = t
    rate = " (%d KB/s while arriving)" % (nbytes / 1024 / arriving) if arriving > 0.05 else ""
    return "%s: %d piece%s, %d KB: arriving %.1f s%s, stored %.1f s, waiting for the Atari %.1f s" % (
        what, n, "" if n == 1 else "s", nbytes >> 10, arriving, rate, storing, waiting)


def set_lock(atari, name):
    with _locks_lock:
        return _locks.setdefault((atari, name), threading.Lock())


# names and paths: what the Atari sends, never trusted

def check_name(v, what):
    if v is None or not NAME_RE.match(v) or v.startswith(".") or v.strip() != v:
        raise Refused(400, "backupgate: a bad %s name\n" % what)
    return v


def atari_path(p):
    """C:\\DOCS\\LETTER.TXT -> ("C/DOCS/LETTER.TXT", the same path as
    given); every part checked: no "." or "..", nothing empty, no slash,
    no control character"""
    if p is None or len(p) < 4 or len(p) > 1024 or p[1:3] != ":\\" or not ("A" <= p[0].upper() <= "Z"):
        raise Refused(400, "backupgate: a bad path\n")
    parts = p[3:].split("\\")
    for c in parts:
        if (not c or c in (".", "..") or len(c) > 255 or "/" in c
                or any(ord(ch) < 32 or ord(ch) == 127 for ch in c)):
            raise Refused(400, "backupgate: a bad path\n")
    return "/".join([p[0].upper()] + parts), p[0].upper() + p[1:]


def number(q, key, lo=0, hi=FILE_MAX, default=None):
    v = q.get(key, default)
    try:
        n = int(v)
    except (TypeError, ValueError):
        raise Refused(400, "backupgate: %s is missing or not a number\n" % key)
    if not lo <= n <= hi:
        raise Refused(400, "backupgate: %s out of range\n" % key)
    return n


# the store

def set_dir(atari, name):
    return os.path.join(Config.store, atari, name)


def versions(d):
    """a set's versions, oldest first"""
    try:
        return sorted(v for v in os.listdir(d) if VERSION_RE.match(v))
    except FileNotFoundError:
        return []


def read_manifest(path):
    """{atari path: (size, date, time, attr, crc)} of a MANIFEST file"""
    out = {}
    try:
        with open(path, "r", encoding="latin-1", newline="\n") as f:
            head = f.readline()
            if not head.startswith("EBACKUP 1 "):
                return out
            for line in f:
                e = line.rstrip("\n").split("\t", 5)
                if len(e) == 6:
                    out[e[5]] = (int(e[0]), int(e[1]), int(e[2]), int(e[3]), int(e[4], 16))
    except FileNotFoundError:
        pass
    return out


def manifest_text(version, files):
    lines = ["EBACKUP 1 %s %d\n" % (version or "-", len(files))]
    for p in sorted(files):
        size, date, tm, attr, crc = files[p]
        lines.append("%d\t%d\t%d\t%d\t%08x\t%s\n" % (size, date, tm, attr, crc, p))
    return "".join(lines).encode("latin-1")


def boot_id():
    """this start of the computer's id (Linux), "" where there is none"""
    try:
        with open("/proc/sys/kernel/random/boot_id") as f:
            return f.read().strip()
    except OSError:
        return ""


# a file is answered "safe" once its bytes are written, not synced: the computer keeps them through anything but
# a power cut, and a power cut is a new start, so begin reads back (CRC) only what was marked safe before it
# (1.5, 13 Dec 2026). Without a boot id, each file is synced as in 1.4
BOOT_ID = boot_id()
_booted = set()         # the partial backups whose SAFE has this start's "#boot" line (per process)


def fsync_dir(d):
    try:
        fd = os.open(d, os.O_RDONLY)
    except OSError:
        return
    try:
        os.fsync(fd)
    except OSError:
        pass
    finally:
        os.close(fd)


def free_bytes():
    """what the disk under the store has free for an ordinary user"""
    st = os.statvfs(Config.store)
    return st.f_bavail * st.f_frsize


def file_crc(path):
    crc = 0
    with open(path, "rb") as f:
        while True:
            b = f.read(65536)
            if not b:
                return crc & 0xFFFFFFFF
            crc = zlib.crc32(b, crc)


def links_ok(store):
    """Does the store take hard links? (ext4 does; FAT and exFAT don't)"""
    os.makedirs(store, exist_ok=True)
    a = os.path.join(store, ".linktest")
    b = a + "2"
    try:
        with open(a, "w") as f:
            f.write("x")
        os.link(a, b)
        return os.stat(a).st_ino == os.stat(b).st_ino
    except OSError:
        return False
    finally:
        for x in (a, b):
            try:
                os.unlink(x)
            except OSError:
                pass


def new_version_name(d):
    """the time on the Gateway's clock; where that isn't after the newest
    version (two in a second, a clock put back), the newest's name and a
    count, so the names always sort as the versions came"""
    v = time.strftime("%Y-%m-%d_%H%M%S")
    have = versions(d)
    if not have or v > have[-1]:
        return v
    m = re.match(r"^(.*_\d{6})(?:-(\d{3}))?$", have[-1])
    n = int(m.group(2) or 0) + 1
    if n > 999:
        raise Refused(500, "backupgate: no version name free\n")
    return "%s-%03d" % (m.group(1), n)


class Partial:
    """the backup under way, on the disk: STORE/a/s/.partial, its files at
    their places, SAFE (a manifest line for each file that is whole) and
    LIST (what the Atari has now, sent in pieces)"""

    def __init__(self, atari, name):
        self.dir = os.path.join(set_dir(atari, name), PARTIAL)

    def exists(self):
        return os.path.isdir(self.dir)

    def safe(self, unsure=None):
        """the files marked safe; unsure (a set) gets those marked since another start of the computer, whose
        bytes a power cut may have lost (1.5: "safe" no longer waits for a sync)"""
        out, boot = {}, None
        try:
            with open(os.path.join(self.dir, "SAFE"), "r", encoding="latin-1", newline="\n") as f:
                for line in f:
                    if line.startswith("#boot "):
                        boot = line[6:].strip()
                        continue
                    e = line.rstrip("\n").split("\t", 5)
                    if len(e) == 6 and line.endswith("\n"):
                        out[e[5]] = (int(e[0]), int(e[1]), int(e[2]), int(e[3]), int(e[4], 16))
                        if unsure is not None and boot is not None and boot != BOOT_ID:
                            unsure.add(e[5])
                        elif unsure is not None:
                            unsure.discard(e[5])
        except FileNotFoundError:
            pass
        return out

    def mark_safe(self, p, entry):
        with open(os.path.join(self.dir, "SAFE"), "a", encoding="latin-1", newline="\n") as f:
            # a new SAFE (a commit or an abort removes the backup's folder, and the next one in the same run makes
            # another) has its own "#boot" line too
            if BOOT_ID and (self.dir not in _booted or f.tell() == 0):
                f.write("#boot %s\n" % BOOT_ID)    # (the lines after it written since this start of the computer)
                _booted.add(self.dir)
            f.write("%d\t%d\t%d\t%d\t%08x\t%s\n" % (entry + (p,)))
            f.flush()       # (made durable with the rest at commit, os.sync: begin checks each file is there)

    def listed(self):
        out = {}
        try:
            with open(os.path.join(self.dir, "LIST"), "r", encoding="latin-1", newline="\n") as f:
                for line in f:
                    e = line.rstrip("\r\n").split("\t", 4)
                    if len(e) == 5:
                        try:
                            out[atari_path(e[4])[1]] = (int(e[0]), int(e[1]), int(e[2]), int(e[3]))
                        except (Refused, ValueError):
                            raise Refused(400, "backupgate: a bad line in the list\n")
        except FileNotFoundError:
            pass
        return out


# the requests

def file_is(pt, p, size, crc=None):
    """the backup under way has p, size bytes (and with crc, those bytes: read back)"""
    try:
        path = os.path.join(pt.dir, "files", atari_path(p)[0])
        return os.path.getsize(path) == size and (crc is None or file_crc(path) == crc)
    except (OSError, Refused):
        return False


def do_begin(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    pt = Partial(a, s)
    os.makedirs(pt.dir, exist_ok=True)
    # safe only what is there whole: a power cut before the commit's sync may have lost a folder's entry, or the
    # bytes of a file marked safe before it (read back: its CRC)
    unsure = set()
    safe = {p: e for p, e in pt.safe(unsure).items() if file_is(pt, p, e[0], e[4] if p in unsure else None)}
    return 200, manifest_text("partial", safe), "begins (%d files safe already)" % len(safe)


def do_partial(q):
    """1.6: what a backup cut short has safe, for Compare (an identical file is Same, decided 14 Dec 2026): begin's
    list without beginning: nothing made, nothing read back (Compare only marks; the backup's begin checks)"""
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    pt = Partial(a, s)
    if not pt.exists():
        return 200, manifest_text("partial", {}), None
    safe = {p: e for p, e in pt.safe().items() if file_is(pt, p, e[0])}
    return 200, manifest_text("partial", safe), None


def do_put(q, body, rest=None):
    """a piece of a file: body, or (1.3) n bytes from rest, a reader of the request's body, written as they come
    (a whole file, EBackup 0.9). Refused before its body is read, the body is read all the same and let go, so the
    Atari, still sending it, hears why"""
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    rel, p = atari_path(q.get("p"))
    off = number(q, "off")
    size = number(q, "size")
    date, tm = number(q, "date", 0, 65535), number(q, "time", 0, 65535)
    attr = number(q, "attr", 0, 255) & ~0x20
    want = q.get("crc")
    if want is not None and not re.match(r"^[0-9A-Fa-f]{1,8}$", want):
        raise Refused(400, "backupgate: a bad crc\n")
    n = len(body) if rest is None else rest.n
    pt = Partial(a, s)
    if not pt.exists():
        raise Refused(409, "backupgate: no backup begun\n")
    if off + n > size:
        raise Refused(400, "backupgate: more than the file's size\n")
    dest = os.path.join(pt.dir, "files", rel)
    have = os.path.getsize(dest) if os.path.isfile(dest) else 0
    if off == 0 and have:           # a file started again from its start
        have = 0
        os.unlink(dest)
    if off != have:
        raise Refused(409, "at %d\n" % have)
    if n and free_bytes() - n < Config.reserve:
        raise Refused(507, "backupgate: the Gateway's disk is full\n")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    crc = 0
    with open(dest, "r+b" if off else "wb") as f:
        f.seek(off)
        if rest is None:
            f.write(body)
            crc = zlib.crc32(body)
        else:
            while rest.n:
                b = rest.read(STREAM_PIECE)
                f.write(b)
                crc = zlib.crc32(b, crc)
        done = off + n
        if done < size:
            return 200, b"at %d\n" % done, None
        f.flush()
        # the file's bytes on the disk before "safe" (and its archive bit cleared on the Atari); its folder's entry
        # and SAFE's line wait for the commit's one sync: three syncs a file made an SD card's Gateway answer in
        # 500 ms every second or third file of a backup of 17,836 files (1.4, 13 Dec 2026)
        if not BOOT_ID:
            (os.fdatasync if hasattr(os, "fdatasync") else os.fsync)(f.fileno())
    # the file's CRC: taken as it came when it came whole, else read back; the Atari's, when it sent one, compared
    crc = crc & 0xFFFFFFFF if off == 0 else file_crc(dest)
    if want is not None and crc != int(want, 16):
        os.unlink(dest)
        raise Refused(422, "crc %08x\n" % crc)
    pt.mark_safe(p, (size, date, tm, attr, crc))
    return 200, b"safe\n", None


class Body:
    """a request's body read as it comes, n bytes of it left"""

    def __init__(self, handler, n):
        self.h, self.n = handler, n

    def read(self, most):
        b = self.h.rfile.read(min(most, self.n))
        if not b:
            self.h.close_connection = True
            raise Refused(400, "backupgate: the body ended early\n")
        self.n -= len(b)
        return b

    def drain(self):
        while self.n:
            self.read(STREAM_PIECE)


def do_list(q, body):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    pt = Partial(a, s)
    if not pt.exists():
        raise Refused(409, "backupgate: no backup begun\n")
    # each line checked now, so commit never meets a bad one
    for line in body.decode("latin-1").split("\n"):
        line = line.rstrip("\r")
        if not line:
            continue
        e = line.split("\t", 4)
        if len(e) != 5:
            raise Refused(400, "backupgate: a bad line in the list\n")
        try:
            [int(x) for x in e[:4]]
        except ValueError:
            raise Refused(400, "backupgate: a bad line in the list\n")
        atari_path(e[4])
    mode = "wb" if q.get("first") == "1" else "ab"
    with open(os.path.join(pt.dir, "LIST"), mode) as f:
        f.write(body if body.endswith(b"\n") or not body else body + b"\n")
    return 200, b"ok\n", None


def do_commit(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    keep = number(q, "keep", 1, KEEP_MAX)
    d = set_dir(a, s)
    pt = Partial(a, s)
    if not pt.exists():
        raise Refused(409, "backupgate: no backup begun\n")
    unsure = set()
    listed, safe = pt.listed(), pt.safe(unsure)
    have = versions(d)
    last = os.path.join(d, have[-1]) if have else None
    before = read_manifest(os.path.join(last, "MANIFEST")) if last else {}
    files, missing, sent, linked = {}, [], 0, 0
    for p, (size, date, tm, attr) in listed.items():
        rel = atari_path(p)[0]
        attr &= ~0x20
        e = safe.get(p)
        if e and e[:3] == (size, date, tm) and file_is(pt, p, size, e[4] if p in unsure else None):
            files[p] = (size, date, tm, attr, e[4])
            sent += 1
            continue
        b = before.get(p)
        src = os.path.join(last, rel) if last else None
        if b and b[:3] == (size, date, tm) and os.path.isfile(src):
            dst = os.path.join(pt.dir, "files", rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if os.path.exists(dst):
                os.unlink(dst)
            os.link(src, dst)
            files[p] = (size, date, tm, attr, b[4])
            linked += 1
            continue
        missing.append(p)
    if missing:
        body = ("missing %d\n" % len(missing) + "".join(p + "\n" for p in sorted(missing))).encode("latin-1")
        return 409, body, "commit: %d files missing" % len(missing)
    # what was sent but is no longer on the Atari goes
    for p in set(safe) - set(files):
        try:
            os.unlink(os.path.join(pt.dir, "files", atari_path(p)[0]))
        except (OSError, Refused):
            pass
    # every file sent, its folder's entry and SAFE durable at once, before the version is made of them
    if hasattr(os, "sync"):
        os.sync()
    v = new_version_name(d)
    vd = os.path.join(d, v)
    os.makedirs(os.path.join(pt.dir, "files"), exist_ok=True)
    with open(os.path.join(pt.dir, "files", "MANIFEST"), "wb") as f:
        f.write(manifest_text(v, files))
        f.flush()
        os.fsync(f.fileno())
    os.rename(os.path.join(pt.dir, "files"), vd)
    shutil.rmtree(pt.dir, ignore_errors=True)
    fsync_dir(d)
    gone = versions(d)[:-keep]
    for old in gone:
        shutil.rmtree(os.path.join(d, old), ignore_errors=True)
    nbytes = sum(e[0] for e in files.values())
    text = "%s\t%d\t%d\n" % (v, len(files), nbytes)
    return 200, text.encode(), "backed up: %d files, %d sent, %d kept, %d versions removed" % (
        len(files), sent, linked, len(gone))


def do_abort(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    pt = Partial(a, s)
    shutil.rmtree(pt.dir, ignore_errors=True)
    return 200, b"ok\n", "dropped a backup"


def version_dir(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    d = set_dir(a, s)
    have = versions(d)
    v = q.get("v")
    if v is None:
        return (os.path.join(d, have[-1]), have[-1]) if have else (None, None)
    if not VERSION_RE.match(v) or v not in have:
        raise Refused(404, "backupgate: no such version\n")
    return os.path.join(d, v), v


def do_manifest(q):
    vd, v = version_dir(q)
    if vd is None:          # a set never backed up: everything is New
        return 200, manifest_text(None, {}), None
    with open(os.path.join(vd, "MANIFEST"), "rb") as f:
        return 200, f.read(), None


def set_summary(d):
    have = versions(d)
    if not have:
        return None
    m = os.path.join(d, have[-1], "MANIFEST")
    files = read_manifest(m)
    return "%d\t%s\t%d\t%d" % (len(have), have[-1], len(files), sum(e[0] for e in files.values()))


def subdirs(d):
    try:
        return sorted(x for x in os.listdir(d) if not x.startswith(".") and os.path.isdir(os.path.join(d, x)))
    except FileNotFoundError:
        return []


def do_sets(q):
    a = check_name(q.get("a"), "Atari")
    lines = []
    for s in subdirs(os.path.join(Config.store, a)):
        summary = set_summary(set_dir(a, s))
        if summary:
            lines.append("%s\t%s\n" % (s, summary))
    return 200, "".join(lines).encode("latin-1"), None


def do_ataris(q):
    lines = []
    for a in subdirs(Config.store):
        if not NAME_RE.match(a):
            continue
        for s in subdirs(os.path.join(Config.store, a)):
            summary = set_summary(set_dir(a, s))
            if summary:
                lines.append("%s\t%s\t%s\n" % (a, s, summary))
    return 200, "".join(lines).encode("latin-1"), None


def do_history(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    p = atari_path(q.get("p"))[1]
    d = set_dir(a, s)
    lines = []
    for v in reversed(versions(d)):
        e = read_manifest(os.path.join(d, v, "MANIFEST")).get(p)
        if e:
            lines.append("%s\t%d\t%d\t%d\t%08x\n" % (v, e[0], e[1], e[2], e[4]))
    return 200, "".join(lines).encode(), None


def do_counts(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    d = set_dir(a, s)
    n = {}
    for v in versions(d):
        for p in read_manifest(os.path.join(d, v, "MANIFEST")):
            n[p] = n.get(p, 0) + 1
    return 200, "".join("%d\t%s\n" % (c, p) for p, c in sorted(n.items())).encode("latin-1"), None


def do_versions(q):
    a, s = check_name(q.get("a"), "Atari"), check_name(q.get("s"), "set")
    d = set_dir(a, s)
    lines = []
    for v in reversed(versions(d)):
        files = read_manifest(os.path.join(d, v, "MANIFEST"))
        lines.append("%s\t%d\t%d\n" % (v, len(files), sum(e[0] for e in files.values())))
    return 200, "".join(lines).encode(), None


def query(path):
    u = urlsplit(path)
    q = {k: v[0] for k, v in parse_qs(u.query, keep_blank_values=True, encoding="latin-1",
                                         errors="strict").items()}
    return u.path, q


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "backupgate/" + VERSION
    # each answer goes out at once (TCP_NODELAY) and whole (answer(): one write): with Nagle on, a short answer
    # waited for the Atari's delayed ACK, once a 32 KB piece; a client that delays its ACKs, as STinG may, went
    # from 365 to over 700 KB/s on this computer's loopback (9 Dec 2026)
    disable_nagle_algorithm = True

    def log_message(self, fmt, *args):
        # http.server's own errors: their text can hold the request line,
        # with a file's name in it, so the status alone (7.3)
        if Config.verbose:
            code = args[0] if args and isinstance(args[0], int) else "-"
            aeragate.say("%s refused: %s" % (self.address_string(), code))

    def log_request(self, code="-", size="-"):
        pass                # say() names who and how many, never a path

    def handle(self):
        try:
            super().handle()
        except (ConnectionResetError, BrokenPipeError, socket.timeout):
            pass            # the Atari went away: nothing to say

    def answer(self, status, body, ctype="text/plain; charset=iso-8859-1", extra=()):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in extra:
            self.send_header(k, v)
        if self.close_connection:
            self.send_header("Connection", "close")
        # the headers and the body in one write, not two (end_headers' flush, then the body's)
        self._headers_buffer.append(b"\r\n")
        if self.command != "HEAD":
            self._headers_buffer.append(body)
        self.flush_headers()

    def who(self, q):
        a = q.get("a")
        return "%s %s" % (self.client_address[0], a if a and NAME_RE.match(a) else "-")

    def body_length(self, limit):
        n = self.headers.get("Content-Length")
        if self.headers.get("Transfer-Encoding") or n is None:
            self.close_connection = True
            raise Refused(411, "backupgate: a body needs its Content-Length\n")
        try:
            n = int(n)
        except ValueError:
            n = -1
        if not 0 <= n <= limit:
            self.close_connection = True
            raise Refused(413, "backupgate: too big a piece\n")
        return n

    def read_body(self, limit):
        n = self.body_length(limit)
        body = b""
        while len(body) < n:
            b = self.rfile.read(n - len(body))
            if not b:
                self.close_connection = True
                raise Refused(400, "backupgate: the body ended early\n")
            body += b
        return body

    def parse_request(self):
        # the request's line is in: its time, for the pieces' times (times_add)
        self.t_line = time.monotonic()
        return super().parse_request()

    def serve(self, post):
        path, q, rest = "-", {}, None
        t_line = getattr(self, "t_line", time.monotonic())
        waited = t_line - self.t_done if getattr(self, "t_done", None) else 0.0
        try:
            if not aeragate.client_ok(self.client_address[0], Config.allow):
                self.close_connection = True
                raise Refused(403, "backupgate: this address may not use the Gateway\n")
            try:
                path, q = query(self.path)
            except (UnicodeError, ValueError):
                raise Refused(400, "backupgate: a bad request\n")
            body = b""
            if post and path == "/v1/put":
                # a piece in memory, as before; a whole file (1.3) to the disk as it comes
                n = self.body_length(FILE_MAX)
                if n > PIECE_MAX:
                    rest = Body(self, n)
                else:
                    body = self.read_body(PIECE_MAX)
            elif post:
                body = self.read_body(LIST_MAX)
            routes = {"/v1/begin": do_begin, "/v1/commit": do_commit, "/v1/abort": do_abort} if post else \
                     {"/v1/manifest": do_manifest, "/v1/sets": do_sets, "/v1/ataris": do_ataris,
                      "/v1/versions": do_versions, "/v1/history": do_history, "/v1/counts": do_counts,
                      "/v1/partial": do_partial}
            if path in ("/", "/v1", "/v1/") and not post:
                free = max(0, free_bytes() - Config.reserve) >> 20
                self.answer(200, ("backupgate %s is running. Put this address in EBackup's Settings, "
                                  "Gateway.\nfree %d MB\n" % (VERSION, free)).encode())
                return
            if path == "/v1/file" and not post:
                self.send_file(q)
                return
            t_body = time.monotonic()
            if path in ("/v1/put", "/v1/list") and post:
                with set_lock(q.get("a"), q.get("s")):
                    try:
                        status, out, note = do_put(q, body, rest) if path == "/v1/put" else do_list(q, body)
                    except Refused:
                        if rest is not None:
                            rest.drain()    # the Atari still sending: its body taken, so it hears why
                        raise
                if path == "/v1/put":
                    # a whole file's arriving is its body's, read while it was stored: said as arriving
                    stored = time.monotonic() - t_body
                    n = len(body) if rest is None else int(self.headers.get("Content-Length"))
                    times_add((q.get("a"), q.get("s")), n, t_body - t_line + (stored if rest else 0),
                              0.0 if rest else stored, waited)
                    if status == 200:
                        self.tell_rate("in", n, t_line)
            elif path in routes:
                with set_lock(q.get("a"), q.get("s")):
                    status, out, note = routes[path](q)
                if path in ("/v1/begin", "/v1/commit", "/v1/abort"):
                    said = times_said((q.get("a"), q.get("s")),
                                      "the backup before, cut short" if path == "/v1/begin" else "the backup")
                    if said:
                        aeragate.say("%s %s" % (self.who(q), said))
            else:
                raise Refused(404, "backupgate: no such request\n")
            if note:
                aeragate.say("%s %s" % (self.who(q), note))
            self.answer(status, out)
            self.t_done = time.monotonic()
        except Refused as r:
            if Config.verbose or r.status >= 500:
                aeragate.say("%s %s -> %d" % (self.who(q), path, r.status))
            self.answer(r.status, r.text.encode("latin-1", "replace"))
        except OSError as e:
            if rest is not None and rest.n:
                self.close_connection = True    # a whole file's body not all read: the line can't go on
            if e.errno == errno.ENOSPC:
                aeragate.say("%s the store is full" % self.who(q))
                self.answer(507, b"backupgate: the Gateway's disk is full\n")
            else:
                aeragate.say("%s %s: %s" % (self.who(q), path, e.strerror))
                self.answer(500, b"backupgate: the Gateway can't read or write its store\n")

    def tell_rate(self, way, nbytes, t0):
        """1.7: a transfer's figures to the Gateway's dashboard (decided 16 Dec 2026): the Atari, the way, its bytes
        and its milliseconds, never what was moved (an aeragate before it has none: nothing said)"""
        tell = getattr(aeragate, "tell_rate", None)
        if tell:
            tell(self.client_address[0], way, nbytes, int((time.monotonic() - t0) * 1000))

    def send_file(self, q):
        t0 = time.monotonic()
        vd, v = version_dir(q)
        rel, p = atari_path(q.get("p"))
        if vd is None:
            raise Refused(404, "backupgate: no such version\n")
        f_path = os.path.join(vd, rel)
        if not os.path.isfile(f_path):
            raise Refused(404, "backupgate: no such file\n")
        size = os.path.getsize(f_path)
        first, last = 0, size - 1
        status, extra = 200, [("Accept-Ranges", "bytes")]
        rng = self.headers.get("Range")
        if rng:
            m = re.match(r"^bytes=(\d+)-(\d*)$", rng.strip())
            if not m or int(m.group(1)) >= max(size, 1):
                self.answer(416, b"", extra=[("Content-Range", "bytes */%d" % size)])
                return
            first = int(m.group(1))
            if m.group(2):
                last = min(int(m.group(2)), size - 1)
            if last < first:
                self.answer(416, b"", extra=[("Content-Range", "bytes */%d" % size)])
                return
            status = 206
            extra.append(("Content-Range", "bytes %d-%d/%d" % (first, last, size)))
        n = last - first + 1 if size else 0
        self.send_response(status)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(n))
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        sent = 0
        try:
            with open(f_path, "rb") as f:
                f.seek(first)
                while n > 0:
                    b = f.read(min(n, 65536))
                    if not b:           # the file shrank under us: the connection can't go on
                        self.close_connection = True
                        return
                    self.wfile.write(b)
                    n -= len(b)
                    sent += len(b)
        finally:
            self.tell_rate("out", sent, t0)

    def do_GET(self):
        self.serve(False)

    def do_POST(self):
        self.serve(True)

    do_PUT = do_POST

    def do_HEAD(self):
        self.close_connection = True
        self.answer(405, b"backupgate: GET, POST and PUT\n")

    do_DELETE = do_PATCH = do_OPTIONS = do_HEAD


def parser():
    """the command line (aera-gateway reads a service's settings with it)"""
    ap = argparse.ArgumentParser(description="The Gateway's backup service, for EBackup on the Atari")
    ap.add_argument("--port", type=int, default=8980)
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--store", required=True,
                    help="the folder the backups are kept in, and the only one written (ext4: it needs hard links)")
    ap.add_argument("--reserve", type=int, default=1024,
                    help="MB always left free on the store's disk for its other uses (default 1024)")
    ap.add_argument("--allow", action="append", default=[],
                    help="only this Atari's address may use the gateway (may repeat)")
    ap.add_argument("-v", "--verbose", action="store_true")
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    Config.allow = a.allow
    Config.store = os.path.abspath(a.store)
    Config.reserve = max(0, a.reserve) << 20
    Config.verbose = a.verbose
    if not links_ok(Config.store):
        aeragate.say("backupgate: %s can't keep hard links, which the versions share files with: "
                     "the store needs a Linux file system (ext4), not FAT or exFAT" % Config.store)
        raise SystemExit(1)
    srv = ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.daemon_threads = True
    aeragate.say("backupgate %s listening on %s:%d" % (VERSION, a.bind, a.port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
