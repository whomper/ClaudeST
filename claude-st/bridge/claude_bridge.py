#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""ClaudeST bridge.

Runs on any modern computer and connects an Atari ST/STE/TT/Falcon running
CLAUDEST.PRG to Claude. The Atari can't do modern TLS, so the bridge does
the HTTPS work and talks a small line protocol (see ClaudeST's PROTOCOL.md)
to the Atari over TCP: ClaudeST through STinG, or an emulator through
FAKESTNG. (The serial cable went with ClaudeST 2.3, decided 9 Nov 2026.)

Examples:
  CLAUDE_SESSION_KEY=sk-ant-sid01-... ./claude_bridge.py --tcp 0.0.0.0:2323 --allow 192.168.1.60
  ANTHROPIC_API_KEY=... ./claude_bridge.py --backend api --tcp 0.0.0.0:2323
  ./claude_bridge.py --backend demo --tcp 127.0.0.1:2323
"""
import argparse
import hashlib
import ipaddress
import json
import logging
import os
import socket
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from atari_text import Formatter, format_text, from_atari, to_atari  # noqa: E402
import backends  # noqa: E402

log = logging.getLogger("claude-st")

CHUNK = 160              # max text bytes per P line
ATTACH_MAX = 500 << 20    # the biggest file claude.ai takes
MAX_ID = 39              # ClaudeST keeps item ids up to this many characters
MOVED_CHAT = ("claude.ai has moved this chat to its new chat system, and ClaudeST "
              "could not open its new part. It shows what it can, but can't add to it: "
              "to keep going, start a new chat, or continue this one on claude.ai.")
HISTORY_MESSAGES = 14    # how much of a long chat to send to the Atari (a third
                         # of 40, decided 26 Nov 2026: no one scrolls back further;
                         # halved and back again with 1.71's follow, decided 3 Dec 2026)


# ---------------------------------------------------------------------------
# links
# ---------------------------------------------------------------------------

class Link:
    """_read() returns some bytes, b"" when nothing came for a while (the
    bridge then gets its idle() call), or None when the link is gone."""

    def __init__(self):
        self.buf = b""
        self.idle = None

    def _read(self) -> bytes:
        raise NotImplementedError

    def write(self, data: bytes):
        raise NotImplementedError

    def pending(self) -> bool:
        """Whether the Atari has sent something not read yet (or, over TCP,
        connected again), without waiting or reading it"""
        return b"\n" in self.buf

    def readline(self) -> bytes:
        while b"\n" not in self.buf:
            chunk = self._read()
            if chunk is None:
                raise EOFError
            if not chunk and self.idle:
                self.idle()
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return line.rstrip(b"\r")


class TcpLink(Link):
    """Serves one Atari at a time over TCP: ClaudeST through STinG, or an
    emulator through FAKESTNG. Only addresses in `allow`
    may connect; with no `allow`, only private (home network) addresses
    may, so a port forward can't expose the account. A new connection from the Atari replaces the
    old one, so a rebooted Atari never waits on a stale socket."""

    def __init__(self, hostport, allow=None):
        super().__init__()
        host, _, port = hostport.rpartition(":")
        self.allow = set(allow or [])
        self.srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind((host or "0.0.0.0", int(port)))
        self.srv.listen(2)
        self.conn = None
        log.info("listening on %s:%d%s", *self.srv.getsockname(),
                 " for " + ", ".join(sorted(self.allow)) if self.allow else "")

    def _accept(self):
        conn, addr = self.srv.accept()
        if self.allow and addr[0] not in self.allow:
            log.warning("refused connection from %s (not in --allow)", addr[0])
            conn.close()
            return
        if not self.allow and not ipaddress.ip_address(addr[0]).is_private:
            log.warning("refused connection from %s (not a private address)", addr[0])
            conn.close()
            return
        conn.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
        if self.conn is not None:
            log.info("new connection from the Atari replaces the old one")
            self.conn.close()
        self.conn = conn
        self.buf = b""
        log.info("Atari connected from %s", addr[0])

    def _read(self):
        import select
        while True:
            socks = [self.srv] + ([self.conn] if self.conn else [])
            ready, _, _ = select.select(socks, [], [], 5)
            if not ready:
                return b""
            if self.srv in ready:
                self._accept()
                continue
            if self.conn and self.conn in ready:
                try:
                    data = self.conn.recv(4096)
                except OSError:
                    data = b""
                if data:
                    return data
                log.info("Atari disconnected")
                self.conn.close()
                self.conn = None
                self.buf = b""

    def pending(self):
        """Takes in what the Atari has sent, without waiting; a new
        connection, or the Atari gone, counts as something"""
        import select
        socks = [self.srv] + ([self.conn] if self.conn else [])
        try:
            ready, _, _ = select.select(socks, [], [], 0)
        except (OSError, ValueError):
            return True
        if self.srv in ready:
            return True
        if self.conn and self.conn in ready:
            try:
                data = self.conn.recv(4096)
            except OSError:
                data = b""
            if not data:
                return True         # gone: readline() finds it so too
            self.buf += data
        return super().pending()

    def write(self, data):
        if self.conn is None:
            return  # nobody to talk to; the Atari will say HELLO on reconnect
        try:
            self.conn.sendall(data)
        except OSError:
            self.conn.close()
            self.conn = None


# ---------------------------------------------------------------------------
# protocol
# ---------------------------------------------------------------------------

def version_at_least(version, want):
    """'1.41' -> whether it is WANT, (1, 41), or later"""
    try:
        return tuple(int(p) for p in version.split(".")[:2]) >= want
    except ValueError:
        return False


class Session:
    def __init__(self, link, backend):
        self.link = link
        self.be = backend
        self.chat_id = None
        self.project_id = None
        self.new_choice = None      # the model and effort for new chats (CHOOSE)
        self.chat_kind = "CHAT"     # or "CODE": chat_id is a Claude Code session
        self.readonly = False       # the open chat was moved to claude.ai's new system
        self._usage_at = -1e9          # when the session usage was last sent
        self._status = None            # the status line the Atari shows (S)
        self.greeted = False           # HELLO came: the Atari is listening
        self._heard_at = 0.0           # when the Atari last sent a line
        self._usage_last = False       # what it was, to log changes only
        self.list_kind = "CHATS"
        self.query = ""
        self.long_ids = {}   # short stand-in -> real id, for ids the Atari can't hold
        self.flags_sent = {}    # list item id -> the flags the Atari shows
        self._active_at = 0.0   # when the Code sessions' activity was last checked
        self.styles = False     # the Atari shows code in colour (ClaudeST 1.41 on)
        self.files_ok = False   # it saves a chat's files (ClaudeST 2.25 on): f lines
        self.files = []         # attachments for the next message
        self._file = None       # the one coming in: [name, size, bytearray]
        link.idle = self.idle

    # -- output --------------------------------------------------------

    def out(self, cmd, *fields):
        if cmd == "S":
            self._status = fields[0] if fields else ""
        parts = [cmd.encode()] + [to_atari(str(f)) for f in fields]
        log.debug("-> %r", parts)
        self.link.write(b"\t".join(parts) + b"\n")

    def text(self, s):
        data = to_atari(s)
        for i in range(0, len(data), CHUNK):
            self.link.write(b"P\t" + data[i:i + CHUNK] + b"\n")

    def ops(self, ops):
        for op in ops:
            if op[0] == "P":
                if op[1]:
                    self.text(op[1])
            elif op[0] == "B":
                self.out("B")
            elif op[0] == "H":
                self.out("H", op[1])
            elif op[0] == "g":
                self.out("g", op[1])
            elif op[0] == "f":      # a file of the chat: saveable from ClaudeST 2.25 on
                if self.files_ok:
                    self.out("f", op[1], op[2])
                else:
                    self.out("g", op[2])
            elif op[0] == "c":
                self.out("c", op[1])

    def message(self, role, body):
        self.out("M", role)
        self.ops(format_text(body, self.styles))
        self.out("Z")

    def send_list(self, kind, title, items, back=False):
        """items: (id, label), (id, label, pinned), (id, label, pinned,
        when) or (id, label, pinned, when, unread); pinned ones go first. Items with a time are grouped under
        date headings (X lines): Pinned, Today, Yesterday, the day of the
        week for the rest of the week, then the date."""
        self.list_kind = kind
        self.flags_sent = {}
        self._active_at = time.time()
        items = sorted(items, key=lambda it: not (len(it) > 2 and it[2]))
        dated = any(len(it) > 3 and it[3] for it in items)
        self.out("L", kind, title)
        if back:
            self.out("I", "..", "< All projects")
        rows, last = 0, None
        for it in items:
            pinned = len(it) > 2 and it[2]
            if dated:
                head = "Pinned" if pinned else backends.date_heading(it[3] if len(it) > 3 else None)
                if head and head != last:
                    if rows >= 298:
                        break
                    self.out("X", head)
                    rows += 1
                last = head or last
            if rows >= 299:                  # the Atari holds 300 rows
                break
            rows += 1
            iid = self.short_id(it[0])
            flags = self.item_flags(it)
            self.flags_sent[it[0]] = flags
            if flags:
                self.out("I", iid, it[1] or "Untitled", flags)
            else:
                self.out("I", iid, it[1] or "Untitled")
        self.out("E")

    @staticmethod
    def item_flags(it):
        """P pinned, U unread (updated since last read); for Code sessions
        W Claude is working, A it waits for you (as claude.ai's dots)"""
        return (("P" if len(it) > 2 and it[2] else "") + ("U" if len(it) > 4 and it[4] else "") +
                (it[5] if len(it) > 5 and it[5] else ""))

    ACTIVE_EVERY = 20       # seconds between checks while a Code session works

    IDLE_CHECK_EVERY = 300  # seconds between usage checks while nothing happens
    IDLE_TIMEOUT = 10       # seconds claude.ai has to answer one: the Atari's PING waits
    IDLE_LISTENING = 600    # seconds of silence from the Atari before those checks stop

    def idle(self):
        """Nothing from the Atari for a while: every IDLE_CHECK_EVERY, the
        session usage and whether claude.ai answers (check_claude); while
        the Code list shows a session at work, ask claude.ai how the
        sessions are doing and send a d line for each one whose dot
        changed (the list stays as it is)."""
        now = time.time()
        # not for an Atari that has gone quiet (switched off without BYE):
        # one that is open pings every 30 seconds
        if self.greeted and now - self._usage_at >= self.IDLE_CHECK_EVERY and \
                now - self._heard_at < self.IDLE_LISTENING:
            self.check_claude()
        if self.list_kind != "CODE" or not any("W" in f for f in self.flags_sent.values()):
            return
        now = time.time()
        if now - self._active_at < self.ACTIVE_EVERY:
            return
        self._active_at = now
        try:
            sessions = self.be.list_code_sessions()
        except Exception as e:
            log.info("Code sessions: could not check them: %s", e)
            return
        for it in sessions:
            flags = self.item_flags(it)
            if it[0] in self.flags_sent and self.flags_sent[it[0]] != flags:
                self.flags_sent[it[0]] = flags
                self.out("d", self.short_id(it[0]), flags)

    def check_claude(self):
        """With the window left open: the usage ring brought up to date, and
        the status line saying whether claude.ai still answers (and the
        session key still works). S goes only when it changed."""
        self._usage_at = time.time()
        try:
            got = self.be.session_usage(timeout=self.IDLE_TIMEOUT)
        except Exception as e:
            signed_out = getattr(self.be, "real", True) is None or "refused the session" in str(e)
            text = "Not signed in to claude.ai" if signed_out else "claude.ai silent"
            log.info("idle check: %s (%s)", text, e)
            if text != self._status:
                self.out("S", text)
            return
        if self._status != self.online_text():
            self.out("S", self.online_text())
        self.usage_out(got)

    def short_id(self, real):
        """Ids longer than the Atari keeps (artifact file paths, say) are
        sent as a short, stable stand-in and translated back in handle()."""
        real = str(real)
        if len(real) <= MAX_ID:
            return real
        short = "~" + hashlib.sha1(real.encode()).hexdigest()[:20]
        self.long_ids[short] = real
        return short

    def refresh_list(self):
        """Re-send whatever the sidebar is showing, after it changed."""
        if self.list_kind == "PROJECTS":
            self.send_list("PROJECTS", "Projects", self.be.list_projects())
        elif self.list_kind == "PROJECT" and self.project_id:
            name, chats = self.be.project_chats(self.project_id)
            self.send_list("PROJECT", name, chats, back=True)
        elif self.list_kind == "SEARCH":
            self.send_list("SEARCH", "Search: " + self.query, self.be.search(self.query))
        elif self.list_kind == "ARTIFACTS":
            pass
        elif self.list_kind == "CODE":
            self.send_list("CODE", "Code", self.be.list_code_sessions())
        else:
            self.send_list("CHATS", "Recents", self.be.list_chats())

    def online(self):
        """The command is done: clear its notice (an empty N), and S, the
        status line, which shows only the connection to claude.ai; then the
        session usage, if it's due."""
        self.out("N", "")
        self.out("S", self.online_text())
        self.send_usage()

    def online_text(self):
        """The status line once connected: just "Online" with claude.ai; the
        backend's name only when it's something else (the API, the demo)."""
        who = self.be.whoami()
        return "Online" if who == "claude.ai" else "Online: " + who

    USAGE_EVERY = 120       # seconds between usage checks while browsing

    def send_usage(self, force=False):
        """u <percent> <time to reset>: the session usage ring on the Atari;
        a bare u hides it. Asked for after each reply, otherwise at most
        every USAGE_EVERY seconds, so as not to add to claude.ai's load."""
        now = time.time()
        if not force and now - self._usage_at < self.USAGE_EVERY:
            return
        self._usage_at = now
        try:
            got = self.be.session_usage()
        except Exception as e:
            log.info("session usage: could not read it: %s", e)
            return
        self.usage_out(got)

    def usage_out(self, got):
        if got != self._usage_last:
            log.info("session usage: %s", "none" if got is None else "%s %.0f%%, resets %s" % (
                got[2] if len(got) > 2 else "Session", got[0], got[1] or "-"))
            self._usage_last = got
        if got is None:
            self.out("u")
        else:
            pct, resets = got[:2]
            # the label last: an older ClaudeST reads only the first two
            self.out("u", str(int(round(max(0.0, min(100.0, pct))))),
                     backends.short_span(resets) if resets else "",
                     *(got[2:3] if len(got) > 2 and got[2] != "Session" else ()))

    # a chat or session shorter than this (characters) comes in without a
    # progress bar: it is in before a bar would show
    LOAD_MIN = 4000

    def loading(self, done, total, caption):
        """l <done> <total> <caption>: how far a chat or session being
        opened has come, for the Atari's progress bar (ClaudeST 2.28 on;
        an older one passes the line by). Decided 16 Dec 2026"""
        self.out("l", done, total, caption)

    def notice(self, s):
        """N: a passing notice ("Loading...", "Model: Opus 5.5"). The Atari
        shows it in the title bar, or in the list while one loads."""
        self.out("N", s)

    # -- commands ------------------------------------------------------

    def send_models(self):
        """The model menu: O, then V <id> <label> per model, U <id> <label>
        per effort level of the current model, then K <model> <effort>."""
        self.out("O")
        for mid, label in self.be.models():
            self.out("V", mid, label)
        for eid, label in backends.efforts_for(self.be.model):
            self.out("U", eid, label)
        self.out("K", self.be.model, self.be.effort or "")

    def cmd_hello(self, proto="", version="", *_):
        self.out("p")           # this bridge answers PING (ClaudeST 1.42 on)
        self.greeted = True
        self.files, self._file = [], None   # the Atari starts afresh
        self.styles = version_at_least(version, (1, 41))
        self.files_ok = version_at_least(version, (2, 25))
        self.notice("Loading chats...")
        self.send_list("CHATS", "Recents", self.be.list_chats())
        self.out("C", self.chat_id or "")
        if self.new_choice is None:
            self.new_choice = (self.be.model, self.be.effort)
        self.send_models()
        self.online()

    def cmd_list(self, kind="CHATS", *_):
        self.notice("Loading...")
        if kind == "PROJECTS":
            self.project_id = None
            self.send_list("PROJECTS", "Projects", self.be.list_projects())
        elif kind == "ARTIFACTS":
            self.notice("Looking for artifacts...")
            arts = self.be.list_artifacts(
                progress=lambda i, n: self.notice("Scanning chat %d/%d" % (i, n)))
            self.send_list("ARTIFACTS", "Artifacts", arts)
            if not arts:
                n = getattr(self.be, "last_scan", None)
                self.message("I", "No artifacts found%s." % (
                    " in your %d most recent chats" % n if n else ""))
        elif kind == "CODE":
            self.notice("Loading sessions...")
            sessions = self.be.list_code_sessions()
            self.send_list("CODE", "Code", sessions)
            if not sessions:
                self.message("I", "No Claude Code sessions found.")
        else:
            self.project_id = None
            self.send_list("CHATS", "Recents", self.be.list_chats())
        self.online()

    def cmd_open(self, kind, oid, *_):
        if kind == "PROJECT":
            self.notice("Loading project...")
            name, chats = self.be.project_chats(oid)
            self.project_id = oid
            self.send_list("PROJECT", name, chats, back=True)
            self.online()
            return
        if kind == "ARTIFACT":
            self.notice("Loading artifact...")
            title, body = self.be.get_artifact(oid)
            self.out("T", title)
            self.out("R")
            self.message("K", body)
            self.online()
            return
        if kind == "CODE":
            self.notice("Loading session...")
            if hasattr(self.be, "code_progress"):     # a long one: say how far, which keeps the Atari waiting
                self.be.code_progress = lambda n: self.notice("Loading session... %s steps read" % format(n, ","))
                self.be.code_found = lambda n, want: self.loading(n, want, "Reading from claude.ai")
                # anything the Atari does meanwhile (another chat, New chat,
                # Reconnect, Quit) ends the read at once, its place kept
                self.be.code_stop = self.atari_wants
            try:
                title, msgs = self.be.get_code_session(oid)
            finally:
                if hasattr(self.be, "code_progress"):
                    self.be.code_progress = self.be.code_stop = self.be.code_found = None
            if getattr(self.be, "code_stopped", False):
                self.online()           # the Atari's next line is served now
                return
            self.chat_id, self.chat_kind = oid, "CODE"
            choice = getattr(self.be, "chat_choice", None)    # the session's model
            if choice and choice[0]:
                self.be.use_chat_model(*choice)
            elif self.new_choice:
                self.be.choose(*self.new_choice)
            self.send_models()
            self.out("T", title)
            self.out("C", oid)
            self.out("R")
            if len(msgs) > HISTORY_MESSAGES:
                self.message("I", "%d earlier messages are not shown." % (len(msgs) - HISTORY_MESSAGES))
                msgs = msgs[-HISTORY_MESSAGES:]
            if not self.history(msgs):
                self.online()           # another asked for: the Atari's line is served now
                return
            if getattr(self.be, "code_partial", False):
                self.message("I", "This session is too long to read to its end at once: "
                             "later messages are not shown yet. Open it again to read on "
                             "from here, or open it on claude.ai.")
            elif "W" in self.flags_sent.get(oid, "") and hasattr(self.be, "follow_code"):
                # still at work: what it does next comes in as it happens
                self.out("Y", "1")
                self.notice("Claude Code is working...")
                self.out("M", "A")
                self.follow(lambda on_delta: self.be.follow_code(oid, on_delta))
            self.online()
            return
        self.notice("Loading chat...")
        title, msgs = self.be.get_chat(oid)
        self.be.mark_read(oid)
        self.chat_id, self.chat_kind = oid, "CHAT"
        self.readonly = bool(getattr(self.be, "chat_readonly", False))
        # each chat keeps its own model; chats without one get the choice
        # for new chats
        choice = getattr(self.be, "chat_choice", None)
        if choice and choice[0]:
            self.be.use_chat_model(*choice)
        elif self.new_choice:
            self.be.choose(*self.new_choice)
        self.send_models()
        self.out("T", title)
        self.out("C", oid)
        self.out("R")
        if len(msgs) > HISTORY_MESSAGES:
            self.message("I", "%d earlier messages are not shown." % (len(msgs) - HISTORY_MESSAGES))
            msgs = msgs[-HISTORY_MESSAGES:]
        if not self.history(msgs):
            self.online()
            return
        if self.readonly:
            self.message("I", MOVED_CHAT)
        self.online()

    def cmd_new(self, quiet="", *_):
        """Start a new chat. QUIET: the Atari switched to another area and
        sets its own title; the next message still starts a new chat."""
        self.chat_id = None
        self.chat_kind = "CHAT"
        self.readonly = False
        self.out("C", "")
        if self.new_choice and self.new_choice != (self.be.model, self.be.effort):
            self.be.choose(*self.new_choice)
            self.send_models()
        if quiet != "QUIET":
            self.out("T", "New chat")

    # -- attachments: ATTACH <name> <size>, ADATA <hex>..., AEND ---------

    def cmd_attach(self, name="", size="0", *_):
        self._file = [name or "FILE", int(size) if size.isdigit() else 0, bytearray()]
        self._file_name = self._file[0]

    def cmd_adata(self, hexdata="", *_):
        if self._file is not None:
            self._file[2] += bytes.fromhex(hexdata)
            if len(self._file[2]) > ATTACH_MAX:
                self._file = None
                self.out("a", self._file_name)
                self.out("A", "That file is bigger than claude.ai takes (500 MB).")

    def cmd_aend(self, *_):
        if self._file is None:
            return
        name, size, data = self._file
        self._file = None
        f = backends.Attachment(name, data)
        if len(data) != size:
            self.out("a", name)
            self.out("A", "%s didn't arrive whole, so it wasn't attached." % name)
            return
        self.files.append(f)
        log.info("attached %s (%d bytes, %s)", name, len(data), f.mime)
        self.notice("Attached " + name)

    def cmd_detach(self, name="", *_):
        """Backspace on the Atari's empty reply line: the last file of that
        name goes. a takes it off the Atari's list (sent even if it was
        already gone here, so the two agree again)."""
        for i in range(len(self.files) - 1, -1, -1):
            if self.files[i].name == name:
                del self.files[i]
                break
        self.out("a", name)
        self.notice("Removed " + name)

    def cmd_unattach(self, *_):
        self.files = []
        self._file = None

    def cmd_send(self, text="", *_):
        text = text.strip()
        files, self.files = self.files, []
        if not text and not files:
            return
        new = self.chat_id is None
        if self.chat_kind == "CHAT" and not new and self.readonly:
            self.message("I", MOVED_CHAT)       # nothing is sent to claude.ai
            return
        if new:
            self.out("R")
        self.message("U", text + ("\n\n" if text else "") + "".join(
            backends.GREY + "Attached " + f.name + "\n" for f in files))
        self.out("Y", "1")
        self.notice("Claude is thinking...")
        self.out("M", "A")
        fmt = Formatter(self.styles)
        if self.chat_kind == "CODE":
            self.notice("Claude Code is working...")
            title = self.follow(lambda on_delta: self.be.send_code(
                self.chat_id, text, on_delta, **({"files": files} if files else {})), fmt)
            if title:
                self.out("T", title)
            self._usage_at = -1e9       # a reply uses some of the session
            self.online()
            return
        try:
            chat_id, title = self.be.send(self.chat_id, self.project_id, text,
                                          lambda d: self.ops(fmt.feed(d)),
                                          **({"files": files} if files else {}))
        finally:
            self.ops(fmt.finish())
            self.out("Z")
            self.out("Y", "0")
        self.chat_id = chat_id
        self.be.mark_read(chat_id)          # its reply was read as it came in
        if new:
            self.be.remember_effort(chat_id, self.be.effort)
        if title:
            self.out("T", title)
        self.out("C", chat_id)
        if new and self.list_kind == "CHATS":
            self.send_list("CHATS", "Recents", self.be.list_chats())
        elif new and self.list_kind == "PROJECT" and self.project_id:
            name, chats = self.be.project_chats(self.project_id)
            self.send_list("PROJECT", name, chats, back=True)
        self._usage_at = -1e9           # a reply uses some of the session
        self.online()

    def history(self, msgs):
        """a chat's or session's messages to the Atari; False, the rest
        left unsent, once it asks for something else (another chat clicked
        while this one came in, 2 Dec 2026: a slow link held the bridge in
        this loop until all of it had gone, the Atari drawing it under the
        new chat's title)"""
        total = sum(len(body) for _, body in msgs)
        bar, sent, told = total >= self.LOAD_MIN, 0, 0
        if bar:
            self.loading(0, total, "Coming over the network")
        for role, body in msgs:
            if self.atari_wants():
                return False
            self.message(role, body)
            sent += len(body)
            # each 2 per cent or more a line: a long chat's bar moves
            # without a line for every message of a short one
            if bar and sent < total and (sent - told) * 50 >= total:
                self.loading(sent, total, "Coming over the network")
                told = sent
        return True

    def follow(self, run, fmt=None):
        """RUN(on_delta), a Code session's reply followed as it comes; the
        Atari busy (Y 1) until it ends, or until it asks for anything else
        (another session, a message, New chat, Quit): then the reply is
        left to run on claude.ai and the Atari's line is served at once (2
        Dec 2026: a reply working for minutes had held everything up)"""
        fmt = fmt or Formatter(self.styles)
        if hasattr(self.be, "code_stop"):
            self.be.code_stop = self.atari_wants
        try:
            return run(lambda d: self.ops(fmt.feed(d)))
        finally:
            if hasattr(self.be, "code_stop"):
                # a reply left running is no read cut short: the next OPEN reads in full
                self.be.code_stop, self.be.code_stopped = None, False
            self.ops(fmt.finish())
            self.out("Z")
            self.out("Y", "0")

    def cmd_account(self, *_):
        """The Account page: plan, usage and when it resets, account details."""
        self.notice("Loading account...")
        report = self.be.account_report()
        self.out("T", "Account")
        self.out("R")
        self.message("X", report)     # a page: no "Info" label above it
        self._usage_at = -1e9
        self.online()

    def cmd_choose(self, model="", effort="", *_):
        model, effort = self.be.choose(model, effort)
        log.info("model %s, effort %s", model, effort or "-")
        if self.chat_kind == "CODE" and self.chat_id:
            # a Claude Code session: switch its model, if claude.ai lets us
            try:
                self.be.set_code_model(self.chat_id, model, effort)
            except Exception as e:
                log.info("session model: %s", e)
                self.message("I", "claude.ai didn't accept a model change for this "
                                  "session (%s)." % e)
        else:
            self.new_choice = (model, effort)     # also for the next new chats
            if self.chat_id:
                self.be.set_chat_model(self.chat_id, model, effort)
        self.send_models()
        label = dict(self.be.models()).get(model, model)
        log.info("model for chat %s: %s", self.chat_id or "(new)", label)

    def cmd_find(self, query="", *_):
        self.query = query
        self.notice("Searching...")
        self.send_list("SEARCH", "Search: " + query, self.be.search(query))
        self.online()

    # -- right-click menu actions --------------------------------------

    def _done(self, msg):
        self.refresh_list()
        self.online()
        self.notice(msg)        # "Renamed" etc., shown for a few seconds

    def cmd_rename(self, kind, item_id, name="", *_):
        name = name.strip()
        if not name:
            return
        self.notice("Renaming...")
        if kind == "CODE":
            self.be.rename_code(item_id, name)
        else:
            self.be.rename(kind, item_id, name)
        if kind in ("CHAT", "CODE") and item_id == self.chat_id:
            self.out("T", name)
        self._done("Renamed")

    def cmd_pin(self, kind, item_id, want="", *_):
        """want: "1" pin, "0" unpin, empty: toggle."""
        pinned = (want == "0") if want in ("0", "1") else self._is_pinned(kind, item_id)
        self.notice("Unpinning..." if pinned else "Pinning...")
        self.be.set_pinned(kind, item_id, not pinned)
        self._done("Unpinned" if pinned else "Pinned")

    def _is_pinned(self, kind, item_id):
        items = self.be.list_projects() if kind == "PROJECT" else self.be.list_chats(limit=500)
        return any(it[0] == item_id and len(it) > 2 and it[2] for it in items)

    def cmd_delete(self, kind, item_id, *_):
        self.notice("Deleting...")
        self.be.delete(kind, item_id)
        if kind == "CHAT" and item_id == self.chat_id:
            self.chat_id = None
            self.out("R")
            self.out("C", "")
            self.out("T", "New chat")
        if kind == "PROJECT" and item_id == self.project_id:
            self.project_id = None
            self.list_kind = "PROJECTS"
        self._done("Deleted")

    def cmd_archive(self, kind, item_id, *_):
        self.notice("Archiving...")
        if kind == "CODE":
            self.be.archive_code(item_id)
            if item_id == self.chat_id:
                self.cmd_new()
                self.out("R")
        else:
            self.be.archive_project(item_id)
        self._done("Archived")

    def cmd_pickproj(self, chat_id, *_):
        """The Atari wants to choose a project for "Move to project"."""
        self.notice("Loading projects...")
        projects = self.be.list_projects()
        self.out("Q")
        for it in projects[:20]:
            self.out("J", it[0], it[1] or "Untitled project")
        self.online()           # clear "Loading projects..." before the menu opens
        self.out("W")

    def cmd_newproj(self, chat_id, name="", *_):
        """"New project..." in the Move menu: create it, move the chat in."""
        name = name.strip()
        if not name:
            return
        self.notice("Creating project...")
        project_id = self.be.create_project(name)
        self.be.move_chat(chat_id, project_id)
        self._done("Moved to " + name)

    def cmd_move(self, chat_id, project_id, *_):
        self.notice("Moving...")
        self.be.move_chat(chat_id, project_id)
        self._done("Moved to project")

    # -- saving an artifact on the Atari --------------------------------

    def cmd_save(self, kind, item_id, *_):
        """The Atari wants to save an artifact, or a file of the open chat
        (FILE): suggest a file name; it answers with FETCH once the user has
        picked where to save it."""
        self.out("F", self.be.chat_file_name(item_id) if kind == "FILE" else self.be.artifact_name(item_id))

    def cmd_fetch(self, kind, item_id, *_):
        """Send the artifact as hex-encoded D lines (the first with the
        size), then G <size>. Text is converted to the Atari character
        set with CR/LF line ends."""
        if kind == "FILE":
            self.notice("Fetching from claude.ai...")
            name, text = self.be.chat_file(item_id)
        else:
            name, text = self.be.artifact_file(item_id)
        if isinstance(text, bytes):     # a binary file (.docx, .pdf...) as is
            data = text
        else:
            data = b"\r\n".join(to_atari(line) for line in text.split("\n"))
        self.notice("Sending %s..." % name)
        for i in range(0, len(data), 90):
            # the first piece also says the whole size, so ClaudeST 1.49 can
            # gather the file in memory and write it in one go; older ones
            # ignore the extra field
            size = b"\t%d" % len(data) if i == 0 else b""
            self.link.write(b"D\t" + data[i:i + 90].hex().upper().encode() + size + b"\n")
        self.out("G", len(data))
        if kind != "FILE":
            self.be.forget_artifact_data(item_id)
        self.online()

    def atari_wants(self):
        """While a long read runs: whether the Atari has asked for something
        else (or connected again). Its PINGs, sent after 30 quiet seconds,
        are answered here and don't count."""
        while self.link.pending():
            line, sep, rest = self.link.buf.partition(b"\n")
            if not sep or line.rstrip(b"\r").split(b"\t")[0].upper() != b"PING":
                return True
            self.link.buf = rest
            self._heard_at = time.time()
            self.cmd_ping()
        return False

    def cmd_ping(self, *_):
        """The Atari heard nothing for a while: say we're here."""
        self.out("p")

    def cmd_bye(self, slowest="", *_):
        # ClaudeST 1.65 on: its four longest stretches between event calls
        log.info("Atari closed ClaudeST%s", " (its slowest: %s)" % slowest if slowest else "")
        self.greeted = False    # no more checks for it

    def handle(self, raw: bytes):
        self._heard_at = time.time()
        fields = from_atari(raw).split("\t")
        cmd, args = fields[0].upper(), [self.long_ids.get(f, f) for f in fields[1:]]
        fn = getattr(self, "cmd_" + cmd.lower(), None)
        log.debug("<- %r", fields)
        if fn is None:
            return
        try:
            fn(*args)
        except EOFError:
            raise
        except Exception as e:  # report on the Atari, keep serving
            log.error("%s failed: %s", cmd, e)
            log.debug(traceback.format_exc())
            self.out("Y", "0")
            self.message("E", str(e) or e.__class__.__name__)
            self.out("N", "")
            # the status line says whether claude.ai can be reached at all
            if getattr(self.be, "real", True) is None:
                self.out("S", "Not signed in to claude.ai")
            else:
                self.out("S", self.online_text())

    def run(self):
        while True:
            try:
                line = self.link.readline()
            except EOFError:
                return
            if line:
                self.handle(line)


def make_backend(args):
    if args.backend == "demo":
        return backends.DemoBackend()
    if args.backend == "api":
        return backends.ApiBackend(args.store, model=args.model)
    key = os.environ.get("CLAUDE_SESSION_KEY")
    if not key:
        # keep running so the Atari can show what's wrong
        log.error("CLAUDE_SESSION_KEY is not set")

        def no_key():
            raise RuntimeError("No claude.ai session key is set on the Gateway. "
                               "Set it there with: sudo aera-gateway set-key")
        return backends.LazyBackend(no_key, "claude.ai (no key)")
    return backends.LazyBackend(lambda: backends.ClaudeAiBackend(
        key, org_id=args.org, artifact_scan=args.artifact_scan, state_dir=args.store),
                                "claude.ai")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--backend", choices=["claudeai", "api", "demo"], default="claudeai")
    ap.add_argument("--tcp", metavar="HOST:PORT", help="listen for the Atari on a TCP port (STinG)")
    ap.add_argument("--allow", action="append", metavar="IP",
                    help="with --tcp: only accept this Atari address (repeatable; without it, any private address)")
    ap.add_argument("--org", help="claude.ai organization uuid (default: first chat org)")
    ap.add_argument("--model", default="claude-opus-5-5", help="model for --backend api")
    ap.add_argument("--store", default="~/.claude-st", help="history dir for --backend api")
    ap.add_argument("--probe", nargs="?", const="", metavar="WORD",
                    help="claude.ai: list what kinds of blocks your recent chats hold "
                         "(no content), to diagnose a missing artifact, then exit. With "
                         "WORD, also detail the chats with WORD in their title")
    ap.add_argument("--probe-chat", metavar="CHAT_ID",
                    help="claude.ai: show the fields claude.ai keeps for one chat (not its "
                         "messages), then exit")
    ap.add_argument("--probe-code", action="store_true",
                    help="claude.ai: check that your Claude Code sessions can be listed "
                         "(titles and counts only), then exit")
    ap.add_argument("--artifact-scan", type=int, default=40, metavar="N",
                    help="claude.ai: how many recent chats to search for artifacts")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    if args.probe_chat:
        backend = make_backend(args)
        conv = backend._conversation(args.probe_chat)
        for k in sorted(conv):
            v = conv[k]
            if k == "chat_messages":
                print("chat_messages: %d messages" % len(v or []))
            elif isinstance(v, (dict, list)):
                print("%s: %s" % (k, json.dumps(v)[:300]))
            else:
                print("%s: %r" % (k, v if not isinstance(v, str) else v[:120]))
        sid = backend._moved_session(conv)
        if conv.get("workspace_upgraded"):
            print("moved chat; its session: %s" % (sid or "not found in the chat list"))
        if sid:
            from collections import Counter
            info = backend._code("get", "/sessions/%s" % sid)
            print("session %s (via %s): fields %s" % (sid, backend._code_base, sorted(info)))
            events = backend._code_events(sid, cap=400)
            print("session: %d events, kinds %s" % (len(events), dict(Counter(
                backends._event_payload(e)[0] for e in events))))
            print("session messages: %s" % "".join(
                r for r, _ in backends.code_messages(events)))
        return
    if args.probe_code:
        backend = make_backend(args)
        sessions = backend.list_code_sessions()
        print("%d Claude Code sessions (via %s)" % (len(sessions), getattr(backend, "_code_base", "?")))
        for sid, title in sessions[:10]:
            print("  %s  %s" % (sid, title))
        if sessions:
            sid = sessions[0][0]
            events = backend._code_events(sid, cap=400)
            from collections import Counter
            print("newest session: %d events, kinds %s" % (len(events), dict(Counter(
                backends._event_payload(e)[0] for e in events))))
            print("first event keys: %s" % sorted(events[0]) if events else "no events")
            info = backend._code("get", "/sessions/%s" % sid)
            print("newest session: model %r, effort found %r" % (
                backend._session_model(info), backends.find_effort(info) or backends.find_effort(
                    [backends._event_payload(e)[1] for e in events
                     if backends._event_payload(e)[0] == "system"])))
            print("session fields: %s; session_context fields: %s" % (
                sorted(info), sorted(info.get("session_context") or {})))
        return
    if not (args.probe is not None or args.tcp):
        ap.error("--tcp HOST:PORT is required (ClaudeST reaches the bridge through STinG)")
    backend = make_backend(args)
    if args.probe is not None:
        if args.backend != "claudeai":
            ap.error("--probe is for the claude.ai backend")
        for kind, count in sorted(backend.probe(args.artifact_scan, args.probe).items()):
            print("%6d  %s" % (count, kind))
        return
    link = TcpLink(args.tcp, args.allow)
    log.info("ClaudeST bridge ready (%s backend)", backend.name)
    try:
        Session(link, backend).run()
    except KeyboardInterrupt:
        return
    except EOFError:
        pass
    sys.exit("link closed")


if __name__ == "__main__":
    main()
