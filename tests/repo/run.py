#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""src/repo.c, the Library's client, against a stand-in Library: the
replies of EPDF's docs/LIBRARY.md (eftpgate's --library), each answer the
client must understand, the errors included, with no PDF tools. EPDF's
tests/library.py runs the same repotest against eftpgate itself.

    run.py build/repotest
"""
import base64
import os
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading

DOCS = {  # path: (id, ver, pages, bytes, locked)
    "/Welcome.pdf": (1, 3, 2, 3000, 0),
    "/Manuals/Atari ST Internals.pdf": (318, 4, 126, 20000, 0),
    "/Manuals/Secret.pdf": (7, 1, 9, 5000, 1),
}
PASSWORD = "sésame ouvre-toi"
SEEN = []          # every command line the stand-in got (the password's shown as "password=...")
GOT = {}           # what the stand-in was given: passwords, edit lists, stored files


class Lib(socketserver.StreamRequestHandler):
    old = False    # a Gateway before the password (501 no option password)

    def reply(self, code, text):
        self.wfile.write(("%d %s\r\n" % (code, text)).encode("utf-8"))

    def data(self):
        c, _ = self.pasv.accept()
        self.pasv.close()
        return c

    def handle(self):
        self.sort = None
        self.base = None
        self.pw = None
        self.prepared = None
        self.token = None
        self.cwd = "/"
        self.reply(220, "the stand-in Library")
        while True:
            line = self.rfile.readline()
            if not line:
                return
            line = line.decode("utf-8").rstrip("\r\n")
            verb, _, arg = line.partition(" ")
            verb = verb.upper()
            SEEN.append("SITE VARIANT password=..." if "password=" in line else line)
            if verb == "USER":
                self.reply(331, "password")
            elif verb == "PASS":
                GOT["pass"] = arg
                self.reply(230, "the Library: %d documents" % len(DOCS))
            elif verb == "FEAT":
                self.wfile.write(b"211-Features\r\n UTF8\r\n MLST type*;size*;modify*;AERA.id*;AERA.ver*;"
                                 b"AERA.pages*;AERA.locked*;\r\n SIZE\r\n MDTM\r\n211 End\r\n")
            elif verb in ("OPTS", "TYPE", "NOOP"):
                self.reply(200, "ok")
            elif verb == "PWD":
                self.reply(257, '"%s"' % self.cwd)
            elif verb == "CWD":
                self.cwd = arg
                self.reply(250, "ok")
            elif verb == "SYST":
                self.reply(215, "UNIX Type: L8")
            elif verb == "EPSV":
                self.reply(502, "no")
            elif verb == "PASV":
                self.pasv = socket.socket()
                self.pasv.bind(("127.0.0.1", 0))
                self.pasv.listen(1)
                p = self.pasv.getsockname()[1]
                self.reply(227, "Entering Passive Mode (127,0,0,1,%d,%d)" % (p >> 8, p & 255))
            elif verb == "MLSD":
                self.reply(150, "the listing")
                c = self.data()
                d = arg.rstrip("/") + "/"
                out = []
                if d == "/":
                    out.append("type=dir;modify=20261201101500; Manuals")
                for p, (i, v, pg, n, lk) in DOCS.items():
                    if p.rsplit("/", 1)[0] + "/" == d:
                        out.append("type=file;size=%d;modify=20261130120000;AERA.id=%d;AERA.ver=%d;AERA.pages=%d;%s %s"
                                   % (n, i, v, pg, "AERA.locked=1;" if lk else "", p.rsplit("/", 1)[1]))
                c.sendall("".join(l + "\r\n" for l in out).encode("utf-8"))
                c.close()
                self.reply(226, "done")
            elif verb in ("DELE", "RMD"):
                GOT.setdefault("deleted", []).append((verb, arg))
                self.reply(250, "to the trash")
            elif verb == "RNFR":
                self.rnfr = arg
                self.reply(350, "the name to give it")
            elif verb == "RNTO":
                fr, self.rnfr = getattr(self, "rnfr", None), None
                if fr is None:
                    self.reply(503, "RNFR first")
                elif arg in DOCS:
                    self.reply(550, "already there")
                else:
                    GOT.setdefault("renamed", []).append((fr, arg))
                    self.reply(250, "renamed")
            elif verb == "SITE":
                self.site(arg)
            elif verb == "RETR":
                if self.prepared != arg:
                    self.reply(450, "SITE PREPARE first")
                    continue
                self.reply(150, "the document")
                c = self.data()
                c.sendall(b"%PDF" + b"x" * (DOCS[arg][3] - 4))
                c.close()
                GOT["retr"] = GOT.get("retr", 0) + 1
                self.reply(226, "sent")
            elif verb == "STOR":
                base, self.base = self.base, None
                if arg.startswith("/.aera/edit/"):
                    self.reply(150, "ready")
                    c = self.data()
                    GOT.setdefault("inserted", []).append((arg, self.recv_all(c)))
                    self.reply(226, "stored")
                    continue
                there = DOCS.get(arg)
                if base == 0 and there:
                    self.reply(450, "already there %d" % there[1])
                    continue
                if base not in (None, "ANY", 0) and there and there[1] != base:
                    self.reply(450, "changed elsewhere %d" % there[1])
                    continue
                self.reply(150, "ready")
                c = self.data()
                GOT["stored"] = self.recv_all(c)
                v = there[1] + 1 if there else 1
                self.reply(226, "stored %d %d %s" % (there[0] if there else 9, v,
                                                     "master" if arg.endswith(".pdf") else "plain"))
            elif verb == "QUIT":
                self.reply(221, "bye")
                return
            else:
                self.reply(502, "not here")

    def recv_all(self, c):
        b = b""
        while True:
            k = c.recv(8192)
            if not k:
                break
            b += k
        c.close()
        return b

    def site(self, arg):
        w, _, rest = arg.partition(" ")
        w = w.upper()
        if w == "SORT":
            self.reply(200, "sorted by %s" % rest.split()[0])
        elif w == "BASE":
            self.base = "ANY" if rest.upper() == "ANY" else int(rest)
            self.reply(200, "base %s" % rest)
        elif w == "VARIANT":
            if rest.upper() == "RESET":
                self.pw = None
                self.reply(200, "variant original")
                return
            k, _, v = rest.partition("=")
            if k == "password":
                if self.old:
                    self.reply(501, "no option password")
                    return
                assert len(v) <= 480, "a piece of %d" % len(v)
                GOT["pieces"] = GOT.get("pieces", 0) + 1
                self.pw = (self.pw or "") + v
            self.reply(200, "variant set")
        elif w == "FIND":
            a = rest.split(None, 3)
            kind = a[0].upper()
            start, count = int(a[1]), int(a[2])
            words = a[3].lower().split() if len(a) > 3 else []
            GOT.setdefault("find", []).append((kind, self.cwd, " ".join(words)))
            top = self.cwd.rstrip("/") + "/"
            rows = []
            for p, (i, v, pg, n, lk) in sorted(DOCS.items()):
                if kind == "TITLE" and not p.startswith(top):
                    continue
                title = p.rsplit("/", 1)[1].lower()
                if kind == "TITLE" and not all(w_ in title for w_ in words):
                    continue
                state = "locked" if lk else "ready" if i == 318 else "making" if i == 1 else None
                rows.append("type=file;size=%d;modify=20261130120000;AERA.id=%d;AERA.ver=%d;AERA.pages=%d;%s"
                            "AERA.added=20261128091500;%s %s" % (n, i, v, pg, "AERA.locked=1;" if lk else "",
                                                                  "AERA.state=%s;" % state if state else "",
                                                                  p[len(top):] if kind == "TITLE" else p[1:]))
            rows.append("type=file;size=4096;modify=20261130120000;AERA.id=50;AERA.ver=1;AERA.kind=word; Letter.docx")
            self.reply(150, "the documents")
            c = self.data()
            c.sendall("".join(l + "\r\n" for l in rows[start:start + count]).encode("utf-8"))
            c.close()
            self.reply(226, "found %d ready %d" % (len(rows), 1) if kind == "TITLE" else "found %d" % len(rows))
        elif w == "TRASH":
            a = rest.split(None, 1)
            if a[0].upper() == "LIST":
                f, k = (int(x) for x in a[1].split())
                rows = ["318-3-20261209101500.pdf\t318\t3\t20261209101500\t120\t19000\t/Manuals/Atari ST Internals.pdf",
                        "old.pdf\t0\t0\t20261201080000\t0\t777\t/Old/old.pdf"]
                self.reply(150, "the trash")
                c = self.data()
                c.sendall("".join(l + "\r\n" for l in rows[f:f + k]).encode("utf-8"))
                c.close()
                self.reply(226, "found %d" % len(rows))
            elif a[0].upper() == "RESTORE":
                GOT["restore"] = a[1]
                self.reply(226, "restored 318 6 /Manuals/Atari ST Internals 2.pdf")
            elif a[0].upper() == "EMPTY":
                self.reply(226, "emptied 7")
            else:
                self.reply(501, "no")
        elif w == "PREPARE" and rest.upper().startswith("LATER "):
            path = rest[6:]
            d = DOCS.get(path)
            if not d:
                self.reply(550, "no such document")
            elif d[4]:
                self.reply(450, "protected: the password comes with PREPARE")
            else:
                GOT["later"] = path
                self.reply(200, "queued")
        elif w == "SEARCH":
            a = rest.split(None, 2)
            start, count = int(a[0]), int(a[1])
            rows = [(318, 4, 126, 12, "/Manuals/Atari ST Internals.pdf")] + \
                   [(100 + i, 1, 10 + i, i + 1, "/Notes/Internals note %d.pdf" % (i + 2)) for i in range(59)]
            self.reply(150, "the results")
            c = self.data()
            c.sendall("".join("%d\t%d\t%d\t%d\t%s%s\r\n" % (r + ("\t\u2026the \x02Atari\x03 has\u2026\tlater" if r[0] == 318 else "",))
                              for r in rows[start:start + count]).encode("utf-8"))
            c.close()
            GOT["search_cwd"] = self.cwd
            GOT["search_words"] = a[2]
            self.reply(226, "found %d" % len(rows))
        elif w == "PREPARE":
            pw, self.pw = self.pw, None
            d = DOCS.get(rest)
            if not d:
                self.reply(550, "no such document")
                return
            if d[4]:
                if not pw or base64.b64decode(pw).decode("utf-8") != PASSWORD:
                    self.reply(450, "the PDF needs a password")
                    return
                GOT["pw_ok"] = True
            for i in (40, 90):
                self.reply(112, "work %d of %d" % (i * d[2] // 100, d[2]))
            self.prepared = rest
            self.reply(200, "ready %d %d %d" % (d[0], d[1], d[3]))
        elif w == "EDIT":
            a = rest.split(None, 1)
            if a[0].upper() == "BEGIN":
                self.token = "0123456789abcdef"
                self.reply(200, self.token)
                return
            base, self.base = self.base, None
            if a[0] != self.token:
                self.reply(501, "SITE EDIT BEGIN first")
                return
            there = DOCS[a[1]]
            if base != there[1]:
                self.reply(450, "changed elsewhere %d" % there[1])
                return
            self.reply(150, "send the page list")
            c = self.data()
            GOT["list"] = self.recv_all(c).decode("utf-8")
            for i in (3, 9):
                self.reply(112, "work %d of 9" % i)
            self.reply(226, "stored %d %d master" % (there[0], there[1] + 1))
        else:
            self.reply(502, "no SITE %s" % w)


fails = []


def check(ok, what):
    print("%s  %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        fails.append(what)


def session(exe, port, script, env=None):
    with tempfile.TemporaryDirectory() as cache:
        e = dict(os.environ, **(env or {}))
        r = subprocess.run([exe, "127.0.0.1", str(port), cache], input=script.encode("utf-8"), capture_output=True,
                           env=e, timeout=60)
        left = os.listdir(cache)
        return r.stdout.decode("utf-8", "replace").splitlines(), left, r.stderr.decode("utf-8", "replace")


def main():
    exe = sys.argv[1]
    srv = socketserver.ThreadingTCPServer(("127.0.0.1", 0), Lib)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    port = srv.server_address[1]
    tmp = tempfile.mkdtemp()
    logf = os.path.join(tmp, "conn.log")
    new = os.path.join(tmp, "new.pdf")
    open(new, "wb").write(b"%PDF-1.4 a new document")
    ins = os.path.join(tmp, "ins.pdf")
    open(ins, "wb").write(b"%PDF-1.4 inserted")
    lst = os.path.join(tmp, "list.txt")
    open(lst, "w").write("M 1-2\nA1 1-3\nM 4-126\nL 77 2-5\n")

    out, left, err = session(exe, port, "\n".join([
        "list / 0 0", "list /Manuals 0 0", "list /Manuals 1 1",
        "search /Manuals 0 50 atari internals", "search /Manuals 50 50 atari internals",
        "variant pages=mono&pictures=screen|pens=000000ff0000",
        "fetch\t/Manuals/Atari ST Internals.pdf\t0", "fetch\t/Manuals/Atari ST Internals.pdf\t0",
        "fetch /Manuals/Secret.pdf 1",
        "store %s /Manuals/New.pdf 0" % new, "store\t%s\t/Manuals/Atari ST Internals.pdf\t3" % new,
        "store %s /Welcome.pdf 0" % new, "store %s /Welcome.pdf 3" % new,
        "store %s /Mail/a.zip -1" % new,
        "edit\t/Manuals/Atari ST Internals.pdf\t4\t%s\t%s" % (lst, ins),
        "edit\t/Manuals/Atari ST Internals.pdf\t2\t%s" % lst,
    ]) + "\n", {"REPO_LOG": logf})
    if err.strip():
        print(err)
    o = "\n".join(out)
    check("open 1" in out, "logged in as library")
    check("E Manuals|1|0|0|0|0|-1" in out and "E Welcome.pdf|0|1|3|2|0|3000" in out, "the top folder: a folder, a document's facts")
    check("E Atari ST Internals.pdf|0|318|4|126|0|20000" in out and "E Secret.pdf|0|7|1|9|1|5000" in out,
          "\\Manuals\\: pages, id, version, the locked fact")
    check(SEEN.count("SITE SORT name asc") == 1 and SEEN.count("SITE SORT modify desc") == 1,
          "SITE SORT sent only when the order changes")
    hits = [l for l in out if l.startswith("H ")]
    check(len(hits) == 60 and hits[0] == "H 318 4 126 12 /Manuals/Atari ST Internals.pdf", "a search: 50, then 10 more")
    check("search 1 total 60 " in o and GOT.get("search_cwd") == "/Manuals", "its total; searched from the folder")
    check(GOT.get("search_words") == "atari internals", "the words sent as typed (%r)" % GOT.get("search_words"))
    check("variant 1 " in o, "the variant's lines")
    f = [l for l in out if l.startswith("fetch ")]
    check(f[0].startswith("fetch 1 ") and f[0].split()[-2:] == ["318", "4"] and "l318v4.pdf" in f[0], "fetched into the cache by id and version")
    check(GOT.get("retr") == 1 and f[1].startswith("fetch 1 "), "fetched again: the copy in the cache, no RETR")
    check("W 50 126" in out and "W 113 126" in out, "PREPARE's 112 lines to the work")
    check(f[2].startswith("fetch -2 "), "a locked document with no password: REPO_PASSWORD")
    s = [l for l in out if l.startswith("store ")]
    check(s[0].startswith("store 1 master 9 1") and GOT.get("stored", b"").startswith(b"%PDF-1.4 a new"), "a new document stored")
    check(s[1].startswith("store -3 - 0 4"), "based on version 3 of 4: REPO_CHANGED, the version now")
    check(s[2].startswith("store -4 - 0 3"), "a new document under a name taken: REPO_THERE")
    check(s[3].startswith("store 1 master 1 4"), "based on the version there: stored")
    check(s[4].startswith("store 1 plain 9 1") and GOT.get("stored", b"").startswith(b"%PDF-1.4 a new"),
          "any file: a zip stored whatever its bytes, kept as it is (plain), whatever the base (-1)")
    e = [l for l in out if l.startswith("edit ")]
    check(e[0].startswith("edit 1 master 318 5") and GOT.get("list", "").startswith("M 1-2\nA1 1-3"),
          "an edit: its page list, the new master")
    check(GOT.get("inserted") and GOT["inserted"][0][0] == "/.aera/edit/0123456789abcdef-1.pdf", "the inserted PDF sent first")
    check("W 9 9" in out, "the edit's 112 lines to the work")
    check(e[1].startswith("edit -3 "), "an edit based on an old version: REPO_CHANGED")
    check(not left, "the session's copies deleted at its close (%s)" % left)

    # the Library window's lists (the AERA Gateway 1.90): titles as typed, Recent, the trash, made later
    SEEN.clear()
    GOT.clear()
    out, _, err = session(exe, port, "\n".join([
        "find /Manuals 3 1 0 50 atari int", "find / 0 0 0 50", "recent 0 50", "trash 0 50",
        "restore 318-3-20261209101500.pdf", "empty", "later\t/Manuals/Atari ST Internals.pdf",
        "later /Manuals/Secret.pdf", "delete /Welcome.pdf 0", "delete /Old 1",
        "find / 0 0 0 50 a\\rDELE /Welcome.pdf"]) + "\n")
    if err.strip():
        print(err)
    o = "\n".join(out)
    check(GOT.get("find", [])[:1] == [("TITLE", "/Manuals", "atari int")] and "SITE SORT pages desc" in SEEN,
          "FIND TITLE from the folder, the words as typed, sorted by pages (%s)" % GOT.get("find"))
    check("E Atari ST Internals.pdf|0|318|4|126|0|20000" in out and "find 1 total 2 ready 1 " in o,
          "its rows and the 226's counts")
    x = [l for l in out if l.startswith("X Atari ST Internals.pdf|")]
    check(x and x[0].split("|")[2:] == ["1", "0"] and x[0].split("|")[1] != "-1", "AERA.added and AERA.state=ready (%s)" % x)
    check("X Manuals/Secret.pdf|" in o and any(l.startswith("X Manuals/Secret.pdf|") and l.endswith("|3|0") for l in out),
          "a path under the folder, and locked")
    check(any(l.startswith("X Letter.docx|-1|0|1") for l in out), "AERA.kind=word")
    check("recent 1 total 4 " in o and GOT["find"][2][0] == "RECENT", "Recent")
    t = [l for l in out if l.startswith("T ")]
    check(len(t) == 2 and t[0].startswith("T 318-3-20261209101500.pdf|318|3|") and t[0].endswith("|120|19000|/Manuals/Atari ST Internals.pdf")
          and t[1].startswith("T old.pdf|0|0|"), "the trash's lines (%s)" % t)
    check("restore 1 318 6 /Manuals/Atari ST Internals 2.pdf " in o and GOT.get("restore") == "318-3-20261209101500.pdf",
          "RESTORE: the id, version and the path it has now")
    check("empty 1 7 " in o, "EMPTY: how many")
    check("later 1 " in o and GOT.get("later") == "/Manuals/Atari ST Internals.pdf" and "later -2 " in o,
          "PREPARE LATER queued; a protected one REPO_PASSWORD")
    check(GOT.get("deleted") == [("DELE", "/Welcome.pdf"), ("RMD", "/Old")], "to the trash: DELE and RMD")
    out, _, _ = session(exe, port, "\n".join([
        "rename\t/Welcome.pdf\t/Hello.pdf", "rename\t/Welcome.pdf\t/Manuals/Welcome.pdf",
        "rename\t/Welcome.pdf\t/Manuals/Secret.pdf", "rename\t/Welcome.pdf\t/A\\rDELE /Welcome.pdf"]) + "\n")
    r = [l for l in out if l.startswith("rename ")]
    check(len(r) == 4 and r[0].startswith("rename 1") and r[1].startswith("rename 1"), "RNFR/RNTO: a rename and a move (%s)" % r)
    check(GOT.get("renamed") == [("/Welcome.pdf", "/Hello.pdf"), ("/Welcome.pdf", "/Manuals/Welcome.pdf")], "the names sent")
    check(r[2].startswith("rename 0") and "already there" in r[2], "a name taken: refused, said so")
    check(r[3].startswith("rename 0") and "line break" in r[3] and len(GOT["renamed"]) == 2, "a line break in the name: refused before sending")
    check("find 0 " in o and "line break" in o and SEEN.count("DELE /Welcome.pdf") == 1 and not any(l.startswith("SITE FIND TITLE 0 50 a\r") or l == "SITE FIND TITLE 0 50 a" for l in SEEN), "a line break in the words: refused (%s)" % [l for l in SEEN if "DELE" in l or "FIND" in l])
    out, _, _ = session(exe, port, "search /Manuals 0 2 atari\n")
    check("S \u2026the \x02Atari\x03 has\u2026" in out and "H 318 4 126 12 /Manuals/Atari ST Internals.pdf" in out,
          "SEARCH's sixth field, the snippet; a seventh ignored")

    # the password: in pieces of 480 at most, the right one opens; nothing of it in the log or the commands
    SEEN.clear()
    GOT.clear()
    long_pw = PASSWORD * 30         # (510 bytes, 680 of Base64: two pieces)
    out, left, _ = session(exe, port, "variant pages=mono|-\nfetch /Manuals/Secret.pdf 1\nfetch /Manuals/Secret.pdf 1\n",
                           {"REPO_LOG": logf, "REPO_PASSWORD": PASSWORD})
    f = [l for l in out if l.startswith("fetch ")]
    check(f[0].startswith("fetch 1 ") and "lt1.pdf" in f[0] and GOT.get("pw_ok"), "a locked document with its password: fetched, a name of its own")
    check(f[1].startswith("fetch -2 "), "its password used by one PREPARE alone")
    check(not left, "the protected copy deleted at the close")
    log = open(logf, "rb").read()
    b64 = base64.b64encode(PASSWORD.encode("utf-8"))
    check(PASSWORD.encode("utf-8") not in log and b64 not in log, "neither the password nor its Base64 in the connection log")
    GOT.clear()
    out, _, _ = session(exe, port, "variant pages=mono\n", {"REPO_PASSWORD": long_pw})
    check("variant 1 " in "\n".join(out) and GOT.get("pieces", 0) >= 2, "a long password in pieces of 480 at most (%s)" % GOT.get("pieces"))

    Lib.old = True
    out, _, _ = session(exe, port, "variant pages=mono\n", {"REPO_PASSWORD": PASSWORD})
    check("variant -5 " in "\n".join(out), "a Gateway that takes no password: REPO_OLD")
    Lib.old = False

    # a line break in a path or in the words: refused before anything is sent (it would end the command
    # early and start another)
    SEEN.clear()
    out, _, _ = session(exe, port, "fetch\t/Manuals/A\\rDELE /Welcome.pdf\t0\n"
                        "search /Manuals 0 50 atari\\nDELE\nstore\t%s\t/X\\r.pdf\t0\n" % new)
    o = "\n".join(out)
    check("fetch 0 " in o and "search 0 " in o and "store 0 " in o and "line break" in o,
          "a CR or LF in a path or the words: refused (%s)" % [l for l in out if l[:5] in ("fetch", "searc", "store")])
    check(not any("DELE" in l or "PREPARE" in l or "SEARCH" in l or "STOR" in l for l in SEEN),
          "... nothing of it sent (%s)" % [l for l in SEEN if l[:4] not in ("USER", "PASS", "FEAT", "OPTS", "PWD", "SYST", "QUIT")])

    # the cache's limit: the oldest copy goes
    GOT.clear()
    out, left, _ = session(exe, port, "cachemax 22000\nfetch /Welcome.pdf 0\nfetch\t/Manuals/Atari ST Internals.pdf\t0\n"
                           "fetch /Welcome.pdf 0\n")
    check(sum(1 for l in out if l.startswith("fetch 1 ")) == 3 and GOT.get("retr") == 3,
          "the cache's limit: the oldest copy gone for the next, fetched again (RETR %s)" % GOT.get("retr"))
    srv.shutdown()
    print("repo: %s" % ("FAILED" if fails else "all passed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
