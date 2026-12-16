# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Offline tests for the bridge: charset, Markdown formatting and the
protocol session against the demo backend. Run: python3 -m unittest"""
import os
import sys
import time
import unittest
import unittest.mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from atari_text import Formatter, format_text, from_atari, to_atari  # noqa: E402
from backends import DemoBackend  # noqa: E402
from claude_bridge import Link, Session  # noqa: E402


class FakeLink(Link):
    def __init__(self):
        super().__init__()
        self.sent = b""

    def write(self, data):
        self.sent += data

    def lines(self):
        return [l.split(b"\t") for l in self.sent.split(b"\n") if l]


class Charset(unittest.TestCase):
    def test_roundtrip_latin(self):
        s = "Café über Øl ß"
        self.assertEqual(from_atari(to_atari(s)), s)

    def test_substitutions(self):
        self.assertEqual(to_atari("“hi” — ok…"), b'"hi" -- ok...')

    def test_no_control_chars(self):
        out = to_atari("a\tb\nc\x1b🎉")
        self.assertNotIn(b"\n", out)
        self.assertNotIn(b"\t", out)
        self.assertEqual(out, b"a    bc")


class Markdown(unittest.TestCase):
    def test_blocks(self):
        ops = format_text("# Head\n**bold** *it* a_b\n- item\n```c\nx;\n```\n")
        self.assertEqual(ops, [
            ("H", "Head"),
            ("P", "bold it a_b"), ("B",),
            ("P", "- item"), ("B",),
            ("P", "[c]"), ("B",), ("P", "  x;"), ("B",), ("P", "[end]"), ("B",),
        ])

    def test_streaming_matches_whole(self):
        text = "Hello **world**, see [docs](https://example.com).\n- one\n- two\nEnd"
        f = Formatter()
        ops = []
        for ch in text:
            ops += f.feed(ch)
        ops += f.finish()
        joined = "".join(o[1] if o[0] == "P" else "\n" for o in ops)
        whole = "".join(o[1] if o[0] == "P" else "\n" for o in format_text(text))
        self.assertEqual(joined, whole)
        self.assertIn("docs <https://example.com>", joined)


class Links(unittest.TestCase):
    def test_tcp_only(self):
        """ClaudeST 2.3 reaches the bridge through STinG only (decided 9 Nov
        2026): the serial cable's --serial, --baud and --pipe are gone,
        and the bridge says it needs --tcp"""
        import contextlib
        import io
        import claude_bridge
        self.assertFalse(hasattr(claude_bridge, "SerialLink"))
        self.assertFalse(hasattr(claude_bridge, "PipeLink"))
        for argv in (["--serial", "/dev/ttyUSB0"], ["--pipe", "a", "b"], ["--backend", "demo"]):
            err = io.StringIO()
            with unittest.mock.patch.object(sys, "argv", ["claude_bridge.py"] + argv), \
                    contextlib.redirect_stderr(err), self.assertRaises(SystemExit):
                claude_bridge.main()
            self.assertIn("--tcp" if argv == ["--backend", "demo"] else "unrecognized", err.getvalue(), argv)


class Protocol(unittest.TestCase):
    def setUp(self):
        self.link = FakeLink()
        self.s = Session(self.link, DemoBackend())

    def test_hello_lists_chats(self):
        self.s.handle(b"HELLO\t1\t1.0")
        lines = self.link.lines()
        self.assertIn([b"L", b"CHATS", b"Recents"], lines)
        self.assertEqual(sum(1 for l in lines if l[0] == b"I"), 4)
        self.assertEqual(lines[-2][0], b"S")
        self.assertEqual(lines[-1][0], b"u")         # then the session usage

    def test_session_usage(self):
        import backends
        be = self.s.be
        self.s.handle(b"HELLO\t1\t1.0")
        u = [l for l in self.link.lines() if l[0] == b"u"]
        self.assertEqual(len(u), 1)
        self.assertTrue(0 <= int(u[0][1]) <= 100)
        self.assertRegex(u[0][2].decode(), r"^2h (9|10)m$")
        self.link.sent = b""
        self.s.handle(b"LIST\tCHATS")               # browsing: not asked again so soon
        self.assertNotIn(b"\nu", b"\n" + self.link.sent)
        self.s.handle(b"SEND\thello")              # after a reply: asked again, and higher
        u2 = [l for l in self.link.lines() if l[0] == b"u"]
        self.assertEqual(len(u2), 1)
        self.assertGreater(int(u2[0][1]), int(u[0][1]))
        be.session_usage = lambda: None             # a backend without a session limit
        self.s._usage_at = -1e9
        self.link.sent = b""
        self.s.handle(b"LIST\tCHATS")
        self.assertIn([b"u"], self.link.lines())     # hides the ring

    def test_online_text(self):
        self.assertEqual(self.s.online_text(), "Online: demo")
        self.s.be.whoami = lambda: "claude.ai"
        self.assertEqual(self.s.online_text(), "Online")     # the dot says the rest

    def test_unread_chats(self):
        self.s.handle(b"HELLO\t1\t1.0")
        items = {l[1]: l for l in self.link.lines() if l[0] == b"I"}
        self.assertEqual(items[b"d3"][3:], [b"U"])          # unread: a dot on the Atari
        self.assertEqual(len(items[b"d2"]), 3)               # read: no flags
        self.s.handle(b"OPEN\tCHAT\td3")
        self.link.sent = b""
        self.s.handle(b"LIST\tCHATS")
        items = {l[1]: l for l in self.link.lines() if l[0] == b"I"}
        self.assertEqual(len(items[b"d3"]), 3)               # opened: read now

    def test_claude_session_usage(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "o1"
        be._get = lambda path, **kw: {"five_hour": {"utilization": 25.0, "resets_at": "2026-10-11T15:00:00Z"}}
        self.assertEqual(be.session_usage(), (25.0, "2026-10-11T15:00:00Z", "Session"))
        for empty in ({}, {"five_hour": None}, {"five_hour": {"utilization": None}}):
            be._get = lambda path, e=empty, **kw: e
            self.assertEqual(be.session_usage(), (0.0, None, "Usage"))    # nothing used yet: 0%
        # a plan with weekly limits only (Ultra): the ring shows the week
        week = {"five_hour": None, "seven_day": {"utilization": 31.0, "resets_at": "2026-10-14T09:00:00Z"},
                "seven_day_opus": {"utilization": 12.0, "resets_at": "2026-10-14T09:00:00Z"}}
        be._get = lambda path, **kw: week
        self.assertEqual(be.session_usage(), (31.0, "2026-10-14T09:00:00Z", "Week"))
        # only a per-model weekly limit reported: the busiest of them
        be._get = lambda path, **kw: {"seven_day_opus": {"utilization": 7, "resets_at": None},
                                      "seven_day_sonnet": {"utilization": 40, "resets_at": None}}
        self.assertEqual(be.session_usage(), (40.0, None, "Week"))

    def test_ring_label_over_the_protocol(self):
        self.s.be.session_usage = lambda: (31.0, None, "Week")
        self.s.send_usage(force=True)
        self.assertIn([b"u", b"31", b"", b"Week"], self.link.lines())
        self.link.sent = b""
        self.s.be.session_usage = lambda: (5.0, None, "Session")
        self.s.send_usage(force=True)
        self.assertIn([b"u", b"5", b""], self.link.lines())    # the session: as before

    def test_unread_rule(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        c = {"uuid": "c1", "last_read_at": "2026-10-07T14:51:07Z",
             "last_settled_at": "2026-10-07T14:51:07Z", "updated_at": "2026-10-07T14:51:07.393026Z"}
        self.assertFalse(be._unread(c))                       # read up to its last reply
        c["last_settled_at"] = "2026-10-07T15:30:00Z"
        self.assertTrue(be._unread(c))                        # a reply came later
        be.mark_read("c1")
        self.assertFalse(be._unread(c))                       # opened on the Atari
        self.assertFalse(be._unread({"uuid": "c2", "last_read_at": None,
                                     "updated_at": "2026-10-07T15:30:00Z"}))   # no read time

    def test_short_span(self):
        from datetime import datetime, timezone
        from backends import short_span
        now = datetime(2026, 10, 10, 12, 0, tzinfo=timezone.utc)
        self.assertEqual(short_span("2026-10-10T14:10:00Z", now), "2h 10m")
        self.assertEqual(short_span("2026-10-10T12:25:00Z", now), "25m")
        self.assertEqual(short_span("2026-10-13T16:00:00Z", now), "3d 4h")
        self.assertEqual(short_span("nonsense", now), "")

    def test_open_chat(self):
        self.s.handle(b"OPEN\tCHAT\td1")
        lines = self.link.lines()
        self.assertIn([b"T", b"Atari Falcon DSP tricks"], lines)
        self.assertIn([b"M", b"U"], lines)
        self.assertIn([b"M", b"A"], lines)
        self.assertIn([b"H", b"Getting started"], lines)

    def test_a_long_chat_comes_in_with_its_progress(self):
        """l <done> <total> <caption> while a long chat comes in, for the
        Atari's progress bar (16 Dec 2026); none for a short one"""
        self.link.sent = b""
        self.assertTrue(self.s.history([("U", "a" * 3000), ("A", "b" * 3000), ("A", "c" * 3000)]))
        bars = [l for l in self.link.lines() if l[0] == b"l"]
        self.assertEqual(bars[0], [b"l", b"0", b"9000", b"Coming over the network"])
        self.assertEqual([l[1] for l in bars[1:]], [b"3000", b"6000"])     # not at its end: S ends it
        self.link.sent = b""
        self.assertTrue(self.s.history([("U", "Hi"), ("A", "Hello")]))
        self.assertFalse([l for l in self.link.lines() if l[0] == b"l"])

    def test_send_new_chat_streams_and_refreshes(self):
        self.s.handle(b"NEW")
        self.s.handle(b"SEND\tHi there")
        lines = self.link.lines()
        self.assertIn([b"Y", b"1"], lines)
        self.assertIn([b"Y", b"0"], lines)
        self.assertGreater(sum(1 for l in lines if l[0] == b"P"), 5)
        self.assertEqual(self.s.chat_id, "d5")
        self.assertIn([b"C", b"d5"], lines)

    def test_quiet_new_keeps_the_atari_title_and_starts_fresh(self):
        self.s.handle(b"OPEN\tCHAT\td1")
        self.link.sent = b""
        self.s.handle(b"NEW\tQUIET")
        self.assertEqual(self.link.lines(), [[b"C", b""]])
        self.assertIsNone(self.s.chat_id)

    def test_new_chat_inside_an_open_project(self):
        self.s.handle(b"OPEN\tPROJECT\tp1")
        self.s.handle(b"NEW\tQUIET")
        self.s.handle(b"SEND\thello")
        name, chats = self.s.be.project_chats("p1")
        self.assertIn("hello", [c[1] for c in chats])

    def test_project_and_back(self):
        self.s.handle(b"OPEN\tPROJECT\tp1")
        lines = self.link.lines()
        self.assertIn([b"L", b"PROJECT", b"Falcon audio"], lines)
        self.assertIn([b"I", b"..", b"< All projects"], lines)

    def test_search(self):
        self.s.handle(b"FIND\tgfa")
        items = [l for l in self.link.lines() if l[0] == b"I"]
        self.assertEqual(items, [[b"I", b"d2", b"Fix my GFA BASIC loop"]])

    def test_errors_are_shown_not_raised(self):
        self.s.handle(b"OPEN\tCHAT\tnope")
        lines = self.link.lines()
        self.assertIn([b"M", b"E"], lines)

    def test_hebrew_reaches_the_atari_as_st_charset(self):
        self.s.handle(b"OPEN\tCHAT\td4")
        sent = self.link.sent
        # "מה זה" (mem, he, space, zayin, he) in Atari codes, in logical order:
        # the Atari lays it out right to left itself
        self.assertIn(b"\xce\xc6 \xc8\xc6", sent)
        self.assertIn(b"\xc6-Atari Falcon 030", sent)  # "ה-Atari": maqaf-style hyphen kept

    def test_atari_charset_input(self):
        self.s.handle(b"FIND\t\x81ber")  # "über" typed on the ST
        self.assertIn([b"L", b"SEARCH", b"Search: \x81ber"], self.link.lines())

    def test_long_text_is_chunked(self):
        self.s.message("A", "x" * 1000)
        for l in self.link.lines():
            self.assertLess(len(b"\t".join(l)), 200)


class ItemActions(unittest.TestCase):
    """The right-click menu commands, against the demo backend."""

    def setUp(self):
        self.link = FakeLink()
        self.s = Session(self.link, DemoBackend())
        self.s.handle(b"HELLO\t1\t1.0")
        self.link.sent = b""

    def items(self):
        return [l for l in self.link.lines() if l[0] == b"I"]

    def test_pin_moves_item_to_top_with_flag(self):
        self.s.handle(b"PIN\tCHAT\td3\t1")
        self.assertEqual(self.items()[0], [b"I", b"d3", b"Ideas for a demoscene intro", b"PU"])
        self.link.sent = b""
        self.s.handle(b"PIN\tCHAT\td3\t0")
        self.assertNotIn(b"\tP", self.link.sent)

    def test_pin_toggles_without_value(self):
        self.s.handle(b"PIN\tCHAT\td2")
        self.assertIn([b"I", b"d2", b"Fix my GFA BASIC loop", b"P"], self.items())

    def test_rename_open_chat_updates_title(self):
        self.s.handle(b"OPEN\tCHAT\td1")
        self.link.sent = b""
        self.s.handle(b"RENAME\tCHAT\td1\tDSP notes")
        lines = self.link.lines()
        self.assertIn([b"T", b"DSP notes"], lines)
        self.assertIn([b"I", b"d1", b"DSP notes"], lines)

    def test_delete_open_chat_clears_pane(self):
        self.s.handle(b"OPEN\tCHAT\td2")
        self.link.sent = b""
        self.s.handle(b"DELETE\tCHAT\td2")
        lines = self.link.lines()
        self.assertIn([b"R"], lines)
        self.assertIn([b"T", b"New chat"], lines)
        self.assertNotIn(b"d2", b"".join(l[1] for l in self.items()))
        self.assertIsNone(self.s.chat_id)

    def test_move_to_project_picker(self):
        self.s.handle(b"PICKPROJ\td2")
        lines = self.link.lines()
        self.assertEqual(lines[1], [b"Q"])
        self.assertIn([b"J", b"p2", b"Demoscene"], lines)
        self.assertIn([b"W"], lines)
        self.s.handle(b"MOVE\td2\tp2")
        self.link.sent = b""
        self.s.handle(b"OPEN\tPROJECT\tp2")
        self.assertIn([b"I", b"d2", b"Fix my GFA BASIC loop"], self.items())

    def test_project_rename_archive_delete(self):
        self.s.handle(b"LIST\tPROJECTS")
        self.s.handle(b"RENAME\tPROJECT\tp1\tFalcon sound")
        self.assertIn([b"I", b"p1", b"Falcon sound"], self.items())
        self.link.sent = b""
        self.s.handle(b"ARCHIVE\tPROJECT\tp1")
        self.assertEqual([l[1] for l in self.items()], [b"p2"])
        self.link.sent = b""
        self.s.handle(b"DELETE\tPROJECT\tp2")
        self.assertEqual(self.items(), [])

    def test_errors_reach_the_atari(self):
        self.s.handle(b"RENAME\tCHAT\tnope\tx")
        self.assertIn([b"M", b"E"], self.link.lines())


class ClaudeAiLists(unittest.TestCase):
    """The claude.ai backend's list handling, with the HTTP calls stubbed."""

    def backend(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "org"
        be.artifact_scan = 15
        be._artifacts = {}
        be._scanned = {}
        conv = ClaudeAiParsing.CONV
        chats = [{"uuid": conv["uuid"], "name": "Snake game", "is_starred": True,
                  "project_uuid": "p1"}]
        projects = [{"uuid": "p1", "name": "Games", "is_starred": False}]

        def get(path, **params):
            if path.endswith("/chat_conversations"):
                return chats
            if path.endswith("/chat_conversations_v2"):
                return {"data": chats, "has_more": False}
            if path.endswith("/projects"):
                return projects
            if "/projects/" in path:
                return chats
            return conv
        be._get = get
        return be

    def test_artifacts_newest_first_with_dates(self):
        import inspect
        from backends import ClaudeAiBackend
        be = self.backend()
        be.artifact_scan = inspect.signature(ClaudeAiBackend).parameters["artifact_scan"].default
        self.asked = []
        be._recent_conversations = lambda n: (self.asked.append(n) or
                                              [{"uuid": "aaaaaaaa-1"}, {"uuid": "bbbbbbbb-2"}])
        be._conversation = lambda cid: {"uuid": cid, "chat_messages": []}
        be._artifacts = {
            "aaaaaaaa:old": {"title": "Old", "when": "2026-10-01T10:00:00Z", "created": "2026-09-01"},
            "aaaaaaaa:new": {"title": "Updated today", "when": "2026-10-07T10:00:00Z", "created": "2026-09-02"},
            "bbbbbbbb:tie1": {"title": "Older one", "when": "2026-10-05T10:00:00Z", "created": "2026-09-03"},
            "bbbbbbbb:tie2": {"title": "Newer one", "when": "2026-10-05T10:00:00Z", "created": "2026-09-04"}}
        arts = be.list_artifacts()
        self.assertEqual(self.asked, [40])                      # the last 40 chats
        self.assertEqual([a[1] for a in arts], ["Updated today", "Newer one", "Older one", "Old"])
        self.assertEqual(arts[0][3], "2026-10-07T10:00:00Z")   # dated: date headings

    def test_artifacts_list_from_pinned_chats(self):
        # list_chats returns (id, title, pinned); this used to crash
        be = self.backend()
        self.assertEqual([c[:3] for c in be.list_chats()], [(ClaudeAiParsing.CONV["uuid"], "Snake game", True)])
        arts = be.list_artifacts()
        self.assertEqual([a[1] for a in arts], ["Snake"])
        title, body = be.get_artifact(arts[0][0])
        self.assertEqual(title, "Snake")
        self.assertIn("let x = 1;", body)

    def test_artifacts_over_the_protocol(self):
        link = FakeLink()
        Session(link, self.backend()).handle(b"LIST\tARTIFACTS")
        self.assertNotIn([b"M", b"E"], link.lines())
        self.assertIn([b"L", b"ARTIFACTS", b"Artifacts"], link.lines())

    def test_project_chats_name(self):
        name, chats = self.backend().project_chats("p1")
        self.assertEqual(name, "Games")
        self.assertEqual(len(chats), 1)


class ArtifactFormats(unittest.TestCase):
    """The three ways artifacts appear in claude.ai conversations."""

    def harvest(self, messages):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be._artifacts = {}
        be._harvest_artifacts({"uuid": "abcdef12-x", "name": "Chat", "chat_messages": messages})
        return be

    def test_ant_artifact_tags_in_text(self):
        be = self.harvest([{"sender": "assistant", "content": [{"type": "text", "text":
            'Here:\n<antArtifact identifier="snake" type="application/vnd.ant.code" '
            'language="python" title="Snake game">\nprint(1)\n</antArtifact>\nDone.'}]}])
        (key, art), = be._artifacts.items()
        self.assertEqual(art["title"], "Snake game")
        self.assertEqual(art["content"], "print(1)")
        self.assertEqual(be.artifact_file(key)[0], "SNAKE_GA.PY")

    def test_old_messages_with_only_text(self):
        be = self.harvest([{"sender": "assistant", "text":
            '<antArtifact identifier="n" type="text/markdown" title="Notes"># Hi</antArtifact>'}])
        self.assertEqual(be.artifact_file(next(iter(be._artifacts)))[0], "NOTES.MD")

    def test_file_tools(self):
        be = self.harvest([{"sender": "assistant", "content": [
            {"type": "tool_use", "name": "create_file",
             "input": {"path": "/mnt/user-data/outputs/report.html", "file_text": "<p>old</p>"}},
            {"type": "tool_use", "name": "str_replace",
             "input": {"path": "/mnt/user-data/outputs/report.html", "old_str": "old", "new_str": "new"}}]}])
        name, text = be.artifact_file(next(iter(be._artifacts)))
        self.assertEqual((name, text), ("REPORT.HTM", "<p>new</p>"))


class ScriptMadeFiles(unittest.TestCase):
    """Files Claude made with a script (a .docx cover letter): found through
    present_files or a computer:// link, fetched from the chat's file store."""

    @staticmethod
    def docx(*paras):
        import io
        import zipfile
        body = "".join('<w:p><w:r><w:t xml:space="preserve">%s</w:t></w:r></w:p>' % p for p in paras)
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr("word/document.xml", "<w:document><w:body>%s</w:body></w:document>" % body)
        return buf.getvalue()

    def backend(self, convs):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org, be.artifact_scan, be._artifacts, be._scanned = "org", 100, {}, {}
        listing = [{"uuid": c["uuid"], "name": c["name"], "updated_at": c["updated_at"]}
                   for c in convs]
        by_id = {c["uuid"]: c for c in convs}
        be.offsets = []

        def get(path, **params):
            if path.endswith("/chat_conversations"):
                be.offsets.append(params.get("offset", 0))
                o = params.get("offset", 0)
                return listing[o:o + params["limit"]]
            return by_id[path.rsplit("/", 1)[1]]
        be._get = get
        letter = self.docx("Dear hiring manager,", "Demo &amp; co")

        class Resp:
            status_code, content = 200, letter
        be.http = type("H", (), {"get": lambda self, url, timeout=0: Resp()})()
        return be

    def conv(self, uid, name, when, content):
        return {"uuid": uid, "name": name, "updated_at": when, "chat_messages": [
            {"index": 0, "sender": "assistant", "created_at": when, "content": content}]}

    def test_cover_letters_found_newest_first(self):
        convs = [
            self.conv("aaaaaaaa-1", "Old snake", "2026-01-01", [
                {"type": "tool_use", "name": "artifacts",
                 "input": {"id": "s", "title": "Snake", "content": "x"}}]),
            self.conv("bbbbbbbb-2", "Job hunt", "2026-09-01", [
                {"type": "tool_use", "name": "present_files",
                 "input": {"filepaths": ["/mnt/user-data/outputs/Cover_Letter_Acme.docx"]}}]),
            self.conv("cccccccc-3", "Job hunt 2", "2026-09-20", [
                {"type": "text", "text": "[View your letter](computer:///mnt/user-data/outputs/"
                                         "Cover%20Letter%20Globex.docx)"}]),
        ]
        be = self.backend(convs)
        arts = be.list_artifacts()
        self.assertEqual([a[1] for a in arts],
                         ["Cover Letter Globex.docx", "Cover_Letter_Acme.docx", "Snake"])
        title, body = be.get_artifact(arts[0][0])
        self.assertIn("Dear hiring manager,\nDemo & co", body)
        name, data = be.artifact_file(arts[1][0])
        self.assertEqual(name, "COVER_LE.DOC")
        self.assertTrue(data.startswith(b"PK"))     # saved as the real .docx

    def test_scan_goes_past_the_first_page(self):
        convs = [self.conv("%08d-x" % i, "c%d" % i, "2026-01-01", []) for i in range(120)]
        be = self.backend(convs)
        be.list_artifacts()
        self.assertEqual(be.offsets, [0, 50])       # 50 + 50 = the 100 newest chats
        self.assertEqual(be.last_scan, 100)

    def test_binary_files_reach_the_atari_unchanged(self):
        class Binary(DemoBackend):
            def artifact_file(self, aid):
                return "LETTER.DOC", b"PK\x03\x04\n\xff"
        link = FakeLink()
        Session(link, Binary()).handle(b"FETCH\tARTIFACT\ta1")
        data = bytes.fromhex("".join(l[1].decode() for l in link.lines() if l[0] == b"D"))
        self.assertEqual(data, b"PK\x03\x04\n\xff")


class ModelChoice(unittest.TestCase):
    def test_hello_offers_models_and_effort(self):
        link = FakeLink()
        Session(link, DemoBackend()).handle(b"HELLO\t1\t1.1")
        lines = link.lines()
        self.assertIn([b"V", b"claude-opus-5-5", b"Opus 5.5"], lines)
        self.assertIn([b"U", b"xhigh", b"Extra high"], lines)
        self.assertIn([b"K", b"claude-opus-5-5", b"medium"], lines)
        self.assertLess(lines.index([b"O"]), lines.index([b"K", b"claude-opus-5-5", b"medium"]))

    def test_choose_model_and_effort(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"CHOOSE\tclaude-sonnet-5-5\tmax")
        self.assertIn([b"K", b"claude-sonnet-5-5", b"max"], link.lines())
        link.sent = b""
        s.handle(b"CHOOSE\tclaude-haiku-4-5\tmax")      # Haiku takes no effort
        lines = link.lines()
        self.assertIn([b"K", b"claude-haiku-4-5", b""], lines)
        self.assertFalse([l for l in lines if l[0] == b"U"])
        link.sent = b""
        s.handle(b"CHOOSE\tno-such-model\tlow")          # unknown: keeps Haiku
        self.assertIn([b"K", b"claude-haiku-4-5", b""], link.lines())
        link.sent = b""
        s.handle(b"CHOOSE\tclaude-opus-5-5\tbogus")      # bad effort: the default
        self.assertIn([b"K", b"claude-opus-5-5", b"medium"], link.lines())
        link.sent = b""
        s.handle(b"SEND\thi")
        reply = b"".join(l[1] for l in link.lines() if l[0] == b"P")
        self.assertIn(b"picked Opus 5.5, effort medium", reply)

    def test_api_request_carries_model_and_effort(self):
        from backends import ApiBackend
        be = ApiBackend.__new__(ApiBackend)
        seen = {}

        class Stream:
            text_stream = ["ok"]

            def __enter__(self):
                return self

            def __exit__(self, *a):
                return False

            def get_final_message(self):
                return type("M", (), {"stop_reason": "end_turn"})()

        def stream(**kw):
            seen.update(kw)
            return Stream()
        be.client = type("C", (), {})()
        be.client.beta = type("B", (), {})()
        be.client.beta.messages = type("Ms", (), {"stream": staticmethod(stream)})()
        be._projects = lambda: []
        be._save = lambda chat: None
        be.model, be.effort = "claude-opus-5-5", "medium"
        be.choose("claude-fable-5-1", "xhigh")
        be.send(None, None, "hi", lambda d: None)
        self.assertEqual(seen["model"], "claude-fable-5-1")
        self.assertEqual(seen["output_config"], {"effort": "xhigh"})
        self.assertEqual(seen["fallbacks"], "default")
        be.choose("claude-haiku-4-5")
        seen.clear()
        be.send(None, None, "hi", lambda d: None)
        self.assertNotIn("output_config", seen)
        self.assertNotIn("fallbacks", seen)

    def test_claude_ai_defaults_to_the_account_model(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        self.assertEqual(be.models()[0], ("default", "Default model"))
        self.assertEqual(be.choose("default", "high"), ("default", ""))
        self.assertEqual(be.choose("claude-opus-5-5", "high"), ("claude-opus-5-5", "high"))


class PerChatModel(unittest.TestCase):
    def test_model_labels(self):
        from backends import model_label
        self.assertEqual(model_label("claude-opus-5-5"), "Opus 5.5")
        self.assertEqual(model_label("claude-sonnet-4-20250514"), "Sonnet 4")
        self.assertEqual(model_label("claude-3-5-sonnet-20241022"), "3.5 Sonnet")
        self.assertEqual(model_label("claude-opus-4-1-20250805"), "Opus 4.1")

    def test_each_chat_shows_its_own_model(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"HELLO\t1\t1.3")
        s.handle(b"CHOOSE\tclaude-fable-5-1\thigh")     # the choice for new chats
        link.sent = b""
        s.handle(b"OPEN\tCHAT\td2")                     # an older Sonnet 4 chat
        lines = link.lines()
        self.assertIn([b"V", b"claude-sonnet-4-20250514", b"Sonnet 4"], lines)
        self.assertIn([b"K", b"claude-sonnet-4-20250514", b""], lines)
        self.assertFalse([l for l in lines if l[0] == b"U"])      # no effort for it
        self.assertLess(lines.index([b"K", b"claude-sonnet-4-20250514", b""]),
                        lines.index([b"R"]))
        link.sent = b""
        s.handle(b"OPEN\tCHAT\td1")                     # no model recorded
        self.assertIn([b"K", b"claude-fable-5-1", b"high"], link.lines())
        s.handle(b"CHOOSE\tclaude-sonnet-5-5\tlow")     # changes this chat...
        s.handle(b"OPEN\tCHAT\td2")
        link.sent = b""
        s.handle(b"NEW")                                 # ...and new chats
        self.assertIn([b"K", b"claude-sonnet-5-5", b"low"], link.lines())
        s.handle(b"CHOOSE\tclaude-opus-5-5\tmax")
        link.sent = b""
        s.handle(b"OPEN\tCHAT\td1")                     # d1 kept its own choice
        self.assertIn([b"K", b"claude-sonnet-5-5", b"low"], link.lines())

    def test_api_chats_keep_their_model(self):
        import tempfile
        from backends import ApiBackend
        be = ApiBackend.__new__(ApiBackend)
        be.dir = tempfile.mkdtemp()
        os.makedirs(os.path.join(be.dir, "chats"))
        be.model, be.effort = "claude-opus-5-5", "medium"
        chat = {"id": "a" * 32, "title": "t", "messages": []}
        be._save(chat)
        be.get_chat(chat["id"])
        self.assertIsNone(be.chat_choice)
        be.set_chat_model(chat["id"], "claude-haiku-4-5", "")
        be.get_chat(chat["id"])
        self.assertEqual(be.chat_choice, ("claude-haiku-4-5", ""))

    def test_claude_ai_reads_the_chat_model(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be._artifacts = {}
        be._conversation = lambda cid: dict(ClaudeAiParsing.CONV, model="claude-opus-4-8")
        be.get_chat("x")
        self.assertEqual(be.chat_choice, ("claude-opus-4-8", ""))


class StatusLine(unittest.TestCase):
    def test_status_line_only_shows_the_connection(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        for cmd in (b"HELLO\t1\t1.5", b"LIST\tARTIFACTS", b"LIST\tPROJECTS",
                    b"OPEN\tCHAT\td1", b"CHOOSE\tclaude-sonnet-5-5\thigh", b"ACCOUNT",
                    b"SEND\thi", b"RENAME\tCHAT\td1\tNew name", b"FIND\tgfa"):
            s.handle(cmd)
        lines = link.lines()
        self.assertTrue(all(l[1].startswith(b"Online") for l in lines if l[0] == b"S"))
        notices = [l[1] for l in lines if l[0] == b"N"]
        self.assertIn(b"Loading chat...", notices)
        self.assertFalse([n for n in notices if b"Sonnet" in n])   # not for a model change
        # each command ends with its notice cleared, except a result like "Renamed"
        self.assertEqual(lines[-2:], [[b"N", b""], [b"S", b"Online: demo"]])


class EffortFromClaudeAi(unittest.TestCase):
    """Each chat and Code session shows the effort claude.ai has for it."""

    def test_models_that_take_effort(self):
        from backends import efforts_for, model_label
        for m in ("claude-sonnet-5", "claude-opus-4-7", "claude-opus-5-5[1m]",
                  "claude-sonnet-5-20260101", "claude-opus-5"):
            self.assertEqual(len(efforts_for(m)), 5, m)
        self.assertEqual(efforts_for("claude-haiku-4-5"), [])
        self.assertEqual(model_label("claude-opus-5-5[1m]"), "Opus 5.5")
        self.assertEqual(model_label("claude-sonnet-5"), "Sonnet 5")

    def test_code_session_effort_is_read(self):
        be, _ = CodeSessions().backend()
        orig = be.http.get

        def get(url, **kw):
            r = orig(url, **kw)
            if url.endswith("/sessions/session_b"):
                r._d = {"title": "New", "session_context": {"model": "claude-opus-5-5[1m]",
                                                            "effort": "high"}}
            return r
        be.http.get = get
        link = FakeLink()
        s = Session(link, be)
        s.handle(b"OPEN\tCODE\tsession_b")
        self.assertIn([b"K", b"claude-opus-5-5", b"high"], link.lines())    # not Med

    def test_sonnet_5_session_offers_effort(self):
        be, _ = CodeSessions().backend()
        orig = be.http.get

        def get(url, **kw):
            r = orig(url, **kw)
            if url.endswith("/sessions/session_b"):
                r._d = {"title": "New", "session_context": {"model": "claude-sonnet-5"}}
            return r
        be.http.get = get
        link = FakeLink()
        Session(link, be).handle(b"OPEN\tCODE\tsession_b")
        lines = link.lines()
        self.assertIn([b"V", b"claude-sonnet-5", b"Sonnet 5"], lines)
        self.assertIn([b"U", b"max", b"Max"], lines)
        self.assertIn([b"K", b"claude-sonnet-5", b"high"], lines)

    def test_chat_effort_is_read_and_not_carried_over(self):
        from backends import ChoiceMemory, ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be._artifacts, be.memory = {}, ChoiceMemory()
        convs = {"c1": dict(ClaudeAiParsing.CONV, model="claude-opus-5-5",
                            settings={"effort": "high"}),
                 "c2": dict(ClaudeAiParsing.CONV, model="claude-opus-5-5")}
        be._conversation = lambda cid: convs[cid]
        be.list_chats = lambda limit=100: []
        link = FakeLink()
        s = Session(link, be)
        s.handle(b"OPEN\tCHAT\tc1")
        self.assertIn([b"K", b"claude-opus-5-5", b"high"], link.lines())
        link.sent = b""
        s.handle(b"OPEN\tCHAT\tc2")                # nothing recorded: Opus 5.5's default
        self.assertIn([b"K", b"claude-opus-5-5", b"medium"], link.lines())


class CompletionConflict(unittest.TestCase):
    """HTTP 409 from claude.ai's completion: reload the chat and retry."""

    def backend(self, codes):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org, be.model, be.effort = "o1", "claude-opus-5-5", "high"
        leaves = iter(["m1", "m2", "m3", "m4", "m5"])
        be._conversation = lambda cid: {"current_leaf_message_uuid": next(leaves), "name": "Chat"}
        sent = []

        class R:
            def __init__(self, code):
                self.status_code, self.text = code, ""     # streamed: nothing read yet

            def iter_content(self):
                return iter([b'{"error": ', b'"conflict"}'] if self.status_code == 409 else [])

            def iter_lines(self):
                return iter([b'data: {"type": "completion", "completion": "Hi"}'])

        def post(path, body, **kw):
            sent.append(dict(body))
            return R(codes.pop(0))
        be._post = post
        return be, sent

    def test_retries_with_the_latest_message(self):
        import backends
        be, sent = self.backend([409, 200, 200])
        orig, backends.time.sleep = backends.time.sleep, lambda s: None
        try:
            got = []
            be.send("c1", None, "hello", got.append)
        finally:
            backends.time.sleep = orig
        self.assertEqual(got, ["Hi"])
        self.assertEqual([b["parent_message_uuid"] for b in sent[:2]], ["m1", "m2"])

    def test_upgraded_chat_is_not_retried(self):
        import backends
        be, sent = self.backend([409, 409, 409, 409])
        upgraded = ('{"type":"error","error":{"type":"invalid_request_error","message":"This chat '
                    'is available in the new Claude experience.","details":{"error_code":'
                    '"conversation_upgraded"}}}')
        backends._error_text, orig = (lambda r, limit=400: upgraded), backends._error_text
        try:
            with self.assertRaises(RuntimeError) as cm:
                be.send("c1", None, "hello", lambda d: None)
        finally:
            backends._error_text = orig
        self.assertIn("new chat system", str(cm.exception))
        self.assertEqual(len(sent), 1)               # no retries, no rate limit

    def test_gives_up_with_the_reason(self):
        import backends
        be, sent = self.backend([409, 409, 409, 409])
        orig, backends.time.sleep = backends.time.sleep, lambda s: None
        try:
            with self.assertRaises(RuntimeError) as cm:
                be.send("c1", None, "hello", lambda d: None)
        finally:
            backends.time.sleep = orig
        self.assertIn("HTTP 409: {\"error\": \"conflict\"}", str(cm.exception))
        self.assertNotIn("model", sent[-1])          # the last try without model/effort


class MovedChats(unittest.TestCase):
    """Chats claude.ai moved to its new system (workspace_upgraded)."""

    def backend(self):
        from backends import ChoiceMemory, ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org, be._artifacts, be.memory = "o1", {}, ChoiceMemory()
        self.convs = {
            "old": dict(ClaudeAiParsing.CONV, uuid="old", model="claude-opus-5-5", workspace_upgraded=True,
                        settings={"effort_level": "medium", "enabled_web_search": True}),
            "fine": dict(ClaudeAiParsing.CONV, uuid="fine", model="claude-opus-5-5")}
        be._conversation = lambda cid: self.convs[cid]
        be.list_chats = lambda limit=100: []
        self.sent = []
        be._send = lambda method, path, body=None: self.sent.append((method, path, body))
        be.send = lambda *a: (_ for _ in ()).throw(AssertionError("must not send"))
        return be

    def test_moved_chat_is_read_only(self):
        link = FakeLink()
        s = Session(link, self.backend())
        s.handle(b"OPEN\tCHAT\told")
        self.assertIn(b"moved this chat", link.sent)
        self.assertIn([b"K", b"claude-opus-5-5", b"medium"], link.lines())   # effort_level
        link.sent = b""
        s.handle(b"SEND\thello")                   # nothing goes to claude.ai
        self.assertIn(b"moved this chat", link.sent)
        self.assertNotIn([b"M", b"E"], link.lines())
        s.handle(b"OPEN\tCHAT\tfine")
        self.assertFalse(s.readonly)

    def test_moved_chat_continues_in_its_session(self):
        be = self.backend()
        # the single-chat reply has no session id; the v2 chat list has
        be._get = lambda path, **kw: {"data": [
            {"uuid": "fine"}, {"uuid": "old", "workspace_session_id": "cse_1"}],
            "has_more": False} if path.endswith("chat_conversations_v2") else {}
        posted = []
        events = [{"id": "e1", "type": "user", "message": {"role": "user", "content": "later"}},
                  {"id": "e2", "type": "assistant",
                   "message": {"role": "assistant", "content": [{"type": "text", "text": "ok"}]}}]
        be._code_events = lambda sid, after=None, cap=2000: (
            [] if after else events) if sid == "cse_1" else []
        be.send_code = lambda sid, text, on_delta, **kw: (posted.append((sid, text)), on_delta("Hi"))[1]
        del be.send
        link = FakeLink()
        s = Session(link, be)
        s.handle(b"OPEN\tCHAT\told")
        self.assertFalse(s.readonly)
        self.assertNotIn(b"moved this chat", link.sent)
        self.assertIn(b"later", link.sent)            # what was said after the move
        s.handle(b"SEND\thello")
        self.assertEqual(posted, [("cse_1", "hello")])
        self.assertIn(b"Hi", link.sent)

    def test_moved_chat_stops_polling_once_answered(self):
        import backends
        be = self.backend()
        del be.send
        polls, clock = [], [0.0]
        reply = [{"id": "e9", "type": "assistant",
                  "message": {"role": "assistant", "content": [{"type": "text", "text": "Hi"}]}}]
        def events(sid, after=None, cap=2000):
            polls.append(after)
            return reply if len(polls) == 2 else []   # one reply, then nothing
        be._code_events = events
        be._code = lambda method, path, body=None, **kw: {"title": "t"}
        orig_sleep, orig_time = backends.time.sleep, backends.time.time
        backends.time.sleep = lambda s: clock.__setitem__(0, clock[0] + s)
        backends.time.time = lambda: clock[0]
        try:
            got = []
            be.send_moved("old", "cse_1", "hello", got.append)
        finally:
            backends.time.sleep, backends.time.time = orig_sleep, orig_time
        self.assertEqual(got, ["Hi"])
        self.assertLess(len(polls), 8)              # not 15 minutes of polling
        self.assertLess(clock[0], 30)

    def _send_moved_with(self, answers):
        """send_moved against a session whose events are ANSWERS(poll
        number); returns (what reached the Atari, the error, polls, seconds)"""
        import backends
        be = self.backend()
        del be.send
        polls, clock = [], [0.0]
        def events(sid, after=None, cap=2000):
            polls.append(after)
            return answers(len(polls))
        be._code_events = events
        be._code = lambda method, path, body=None, **kw: {"title": "t"}
        orig_sleep, orig_time = backends.time.sleep, backends.time.time
        backends.time.sleep = lambda s: clock.__setitem__(0, clock[0] + s)
        backends.time.time = lambda: clock[0]
        got, err = [], None
        try:
            be.send_moved("old", "cse_1", "hello", got.append)
        except RuntimeError as e:
            err = str(e)
        finally:
            backends.time.sleep, backends.time.time = orig_sleep, orig_time
        return got, err, polls, clock[0]

    def test_no_answer_ends_soon(self):
        # out of credits: the session takes the message and never answers;
        # the bridge must not stay deaf to the Atari for ten minutes
        echo = [{"id": "e1", "type": "user", "message": {"role": "user", "content": "hello"}},
                {"id": "e2", "type": "system", "subtype": "init"}]
        got, err, polls, secs = self._send_moved_with(lambda n: echo if n == 2 else [])
        self.assertEqual(got, [])
        self.assertIn("usage limit", err)
        self.assertLess(secs, 120)

    def test_an_error_event_ends_it_at_once(self):
        limit = [{"id": "e3", "type": "result", "subtype": "error_during_execution", "is_error": True,
                  "result": "Claude usage limit reached. Your limit will reset at 7pm."}]
        got, err, polls, secs = self._send_moved_with(lambda n: limit if n == 2 else [])
        self.assertEqual(got, [])
        self.assertIn("usage limit reached", err)
        self.assertLessEqual(len(polls), 3)

    def test_an_answer_after_a_slow_start_still_comes(self):
        reply = [{"id": "e9", "type": "assistant",
                  "message": {"role": "assistant", "content": [{"type": "text", "text": "Hi"}]}}]
        got, err, polls, secs = self._send_moved_with(lambda n: reply if n == 6 else [])
        self.assertIsNone(err)
        self.assertEqual(got, ["Hi"])

    def test_merge_moved(self):
        from backends import merge_moved
        a, b, c = ("U", "a"), ("A", "b"), ("U", "c")
        self.assertEqual(merge_moved([a, b], []), [a, b])
        self.assertEqual(merge_moved([a, b], [a, b, c]), [a, b, c])   # whole chat
        self.assertEqual(merge_moved([a, b], [c]), [a, b, c])         # only the new part
        self.assertEqual(merge_moved([a, b], [b, c]), [a, b, c])      # overlapping

    def test_effort_is_saved_in_the_chat_settings(self):
        be = self.backend()
        be.set_chat_model("old", "claude-opus-5-5", "high")
        method, path, body = self.sent[-1]
        self.assertEqual((method, path), ("put", "/organizations/o1/chat_conversations/old"))
        self.assertEqual(body["settings"], {"effort_level": "high", "enabled_web_search": True})


class DateHeadings(unittest.TestCase):
    """Chat lists grouped: Pinned, Today, Yesterday, the rest of the week
    by the day's name, then by date (decided 29 Oct 2026)."""

    def test_headings(self):
        from datetime import datetime, timedelta, timezone
        from backends import date_heading
        now = datetime(2026, 10, 7, 15, 0, tzinfo=timezone.utc)
        local = now.astimezone()

        def ago(days):
            return (local - timedelta(days=days)).replace(hour=12).isoformat()
        self.assertEqual(date_heading(ago(0), now), "Today")
        self.assertEqual(date_heading(ago(1), now), "Yesterday")
        names = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"]
        for days in range(2, 7):
            self.assertEqual(date_heading(ago(days), now), names[(local - timedelta(days=days)).weekday()])
        self.assertEqual(date_heading(ago(2), now), "Monday")       # 7 Oct 2026 is a Wednesday
        self.assertEqual(date_heading(ago(6), now), "Thursday")
        self.assertEqual(date_heading(ago(7), now), "Sep 30")       # a week back: the date
        self.assertEqual(date_heading(ago(30), now), "Sep 7")
        self.assertEqual(date_heading(ago(400), now), "Sep 2, 2025")
        self.assertIsNone(date_heading(None, now))
        self.assertIsNone(date_heading("not a date", now))

    def test_list_lines(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.be.chats["d3"]["pinned"] = True
        s.handle(b"LIST\tCHATS")
        rows = [l for l in link.lines() if l[0] in (b"X", b"I")]
        kinds = [(l[0], l[1]) for l in rows]
        self.assertEqual(kinds[:2], [(b"X", b"Pinned"), (b"I", b"d3")])
        self.assertEqual(kinds[2:4], [(b"X", b"Today"), (b"I", b"d1")])
        self.assertEqual(kinds[4:6], [(b"X", b"Yesterday"), (b"I", b"d2")])
        from backends import date_heading
        d4 = date_heading(s.be.chats["d4"]["updated"]).encode()       # 20 days back: a date
        self.assertRegex(d4.decode(), r"^[A-Z][a-z]{2} \d+(, \d{4})?$")
        self.assertEqual(kinds[6:], [(b"X", d4), (b"I", b"d4")])

    def test_projects_list_has_no_headings(self):
        link = FakeLink()
        Session(link, DemoBackend()).handle(b"LIST\tPROJECTS")
        self.assertFalse([l for l in link.lines() if l[0] == b"X"])


class NewProject(unittest.TestCase):
    def test_new_project_from_the_move_menu(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"NEWPROJ\td2\tGFA tips")
        pid = [k for k, v in s.be.projects.items() if v["name"] == "GFA tips"]
        self.assertEqual(len(pid), 1)
        self.assertEqual(s.be.chats["d2"]["project"], pid[0])
        self.assertNotIn([b"M", b"E"], link.lines())
        self.assertIn(b"Moved to GFA tips", link.sent)

    def test_claude_ai_creates_the_project(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "o1"
        sent = []

        class R:
            status_code = 200

            def json(self):
                return {"uuid": "proj-123", "name": "GFA tips"}

        be._send = lambda method, path, body=None: sent.append((method, path, body)) or R()
        self.assertEqual(be.create_project("GFA tips"), "proj-123")
        self.assertEqual(sent[0][:2], ("post", "/organizations/o1/projects"))
        self.assertEqual(sent[0][2]["name"], "GFA tips")

    def test_api_backend_creates_the_project(self):
        import tempfile
        from backends import ApiBackend
        be = ApiBackend.__new__(ApiBackend)
        be.dir = tempfile.mkdtemp()
        os.makedirs(os.path.join(be.dir, "chats"))
        pid = be.create_project("Retro")
        self.assertEqual(be.list_projects(), [(pid, "Retro", False)])


class LongRunningBridge(unittest.TestCase):
    """A bridge that runs for months: nothing stale, nothing piling up."""

    def test_artifacts_of_deleted_chats_are_dropped(self):
        t = ScriptMadeFiles()
        convs = [t.conv("aaaaaaaa-1", "Old snake", "2026-01-01", [
                     {"type": "tool_use", "name": "artifacts",
                      "input": {"id": "s", "title": "Snake", "content": "x"}}]),
                 t.conv("bbbbbbbb-2", "Job hunt", "2026-09-01", [
                     {"type": "tool_use", "name": "present_files",
                      "input": {"filepaths": ["/mnt/user-data/outputs/Letter.docx"]}}])]
        be = t.backend(convs)
        self.assertEqual(len(be.list_artifacts()), 2)
        be2 = t.backend(convs[1:])              # "Old snake" deleted on claude.ai
        be2._artifacts, be2._scanned = be._artifacts, be._scanned
        self.assertEqual([a[1] for a in be2.list_artifacts()], ["Letter.docx"])
        self.assertEqual(list(be2._scanned), ["bbbbbbbb-2"])

    def test_downloaded_files_are_not_kept(self):
        t = ScriptMadeFiles()
        be = t.backend([t.conv("bbbbbbbb-2", "Job hunt", "2026-09-01", [
            {"type": "tool_use", "name": "present_files",
             "input": {"filepaths": ["/mnt/user-data/outputs/Letter.docx"]}}])])
        downloads = []
        get = be.http.get
        be.http = type("H", (), {"get": lambda self, url, timeout=0: downloads.append(url) or get(url)})()
        (aid, *_), = be.list_artifacts()
        be.get_artifact(aid)                    # open: shown, then let go
        self.assertNotIn("data", be._artifacts[aid])
        link = FakeLink()
        s = Session(link, be)
        s.handle(b"SAVE\tARTIFACT\t" + s.short_id(aid).encode())
        self.assertEqual(len(downloads), 1)     # the name needs no download
        s.handle(b"FETCH\tARTIFACT\t" + s.short_id(aid).encode())
        self.assertEqual(len(downloads), 2)
        self.assertNotIn("data", be._artifacts[aid])
        self.assertIn([b"G", str(len(t.docx("Dear hiring manager,", "Demo &amp; co"))).encode()],
                      link.lines())

    def test_effort_per_chat_survives_a_restart(self):
        import tempfile
        from backends import ChoiceMemory, ClaudeAiBackend
        path = os.path.join(tempfile.mkdtemp(), "chat-effort.json")

        def backend():
            be = ClaudeAiBackend.__new__(ClaudeAiBackend)
            be._artifacts, be.memory = {}, ChoiceMemory(path)
            be._send = lambda *a, **k: None
            be._conversation = lambda cid: dict(ClaudeAiParsing.CONV, model="claude-opus-5-5")
            return be
        be = backend()
        be.set_chat_model("c1", "claude-opus-5-5", "max")
        be = backend()                          # the bridge restarted
        be.get_chat("c1")
        self.assertEqual(be.chat_choice, ("claude-opus-5-5", "max"))
        be.get_chat("c2")                       # nothing remembered: current effort
        self.assertEqual(be.chat_choice, ("claude-opus-5-5", ""))

    def test_effort_memory_is_bounded(self):
        from backends import ChoiceMemory
        m = ChoiceMemory()
        m.LIMIT = 3
        for i in range(5):
            m.set("c%d" % i, "high")
        self.assertEqual(list(m.efforts), ["c2", "c3", "c4"])


class ToolSteps(unittest.TestCase):
    """Tool calls in Code sessions read as claude.ai shows them"""

    def test_one_step_uses_its_description(self):
        from backends import tool_summary
        self.assertEqual(tool_summary([{"name": "Bash", "input": {
            "command": "sleep 150", "description": "Waiting for the Release workflow"}}]),
            "Waiting for the Release workflow")
        self.assertEqual(tool_summary([{"name": "mcp__github__actions_list", "input": {}}]),
                         "Used github: actions list")
        self.assertEqual(tool_summary([{"name": "Read", "input": {"file_path": "/a/st/claudest.c"}}]),
                         "Read claudest.c")

    def test_a_run_is_counted(self):
        from backends import tool_summary
        bash = {"name": "Bash", "input": {"command": "make"}}
        task = {"name": "TaskUpdate", "input": {}}
        self.assertEqual(tool_summary([bash, bash]), "Ran 2 commands")
        self.assertEqual(tool_summary([bash, task, bash, task]), "Ran 2 commands, used 2 tools")

    def test_steps_fold_across_events_and_results(self):
        from backends import code_messages
        ev = [
            {"id": "1", "type": "assistant", "message": {"content": [{"type": "text", "text": "Checking."}]}},
            {"id": "2", "type": "assistant", "message": {"content": [
                {"type": "tool_use", "name": "TaskUpdate", "input": {}}]}},
            {"id": "3", "type": "user", "message": {"content": [{"type": "tool_result", "content": "ok"}]}},
            {"id": "4", "type": "assistant", "message": {"content": [
                {"type": "tool_use", "name": "Bash", "input": {"command": "sleep 90"}}]}},
            {"id": "5", "type": "assistant", "message": {"content": [{"type": "text", "text": "Done."}]}},
        ]
        self.assertEqual(code_messages(ev), [("A", "Checking.\n\n\x01Ran 1 command, used 1 tool\n\nDone.")])

    def test_events_with_the_message_in_internal_anthropic_catchall(self):
        """claude.ai's newer events: the kind at the top, the message inside
        internal_anthropic_catchall. A session mixing them with the older
        form showed only the older messages, stopping in its middle"""
        from backends import code_messages, event_id

        def new(kind, uid, content):
            return {"created_at": "2026-11-26T10:00:00Z", kind: {"uuid": uid, "internal_anthropic_catchall": {
                "message": {"role": kind, "content": content}, "session_id": "s"}}}
        ev = [
            {"id": "1", "type": "user", "message": {"content": "an older question"}},
            {"id": "2", "type": "assistant", "message": {"content": [{"type": "text", "text": "An older answer."}]}},
            new("user", "u3", [{"type": "text", "text": "a newer question"}]),
            new("assistant", "u4", [{"type": "thinking", "thinking": ""}]),
            new("assistant", "u5", [{"type": "text", "text": "Checking."}]),
            new("assistant", "u6", [{"type": "tool_use", "name": "Bash", "input": {"command": "ls"}}]),
            new("user", "u7", [{"type": "tool_result", "content": "a b"}]),
            new("assistant", "u8", [{"type": "text", "text": "The newest answer."}]),
        ]
        self.assertEqual(code_messages(ev), [
            ("U", "an older question"), ("A", "An older answer."), ("U", "a newer question"),
            ("A", "Checking.\n\n\x01Ran ls\n\nThe newest answer.")])
        self.assertEqual(event_id(ev[-1]), "u8")

    def test_turns_claude_code_sent_are_grey_lines_not_yours(self):
        """a background task's notice, a hook, the compacted session and a
        notice came in as user events and showed as "You", as if typed
        (30 Nov 2026); the Mac app folds each into one line"""
        from backends import code_messages

        def new(kind, uid, content, **extra):
            return {kind: dict({"uuid": uid, "internal_anthropic_catchall": {
                "message": {"role": kind, "content": content}}}, **extra)}
        note = ("<task-notification>\n<task-id>b1</task-id>\n<status>completed</status>\n"
                "<summary>Background command \"until [ ... ] 2&gt;/dev/null\" completed (exit code 0)</summary>\n"
                "</task-notification>")
        ev = [
            new("user", "u1", "This session is being continued from a previous conversation that ran out of "
                "context. The summary below covers the earlier portion."),
            new("assistant", "u2", [{"type": "text", "text": "Picking up."}]),
            new("user", "u3", [{"type": "text", "text": note}]),
            new("assistant", "u4", [{"type": "tool_use", "name": "Bash", "input": {"command": "cat out"}}]),
            new("user", "u5", [{"type": "text", "text": "Stop hook feedback:\nfinish the task"}]),
            new("user", "u6", [{"type": "text", "text": "[SYSTEM NOTIFICATION - NOT USER INPUT]\nqueued"}]),
            new("user", "u7", [{"type": "text", "text": "anything at all"}], isSynthetic=True),
            new("user", "u8", [{"type": "text", "text": "the real question"},
                               {"type": "text", "text": "<system-reminder>\nnot shown\n</system-reminder>"}]),
            new("assistant", "u9", [{"type": "text", "text": "The answer."}]),
        ]
        self.assertEqual(code_messages(ev), [
            ("A", "\x01Compacted the session\n\nPicking up.\n\n"
                  "\x01Background command \"until [ ... ] 2>/dev/null\" completed (exit code 0)\n\n"
                  "\x01Ran cat out\n\n\x01Hook re-prompted Claude\n\n\x01Claude Code notice\n\n"
                  "\x01Claude Code notice"),
            ("U", "the real question"), ("A", "The answer.")])

    def test_a_grey_line_goes_out_as_g(self):
        link = FakeLink()
        Session(link, DemoBackend()).message("A", "Looking.\n\n\x01Ran 2 commands\n\nDone.")
        self.assertIn([b"g", b"Ran 2 commands"], link.lines())

    def test_grey_lines_reach_the_atari(self):
        from atari_text import format_text
        self.assertEqual(format_text("Hi\n\x01Ran 2 commands\nBye"),
                         [("P", "Hi"), ("B",), ("g", "Ran 2 commands"), ("P", "Bye")])
        # streamed in pieces, the grey line still comes whole
        from atari_text import Formatter
        f = Formatter()
        ops = f.feed("\x01Ran 2 ") + f.feed("commands\nNext")
        self.assertEqual(ops[0], ("g", "Ran 2 commands"))


class CodeActivity(unittest.TestCase):
    """claude.ai's dots on Code sessions: W working, A waiting for you"""

    def test_state_from_the_session(self):
        from backends import code_state
        self.assertEqual(code_state({"session_status": "SESSION_STATUS_RUNNING"}), "W")
        self.assertEqual(code_state({"session_status": "running"}), "W")
        self.assertEqual(code_state({"session_status": "idle",
                                     "post_turn_summary": {"status_category": "need_input"}}), "A")
        self.assertEqual(code_state({"session_status": "idle", "external_metadata": {
            "post_turn_summary": {"status_category": "need_input"}}}), "A")
        self.assertEqual(code_state({"session_status": "idle",
                                     "post_turn_summary": {"status_category": "review_ready"}}), "")

    def test_flags_go_out_and_changes_follow(self):
        import time as _t
        link = FakeLink()
        be = DemoBackend()
        state = {"a": "W", "b": ""}
        be.list_code_sessions = lambda: [("a", "Busy", False, None, False, state["a"]),
                                         ("b", "Done", False, None, True, state["b"])]
        s = Session(link, be)
        s.handle(b"LIST\tCODE")
        items = [l for l in link.lines() if l[0] == b"I"]
        self.assertEqual(items[0][3:], [b"W"])
        self.assertEqual(items[1][3:], [b"U"])
        link.sent = b""
        s.idle()                                   # too soon: nothing asked
        self.assertEqual(link.sent, b"")
        s._active_at = _t.time() - 60
        state["a"] = "A"                           # it finished and asks something
        s.idle()
        self.assertEqual(link.lines(), [[b"d", b"a", b"A"]])
        link.sent = b""
        s._active_at = 0
        s.idle()                                   # nothing works any more: no checks
        self.assertEqual(link.sent, b"")


class CodeSessions(unittest.TestCase):
    EVENTS = [
        {"id": "e1", "data": {"type": "system", "subtype": "init"}},
        {"id": "e2", "data": {"type": "user", "message": {"role": "user", "content": "fix the build"}}},
        {"id": "e3", "data": {"type": "assistant", "message": {"content": [
            {"type": "text", "text": "Looking."},
            {"type": "tool_use", "name": "Bash", "input": {"command": "make  -C st"}}]}}},
        {"id": "e4", "data": {"type": "user", "message": {"content": [
            {"type": "tool_result", "content": "ok"}]}}},
        {"id": "e5", "data": {"type": "assistant", "message": {"content": [
            {"type": "text", "text": "It builds now."}]}}},
        {"id": "e6", "data": {"type": "result", "subtype": "success"}},
    ]

    def test_events_become_messages(self):
        from backends import code_messages
        self.assertEqual(code_messages(self.EVENTS), [
            ("U", "fix the build"),
            ("A", "Looking.\n\n\x01Ran make -C st\n\nIt builds now.")])

    def backend(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "o1"
        calls = []
        sessions = [{"id": "session_a", "title": "Old", "updated_at": "2026-09-01"},
                    {"id": "session_b", "title": "New", "updated_at": "2026-10-01"},
                    {"id": "session_c", "title": "Gone", "session_status": "archived"}]
        events = list(self.EVENTS[:2])

        class R:
            def __init__(self, code, data):
                self.status_code, self._d, self.content, self.text = code, data, b"x", ""

            def json(self):
                return self._d

        def call(method):
            def f(url, **kw):
                calls.append((method, url, kw))
                if not url.startswith("https://claude.ai/v1"):
                    return R(404, {})
                path = url[len("https://claude.ai/v1"):]
                if path == "/sessions":
                    return R(200, {"data": sessions})
                if path.endswith("/events") and method == "post":
                    events.extend(self.EVENTS[2:])      # Claude answers
                    return R(200, {})
                if path.endswith("/events"):
                    after = (kw.get("params") or {}).get("after_id")
                    ids = [e["id"] for e in events]
                    rest = events[ids.index(after) + 1:] if after else events
                    return R(200, {"data": rest, "has_more": False})
                return R(200, {"id": path.split("/")[-1], "title": "New",
                               "session_context": {"model": "claude-opus-5-5[1m]"}})
            return f
        be.http = type("H", (), {m: staticmethod(call(m)) for m in ("get", "post", "patch")})()
        return be, calls

    def test_list_open_and_send(self):
        be, calls = self.backend()
        self.assertEqual([s[:2] for s in be.list_code_sessions()], [("session_b", "New"), ("session_a", "Old")])
        self.assertEqual(calls[0][2]["headers"]["anthropic-beta"], "ccr-byoc-2025-07-29")
        title, msgs = be.get_code_session("session_b")
        self.assertEqual((title, msgs), ("New", [("U", "fix the build")]))
        self.assertEqual(be.chat_choice, ("claude-opus-5-5", ""))
        got = []
        be.send_code("session_b", "and the tests?", got.append, poll=0)
        self.assertEqual(got, ["Looking.\n\n\x01Ran make -C st\n\nIt builds now."])
        sent = [c for c in calls if c[0] == "post"][0][2]["json"]["events"][0]
        self.assertEqual(sent["message"], {"role": "user", "content": "and the tests?"})

    def long_session(self, newest_first, n=5000, uuids=False, desc=False, live=False):
        """A backend whose session has N events, served newest page first
        (before_id goes back) or oldest page first (after_id only). UUIDS:
        as claude.ai's, the events carry their id as the message's "uuid",
        not as "id"; DESC: the server honours order=desc; LIVE: the session
        still runs, and an event is added after each read"""
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        events = [{"id": "e%d" % i, "data": {"type": "user" if i % 2 == 0 else "assistant", "message": {
            "role": "user", "content": "q%d" % i} if i % 2 == 0 else {"content": [
                {"type": "text", "text": "a%d" % i}]}}} for i in range(n)]
        ids = [e["id"] for e in events]
        if uuids:
            for e in events:
                e["data"]["uuid"] = e.pop("id")
        gets = []

        def code(method, path, body=None, **params):
            if not path.endswith("/events"):
                return {"title": "Long"}
            gets.append(params)
            if len(gets) > 1000:
                raise AssertionError("reads the session without end")
            limit = params["limit"]
            if desc and params.get("order") == "desc":      # newest first; after_id goes back
                hi = ids.index(params["after_id"]) if params.get("after_id") else n
                lo = max(hi - limit, 0)
                page = events[lo:hi][::-1]
                return {"data": page, "has_more": lo > 0,
                        "first_id": ids[hi - 1] if page else None, "last_id": ids[lo] if page else None}
            if params.get("after_id") and params["after_id"] not in ids:
                raise RuntimeError("claude.ai's Code sessions were not found (HTTP 400).")
            if params.get("after_id"):
                lo = ids.index(params["after_id"]) + 1
                hi = min(lo + limit, len(ids))
            elif params.get("before_id") and newest_first:
                hi = ids.index(params["before_id"])
                lo = max(hi - limit, 0)
            elif newest_first:
                lo, hi = len(ids) - limit, len(ids)
            else:
                lo, hi = 0, limit
            page = events[lo:hi]
            more = lo > 0 if newest_first and not params.get("after_id") else hi < len(ids)
            got = {"data": page, "has_more": more,
                   "first_id": ids[lo] if page else None, "last_id": ids[hi - 1] if page else None}
            if live:            # the session goes on meanwhile
                i = len(ids)
                events.append({"id": "e%d" % i, "data": {"type": "system", "subtype": "status"}})
                ids.append("e%d" % i)
            return got
        be._code = code
        be._memory = lambda: {}
        return be, gets

    def test_a_long_session_shows_its_latest_messages(self):
        for newest_first in (True, False):
            be, gets = self.long_session(newest_first)
            title, msgs = be.get_code_session("session_l")
            self.assertEqual(msgs[-1], ("A", "a4999"), newest_first)
            self.assertGreaterEqual(len(msgs), 40)
            self.assertEqual(be._code_last, {"session_l": "e4999"})
            if newest_first:      # the newest page and the probe before it: no walk
                self.assertEqual(len(gets), 2)

    def test_a_long_session_still_running_shows_its_latest_messages(self):
        """decided 9 Nov 2026: a long session that was still running opened
        somewhere in its middle, with "too long to read to its end", and
        each open read on. Its new events made the newest page look like
        the oldest; whether events come before the page tells the ends
        apart, and new ones can't change that. (Misjudged, it read on from
        the place an earlier read had remembered, and ran out of time.)"""
        be, gets = self.long_session(True, n=20000, live=True)
        be._marks().set("session_l", "e100")     # an earlier read got this far
        self.clocked(be)
        title, msgs = be.get_code_session("session_l")
        self.assertFalse(be.code_partial)
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertGreaterEqual(len(msgs), 40)
        self.assertLess(len(gets), 5)           # the newest page and a few back: no walk

    def test_a_slow_long_session_read_to_its_end_in_one_open(self):
        """decided 26 Nov 2026: a long session served oldest first, on slow
        reads, said "too long to read" at every open. An open now reads on
        to the latest messages, telling the Atari how far it has got, and
        the place is remembered: the next open reads only what came since."""
        be, gets = self.long_session(False, n=20000)
        self.clocked(be, secs_a_read=30.0)      # an hour's reads: 120
        told = []
        be.code_progress = told.append
        title, msgs = be.get_code_session("session_l")
        self.assertFalse(be.code_partial)
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertGreater(len(told), 10)       # the Atari kept waiting
        del gets[:]
        title, msgs = be.get_code_session("session_l")
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertLess(len(gets), 10)          # from the mark, not the start

    def test_a_walk_cut_short_goes_on_at_the_next_open(self):
        """a read out of time (CODE_LONG, or no progress shown: CODE_SECONDS)
        left the mark where it began when it had got fewer events than it
        keeps, and every open read the same stretch again"""
        be, gets = self.long_session(False, n=20000)
        self.clocked(be, secs_a_read=3.0)       # 8 reads in CODE_SECONDS
        be._code_last = {}
        last, opens = -1, 0
        while True:
            opens += 1
            title, msgs = be.get_code_session("session_l")
            got = int(msgs[-1][1][1:])
            self.assertGreater(got, last)       # every open goes further
            last = got
            if not be.code_partial:
                break
            self.assertLess(opens, 40)
        self.assertEqual(msgs[-1], ("A", "a19999"))

    def test_an_open_through_lazybackend_reads_to_the_end(self):
        """claude.ai's backend is always behind a LazyBackend, which passed
        reads on but kept what was set: code_progress and code_stop never
        reached the backend, so an open had 25 s, not CODE_LONG, and said
        "too long to read" (27 Nov 2026)"""
        from backends import LazyBackend
        be, gets = self.long_session(False, n=20000)
        self.clocked(be, secs_a_read=30.0)
        be.chat_choice = None
        lazy = LazyBackend(lambda: be, "claude.ai")
        link = FakeLink()
        s = Session(link, lazy)
        s.cmd_open("CODE", "session_l")
        sent = link.sent.decode("latin-1")
        self.assertNotIn("too long to read", sent)
        self.assertIn("steps read", sent)               # the Atari kept waiting
        self.assertIn("a19999", sent)                   # the newest message
        self.assertIsNone(be.code_progress)             # and taken off again
        self.assertIsNone(be.code_stop)

    def test_a_long_read_stopped_by_the_atari_keeps_its_place(self):
        """anything the Atari does during an open (another chat, Reconnect)
        ends the read at once (code_stop); the place is kept, and the next
        open goes on from it to the end"""
        be, gets = self.long_session(False, n=20000)
        self.clocked(be, secs_a_read=30.0)
        be.code_progress = lambda n: None
        asked = []
        be.code_stop = lambda: asked.append(1) or len(asked) > 20
        title, msgs = be.get_code_session("session_l")
        self.assertTrue(be.code_stopped)
        self.assertTrue(be.code_partial)
        stopped_at = int(msgs[-1][1][1:])
        self.assertLess(stopped_at, 19999)
        be.code_stop = None
        del gets[:]
        title, msgs = be.get_code_session("session_l")
        self.assertFalse(be.code_stopped)
        self.assertFalse(be.code_partial)
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertLess(len(gets), (20000 - stopped_at) // 200 + 10)    # from the place kept

    def test_a_long_session_whose_events_carry_uuids(self):
        """claude.ai's events have no "id", only the message's "uuid": 1.54
        then read the session over and over, and the bridge went deaf"""
        for newest_first, desc in ((True, False), (False, False), (False, True)):
            be, gets = self.long_session(newest_first, uuids=True, desc=desc)
            title, msgs = be.get_code_session("session_l")
            self.assertEqual(msgs[-1], ("A", "a4999"), (newest_first, desc))
            self.assertGreaterEqual(len(msgs), 40)
            self.assertEqual(be._code_last, {"session_l": "e4999"})
            if desc:            # the first page, the probe, then newest first
                self.assertLessEqual(len(gets), 4)

    def test_a_session_too_long_to_read_stops_in_time(self):
        """oldest first, no order=desc and more than the time allows: the
        latest messages read so far, and a note that there are more"""
        be, gets = self.long_session(False, n=5000, uuids=True)
        be.CODE_SECONDS = 0
        title, msgs = be.get_code_session("session_l")
        self.assertLess(len(gets), 20)
        self.assertTrue(be.code_partial)

    def clocked(self, be, secs_a_read=1.0):
        """the backend's reads take SECS_A_READ each, on a clock of their own"""
        import backends
        now = [1000.0]
        code = be._code

        def timed(*a, **k):
            now[0] += secs_a_read
            return code(*a, **k)
        be._code = timed
        patch = unittest.mock.patch.object(backends.time, "time", lambda: now[0])
        patch.start()
        self.addCleanup(patch.stop)

    def test_a_session_too_long_to_read_goes_on_where_it_stopped(self):
        """Long Code sessions (31 Oct 2026): served oldest first, they
        ran out of time before their newest messages, each time. Where a
        read got to is remembered, so the next one goes on from there, and
        once at the end, opening the session starts near it"""
        be, gets = self.long_session(False, n=20000, uuids=True)
        self.clocked(be)
        be.CODE_SECONDS = 30
        title, msgs = be.get_code_session("session_l")
        self.assertTrue(be.code_partial)
        self.assertNotEqual(msgs[-1], ("A", "a19999"))
        for _ in range(10):
            title, msgs = be.get_code_session("session_l")
            if not be.code_partial:
                break
        self.assertFalse(be.code_partial)
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertGreaterEqual(len(msgs), 40)
        del gets[:]
        title, msgs = be.get_code_session("session_l")      # again: near the end at once
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertGreaterEqual(len(msgs), 40)
        self.assertLess(len(gets), 20)

    def test_a_long_read_says_how_far_it_got(self):
        """with code_progress, the read may take minutes, saying how far
        it got every few seconds (each line keeps the Atari waiting)"""
        be, gets = self.long_session(False, n=20000, uuids=True)
        self.clocked(be)
        said = []
        be.code_progress = said.append
        title, msgs = be.get_code_session("session_l")
        self.assertFalse(be.code_partial)
        self.assertEqual(msgs[-1], ("A", "a19999"))
        self.assertGreater(len(said), 5)
        self.assertEqual(said, sorted(said))

    def test_a_remembered_place_that_is_gone(self):
        be, gets = self.long_session(False, n=3000, uuids=True)
        be._marks().set("session_l", "no-such-event")
        title, msgs = be.get_code_session("session_l")
        self.assertEqual(msgs[-1], ("A", "a2999"))

    def test_code_over_the_protocol(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"LIST\tCODE")
        lines = link.lines()
        self.assertIn([b"L", b"CODE", b"Code"], lines)
        self.assertIn([b"I", b"session_d1", b"Port the bridge to MicroPython", b"W"], lines)
        link.sent = b""
        s.handle(b"HELLO\t1\t1.8")                     # new chats: Opus 5.5, medium
        s.handle(b"OPEN\tCODE\tsession_d1")             # runs on Sonnet 5.5
        self.assertIn([b"K", b"claude-sonnet-5-5", b"high"], link.lines())   # its default
        s.handle(b"CHOOSE\tclaude-opus-5-5\tmax")         # switch the session
        self.assertEqual(s.be.code["session_d1"]["model"], "claude-opus-5-5")
        link.sent = b""
        s.handle(b"OPEN\tCODE\tsession_d2")              # no model: the new-chat choice
        self.assertIn([b"K", b"claude-opus-5-5", b"medium"], link.lines())
        self.assertIn([b"T", b"Fix the 68000 store-merging crash"], link.lines())
        link.sent = b""
        s.handle(b"SEND\tthanks")
        self.assertIn(b"no session ran", link.sent)
        self.assertNotIn(b"L\tCHATS", link.sent)     # not a new chat
        s.handle(b"RENAME\tCODE\tsession_d2\tStore merging")
        self.assertIn([b"T", b"Store merging"], link.lines())
        link.sent = b""
        s.handle(b"NEW")
        s.handle(b"SEND\thello")                      # back to a normal new chat
        self.assertIn([b"C", b"d5"], link.lines())


class AccountPage(unittest.TestCase):
    def test_usage_bar_and_reset_time(self):
        from datetime import datetime, timezone
        from backends import reset_text, usage_bar
        self.assertEqual(usage_bar(25, 8), "[##------] 25%")
        self.assertEqual(usage_bar(140, 4), "[####] 100%")
        now = datetime(2026, 10, 4, 12, 0, tzinfo=timezone.utc)
        self.assertTrue(reset_text("2026-10-04T14:14:00Z", now).startswith("resets in 2 h 14 min ("))
        self.assertTrue(reset_text("2026-10-07T15:00:00+00:00", now).startswith("resets in 3 d 3 h ("))

    def test_claude_ai_plan_usage_and_account(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "o1"

        def get(path, **params):
            if path == "/account":
                return {"full_name": "Demo User", "email_address": "demo@example.com",
                        "created_at": "2023-03-14T10:00:00Z", "memberships": [
                            {"organization": {"uuid": "o0", "name": "Other"}},
                            {"organization": {"uuid": "o1", "name": "Demo's org",
                                              "capabilities": ["chat", "claude_max"],
                                              "rate_limit_tier": "default_claude_max_20x"}}]}
            if path == "/organizations/o1/usage":
                return {"five_hour": {"utilization": 42.0, "resets_at": "2099-01-01T00:00:00Z"},
                        "seven_day": {"utilization": 10, "resets_at": None},
                        "seven_day_opus": None,
                        "iguana_necktie": {"utilization": 3, "resets_at": "2099-01-01T00:00:00Z"},
                        "extra_usage": {"is_enabled": False, "utilization": None}}
            raise AssertionError(path)
        be._get = get
        page = be.account_report()
        self.assertIn("## Plan\nMax (20x usage)", page)
        self.assertIn("Current session (5 hours)\n  [########------------] 42% used\n  resets in ", page)
        self.assertIn("  resets in ", page)
        self.assertIn("used\n\nCloud session credits", page)
        self.assertIn("\n\nThis week, all models\n  [##------------------] 10% used", page)
        self.assertNotIn("Opus", page)
        self.assertNotIn("guana", page)          # shown under its real name
        self.assertIn("Cloud session credits\n  [#-------------------] 3% used\n  expires in ", page)
        self.assertIn("Name: Demo User", page)
        self.assertIn("Email: demo@example.com", page)
        self.assertIn("Organization: Demo's org", page)
        self.assertIn("Member since: 2023-03-14", page)

    def test_used_up_credit_is_hidden(self):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "o1"
        for usage in ({"iguana_necktie": {"utilization": 100, "resets_at": "2099-01-01T00:00:00Z"}},
                      {"iguana_necktie": {"utilization": 50, "resets_at": "2020-01-01T00:00:00Z"}}):
            be._get = lambda path, usage=usage, **p: (
                {"memberships": []} if path == "/account" else usage)
            self.assertNotIn("Cloud session credits", be.account_report())

    def test_plan_names(self):
        from backends import plan_name
        self.assertEqual(plan_name(["chat", "claude_pro"]), "Pro")
        self.assertEqual(plan_name(["chat"]), "Free")
        self.assertEqual(plan_name(["chat", "claude_max"], "default_claude_max_5x"), "Max (5x usage)")
        self.assertEqual(plan_name(["chat", "raven"]), "Team")
        self.assertEqual(plan_name(["chat", "claude_max"], "default_claude_max_20x"), "Max (20x usage)")
        self.assertEqual(plan_name(["chat"], "default_claude_ai"), "Free")
        # Ultra, however claude.ai says it: the tier, a capability, or both
        # beside an older plan's word kept from before the move
        self.assertEqual(plan_name(["chat", "claude_ultra"]), "Ultra")
        self.assertEqual(plan_name(["chat"], "default_claude_ultra"), "Ultra")
        self.assertEqual(plan_name(["chat", "claude_max", "claude_ultra"], "default_claude_max_20x"), "Ultra")
        self.assertEqual(plan_name(["chat", "claude_max"], "default_claude_ultra"), "Ultra")
        # a plan newer than ClaudeST knows: its own name, not an older plan's
        self.assertEqual(plan_name(["chat", "claude_max"], "default_claude_zenith"), "Zenith")

    def test_account_over_the_protocol(self):
        link = FakeLink()
        Session(link, DemoBackend()).handle(b"ACCOUNT")
        lines = link.lines()
        self.assertIn([b"T", b"Account"], lines)
        self.assertIn([b"M", b"X"], lines)        # no "Info" label
        self.assertIn([b"H", b"Plan"], lines)
        self.assertIn([b"H", b"Usage"], lines)
        self.assertIn([b"H", b"Account"], lines)
        self.assertNotIn([b"M", b"E"], lines)


class LongIds(unittest.TestCase):
    """Artifact ids can be long file paths; the Atari keeps 39 characters."""

    def test_long_artifact_ids_round_trip(self):
        class LongPaths(DemoBackend):
            PATH = "abcdef12:/mnt/user-data/outputs/a_rather_long_report_name.html"

            def list_artifacts(self, progress=None):
                return [("a1", "short one"), (self.PATH, "report")]

            def get_artifact(self, aid):
                if aid != self.PATH:
                    raise RuntimeError("not found: " + aid)
                return "report", "<p>hi</p>"
        link = FakeLink()
        s = Session(link, LongPaths())
        s.handle(b"LIST\tARTIFACTS")
        ids = [l[1] for l in link.lines() if l[0] == b"I"]
        self.assertEqual(ids[0], b"a1")             # short ids are untouched
        self.assertLessEqual(len(ids[1]), 39)
        link.sent = b""
        s.handle(b"OPEN\tARTIFACT\t" + ids[1])
        self.assertIn([b"T", b"report"], link.lines())
        self.assertNotIn([b"M", b"E"], link.lines())


class SavingArtifacts(unittest.TestCase):
    def test_save_and_fetch(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"SAVE\tARTIFACT\ta1")
        self.assertEqual(link.lines(), [[b"F", b"FALCON_M.S"]])
        link.sent = b""
        s.handle(b"FETCH\tARTIFACT\ta1")
        lines = link.lines()
        data = bytes.fromhex("".join(l[1].decode() for l in lines if l[0] == b"D"))
        self.assertTrue(data.startswith(b"; mix two channels\r\n    move.l"))
        self.assertIn([b"G", str(len(data)).encode()], lines)
        for l in lines:
            self.assertLess(len(b"\t".join(l)), 200)

    def test_the_first_piece_says_the_size(self):
        class Big(DemoBackend):
            def artifact_file(self, aid):
                return "BIG.BIN", bytes(range(256)) * 4
        link = FakeLink()
        Session(link, Big()).handle(b"FETCH\tARTIFACT\ta1")
        pieces = [l for l in link.lines() if l[0] == b"D"]
        self.assertEqual(pieces[0][2], b"1024")     # ClaudeST 1.49 takes the memory for it
        self.assertTrue(all(len(l) == 2 for l in pieces[1:]))
        for l in pieces:
            self.assertLess(len(b"\t".join(l)), 200)

    def test_empty_artifact_list_says_so(self):
        class NoArtifacts(DemoBackend):
            last_scan = 40

            def list_artifacts(self, progress=None):
                return []
        link = FakeLink()
        Session(link, NoArtifacts()).handle(b"LIST\tARTIFACTS")
        self.assertIn(b"No artifacts found in your 40 most recent chats.", link.sent)


class ApiBackendActions(unittest.TestCase):
    """Local storage side of the API backend (no network needed)."""

    def test_rename_pin_move_delete(self):
        import tempfile
        from backends import ApiBackend
        be = ApiBackend.__new__(ApiBackend)
        be.dir = tempfile.mkdtemp()
        os.makedirs(os.path.join(be.dir, "chats"))
        be._save_projects([{"id": "retro", "name": "Retro"}])
        be._save({"id": "a" * 32, "title": "First", "project": None, "messages": []})
        be.rename("CHAT", "a" * 32, "Renamed")
        be.set_pinned("CHAT", "a" * 32, True)
        self.assertEqual([c[:3] for c in be.list_chats()], [("a" * 32, "Renamed", True)])
        be.move_chat("a" * 32, "retro")
        self.assertEqual([c[:3] for c in be.project_chats("retro")[1]], [("a" * 32, "Renamed", True)])
        be.archive_project("retro")
        self.assertEqual(be.list_projects(), [])
        be.delete("PROJECT", "retro")
        self.assertIsNone(be._load("a" * 32)["project"])
        be.delete("CHAT", "a" * 32)
        self.assertEqual(be.list_chats(), [])


class Gateway(unittest.TestCase):
    def test_backend_failure_reaches_the_atari_and_retries(self):
        from backends import LazyBackend
        calls = []

        def factory():
            calls.append(1)
            if len(calls) == 1:
                raise RuntimeError("claude.ai refused the session (HTTP 403).")
            return DemoBackend()

        link = FakeLink()
        s = Session(link, LazyBackend(factory, "claude.ai"))
        s.handle(b"HELLO\t1\t1.0")
        self.assertIn([b"M", b"E"], link.lines())
        self.assertIn(b"refused the session", link.sent)
        link.sent = b""
        s.handle(b"HELLO\t1\t1.0")  # e.g. after the key was fixed
        self.assertIn([b"L", b"CHATS", b"Recents"], link.lines())

    def test_write_failure_ends_the_session(self):
        class Dead(FakeLink):
            def write(self, data):
                raise EOFError

        s = Session(Dead(), DemoBackend())
        with self.assertRaises(EOFError):
            s.handle(b"HELLO\t1\t1.0")


class RecordedCodeSession(unittest.TestCase):
    """A claude.ai Code session made from scratch, served as claude.ai serves
    one, through the bridge's own path (Session, LazyBackend,
    ClaudeAiBackend): claude.ai's Code page's address (/v1/code/sessions,
    newest first, a numeric cursor counting back, exclude_types) and the
    older one (/v1/sessions, oldest first, after_id, has_more, before_id
    giving nothing); events in the older form and the newer one
    (internal_anthropic_catchall), and the stream's chatter (decided 27 Nov
    2026, after three Code fixes in two days)"""

    N = 6000

    def events(self):
        out = []
        for i in range(self.N):
            uid = "u%05d" % i
            if i % 50 == 7:         # the stream's chatter, left out on request
                out.append({"created_at": "t", "stream_event": {"uuid": uid}})
                continue
            kind = "user" if i % 10 == 0 else "assistant"
            if i % 10 == 0:
                content = "question %d" % i
            elif i % 10 == 5:
                content = [{"type": "tool_use", "name": "Bash", "input": {"command": "ls"}}]
            else:
                content = [{"type": "text", "text": "answer %d" % i}]
            if i < self.N // 2:     # the older form
                out.append({"id": uid, "data": {"type": kind, "message": {"role": kind, "content": content}}})
            else:                   # the newer form
                out.append({"created_at": "t", kind: {"uuid": uid, "internal_anthropic_catchall": {
                    "message": {"role": kind, "content": content}}}})
        return out

    def backend(self, latest=True):
        from backends import ClaudeAiBackend, event_id, _event_payload
        ev = self.events()
        ids = [event_id(e) for e in ev]
        calls = {"latest": 0, "older": 0}

        class Response:
            def __init__(self, code, body):
                self.status_code, self._body = code, body
                self.content = b"{}"

            def json(self):
                return self._body

        class Http:
            def get(self, url, headers=None, params=(), timeout=None):
                calls["latest"] += 1
                if not latest:
                    return Response(404, {"type": "error"})
                p = dict(params)
                skip = {v for k, v in params if k == "exclude_types"}
                rows = [e for e in at_latest if e["event_type"] not in skip]
                assert p["sort_order"] == "desc"
                hi = int(p.get("cursor", len(rows)))
                lo = max(hi - int(p["limit"]), 0)
                return Response(200, {"data": rows[lo:hi][::-1],
                                      "next_cursor": str(lo) if lo else None, "resume_cursor": str(lo)})

        # the session as claude.ai's Code page's address serves it. Its shape
        # is the one recorded on 27 Nov 2026 from a real answer (field names
        # and types only, no content): every event in one envelope, the kind
        # in event_type, what it carries in payload; and, between the
        # messages, events that are none (the context's use asked and
        # answered, background tasks, a turn's result, notifications, the
        # rate limit, the environment's log)
        OTHERS = [
            ("control_request", {"request": {"subtype": "get_context_usage"}, "request_id": "r"}),
            ("control_response", {"response": {"request_id": "r", "subtype": "success",
                                               "response": {"totalTokens": 1, "maxTokens": 2, "percentage": 50}}}),
            ("system", {"subtype": "background_tasks_changed", "session_id": "s",
                        "tasks": [{"description": "x", "run_id": "r", "task_id": "t", "task_type": "shell"}]}),
            ("result", {"subtype": "success", "is_error": False, "result": "x", "num_turns": 1, "session_id": "s",
                        "usage": {"input_tokens": 1, "output_tokens": 1}, "origin": {"kind": "human"}}),
            ("queued_notification", {"notification": {"content": "x", "notification_id": "n", "origin": "o",
                                                      "priority": "next", "queued_at": "t"}}),
            ("rate_limit_event", {"session_id": "s", "rate_limit_info": {"status": "allowed", "utilization": 0.5}}),
            ("env_manager_log", {"data": {"category": "x", "content": "x", "level": "info", "timestamp": "t"}}),
        ]

        def envelope(kind, payload, seq):
            payload = dict(payload, type=kind, uuid=payload.get("uuid") or "x%d" % seq)
            return {"created_at": "t", "device_attestation_status": "x", "event_id": "e%d" % seq,
                    "event_type": kind, "payload": payload, "sent_by_account_id": None,
                    "sequence_num": str(seq), "source": "x"}

        def served(e, seq):
            kind, inner = _event_payload(e)
            msg = inner.get("message") if isinstance(inner, dict) else None
            if kind == "stream_event" or msg is None:
                return envelope("stream_event", {"uuid": event_id(e)}, seq)
            if kind == "assistant":
                msg = dict(msg, type="message", id="msg", model="m", container=None, context_management=None,
                           diagnostics=None, input_transformations=[], stop_details=None, stop_reason=None,
                           stop_sequence=None, usage={"input_tokens": 1, "output_tokens": 1})
            return envelope(kind, {"uuid": event_id(e), "message": msg, "session_id": "s", "timestamp": "t",
                                   "parent_tool_use_id": None}, seq)

        at_latest = []
        for e in ev:
            if len(at_latest) % 13 == 12:
                kind, payload = OTHERS[len(at_latest) % len(OTHERS)]
                at_latest.append(envelope(kind, payload, len(at_latest)))
            at_latest.append(served(e, len(at_latest)))
        self.latest_rows = at_latest

        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.http, be.org = Http(), "org"

        def code(method, path, body=None, **params):
            if not path.endswith("/events"):
                return {"title": "Recorded"}
            calls["older"] += 1
            if params.get("before_id"):
                return {"data": [], "has_more": False}
            lo = ids.index(params["after_id"]) + 1 if params.get("after_id") else 0
            if params.get("order"):
                lo = 0                      # ignored, as claude.ai does
            page = ev[lo:lo + params["limit"]]
            return {"data": page, "has_more": lo + len(page) < len(ev),
                    "first_id": event_id(page[0]) if page else None, "last_id": event_id(page[-1]) if page else None}
        be._code = code
        be._memory = lambda: {}
        return be, calls

    def open(self, be):
        from backends import LazyBackend
        link = FakeLink()
        Session(link, LazyBackend(lambda: be, "claude.ai")).cmd_open("CODE", "session_r")
        return link.sent.decode("latin-1")

    def test_opens_at_the_newest_messages_from_the_newest_end(self):
        be, calls = self.backend()
        sent = self.open(be)
        self.assertIn("answer %d" % (self.N - 1), sent)
        self.assertNotIn("too long to read", sent)
        self.assertNotIn("stream_event", sent)
        self.assertLessEqual(calls["latest"], 3)        # a page or few, not the whole session
        self.assertEqual(calls["older"], 0)
        self.assertFalse(hasattr(be, "marks") and be.marks.get("session_r"))   # no place kept

    def test_a_session_read_over_several_pages_says_how_far(self):
        """each page of the newest-first read but the last: code_found with
        the messages found and those wanted, which the bridge sends as l
        <found> <wanted> "Reading from claude.ai" for the Atari's bar (16
        Dec 2026); the hook taken off again after an open"""
        import time
        be, calls = self.backend()
        told = []
        be.code_found = lambda n, want: told.append((n, want))
        be._code_latest("session_r", 10 ** 6, 10 ** 6, time.time() + 60)    # wants more than there is: every page
        self.assertEqual(len(told), calls["latest"] - 1)
        self.assertGreater(len(told), 0)
        self.assertEqual([w for _, w in told], [10 ** 6] * len(told))
        self.assertEqual(told, sorted(told))                      # found grows
        be, calls = self.backend()
        self.open(be)
        self.assertIsNone(be.code_found)

    def test_a_session_followed_after_opening_plays_nothing_old_again(self):
        """opened newest first, then followed as it works: only what is new
        comes, though the other address answers from the session's start
        when given one of the newest-first address's ids (3 Dec 2026: a
        working session, once open, played its old messages again)"""
        be, calls = self.backend()
        older = be._code
        def code(method, path, body=None, **params):
            params.pop("after_id", None)        # not honoured: from the start
            return older(method, path, body, **params)
        be._code = code
        be.get_code_session("session_r")
        for k, text in enumerate(("new step one", "new step two")):
            seq = len(self.latest_rows)
            self.latest_rows.append({
                "created_at": "t", "event_id": "e%d" % seq, "event_type": "assistant", "sequence_num": str(seq),
                "payload": {"type": "assistant", "uuid": "new%d" % k, "session_id": "s", "parent_tool_use_id": None,
                            "message": {"role": "assistant", "content": [{"type": "text", "text": text}]}}})
        self.latest_rows.append({"created_at": "t", "event_id": "end", "event_type": "result",
                                 "payload": {"type": "result", "uuid": "end", "subtype": "success"}})
        got = []
        be.code_stop = None
        be.follow_code("session_r", got.append, poll=0)
        self.assertEqual(got, ["new step one\n\nnew step two"])     # one poll, one reply
        # and nothing new: nothing comes, and nothing old
        nothing, after = be._code_since("session_r", "end")
        self.assertEqual((nothing, after), ([], "end"))
        lost, after = be._code_since("session_r", "an id no longer there")
        self.assertEqual((lost, after), ([], "end"))

    def test_without_that_address_the_older_read_still_gets_there(self):
        be, calls = self.backend(latest=False)
        be.code_progress = None
        sent = self.open(be)
        self.assertIn("answer %d" % (self.N - 1), sent)
        self.assertNotIn("too long to read", sent)
        self.assertGreater(calls["older"], 1)

    def test_every_attribute_the_bridge_sets_reaches_the_real_backend(self):
        import re
        from backends import LazyBackend
        src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "claude_bridge.py")).read()
        names = set(re.findall(r"self\.be\.([a-z_]+) *=[^=]", src))
        self.assertTrue(names)
        real = type("Real", (), {})()
        lazy = LazyBackend(lambda: real, "claude.ai")
        for n in sorted(names):
            setattr(lazy, n, n)
            self.assertEqual(getattr(real, n, None), n, n)
            self.assertNotIn(n, vars(lazy))


class LongOpenOverTcp(unittest.TestCase):
    """A Code session read for a long time (up to CODE_LONG): the Atari's
    PINGs are answered meanwhile, and anything else it sends, or a new
    connection, ends the read at once and is served"""

    def setUp(self):
        import threading
        from claude_bridge import TcpLink
        self.walking = threading.Event()
        self.stopped = threading.Event()
        test = self

        class Long(DemoBackend):
            code_progress = code_stop = None
            code_stopped = False

            def get_code_session(self, sid):
                self.code_stopped = False
                test.walking.set()
                end = time.time() + 20
                while time.time() < end:
                    if self.code_stop and self.code_stop():
                        self.code_stopped = True
                        test.stopped.set()
                        break
                    time.sleep(0.05)
                return "Long session", [("U", "q"), ("A", "a")]

        import time
        self.link = TcpLink("127.0.0.1:0", allow=["127.0.0.1"])
        self.port = self.link.srv.getsockname()[1]
        self.session = Session(self.link, Long())
        threading.Thread(target=self.session.run, daemon=True).start()

    def connect(self):
        import socket
        c = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        c.settimeout(5)
        c.sendall(b"HELLO\t1\t2.16\n")
        TcpGateway.read_until(self, c, b"S\tOnline")
        return c

    def test_a_ping_is_answered_and_the_read_goes_on(self):
        c = self.connect()
        c.sendall(b"OPEN\tCODE\tsession_x\n")
        self.assertTrue(self.walking.wait(5))
        c.sendall(b"PING\n")
        self.assertIn(b"p\n", TcpGateway.read_until(self, c, b"p\n"))
        self.assertFalse(self.stopped.is_set())
        c.close()

    def test_another_command_ends_the_read_and_is_served(self):
        c = self.connect()
        c.sendall(b"OPEN\tCODE\tsession_x\n")
        self.assertTrue(self.walking.wait(5))
        c.sendall(b"LIST\tCHATS\n")
        got = TcpGateway.read_until(self, c, b"L\tCHATS")
        self.assertTrue(self.stopped.is_set())
        self.assertIn(b"L\tCHATS", got)
        self.assertNotIn(b"T\tLong session", got)      # the stopped session is not shown
        c.close()

    def test_a_reconnect_is_served_at_once(self):
        c = self.connect()
        c.sendall(b"OPEN\tCODE\tsession_x\n")
        self.assertTrue(self.walking.wait(5))
        d = self.connect()          # served well before the read's 20 s
        self.assertTrue(self.stopped.is_set())
        d.close()
        c.close()


class TcpGateway(unittest.TestCase):
    """The --tcp link as ClaudeST uses it over STinG."""

    def setUp(self):
        import threading
        from claude_bridge import TcpLink
        self.link = TcpLink("127.0.0.1:0", allow=["127.0.0.1"])
        self.port = self.link.srv.getsockname()[1]
        self.session = Session(self.link, DemoBackend())
        threading.Thread(target=self.session.run, daemon=True).start()

    def connect(self):
        import socket
        c = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        c.settimeout(5)
        return c

    def read_until(self, c, marker):
        data = b""
        while marker not in data:
            chunk = c.recv(4096)
            if not chunk:
                break
            data += chunk
        return data

    def test_hello_over_tcp(self):
        c = self.connect()
        c.sendall(b"HELLO\t1\t1.0\n")
        self.assertIn(b"L\tCHATS\tRecents", self.read_until(c, b"S\tOnline"))
        c.close()

    def test_reconnect_replaces_stale_connection(self):
        old = self.connect()
        old.sendall(b"HELLO\t1\t1.0\n")
        self.read_until(old, b"S\tOnline")
        new = self.connect()  # e.g. the Atari rebooted; old socket never closed
        new.sendall(b"HELLO\t1\t1.0\n")
        self.assertIn(b"S\tOnline", self.read_until(new, b"S\tOnline"))
        old.close()
        new.close()

    def test_allow_list(self):
        from claude_bridge import TcpLink
        link = TcpLink("127.0.0.1:0", allow=["192.168.1.60"])
        import socket
        import threading
        t = threading.Thread(target=link._accept, daemon=True)
        t.start()
        c = socket.create_connection(("127.0.0.1", link.srv.getsockname()[1]), timeout=5)
        t.join(5)
        self.assertIsNone(link.conn)
        c.settimeout(5)
        self.assertEqual(c.recv(10), b"")  # closed on us
        c.close()

    def test_no_allow_list_takes_private_addresses_only(self):
        from claude_bridge import TcpLink

        class FakeConn:
            closed = False

            def setsockopt(self, *a):
                pass

            def close(self):
                self.closed = True

        class FakeServer:
            def accept(self):
                return self.next

        link = TcpLink("127.0.0.1:0")
        link.srv.close()
        link.srv = FakeServer()
        for addr, accepted in (("8.8.8.8", False), ("192.168.1.60", True),
                               ("10.0.0.5", True), ("127.0.0.1", True)):
            conn = FakeConn()
            link.srv.next = (conn, (addr, 1234))
            link.conn = None
            link._accept()
            self.assertEqual(link.conn is conn, accepted, addr)
            self.assertEqual(conn.closed, not accepted, addr)


class ClaudeAiParsing(unittest.TestCase):
    """The claude.ai backend can't be exercised offline, but its parsing can."""

    CONV = {
        "uuid": "c0ffee00-0000-0000-0000-000000000000",
        "name": "Snake game",
        "current_leaf_message_uuid": "m3",
        "chat_messages": [
            {"uuid": "m1", "sender": "human", "parent_message_uuid": "root",
             "content": [{"type": "text", "text": "make snake"}]},
            {"uuid": "m2", "sender": "assistant", "parent_message_uuid": "m1",
             "content": [{"type": "text", "text": "Here you go."},
                         {"type": "tool_use", "name": "artifacts",
                          "input": {"id": "snake", "command": "create", "title": "Snake",
                                    "content": "let x = 1;"}}]},
            {"uuid": "m2b", "sender": "assistant", "parent_message_uuid": "m1",
             "content": [{"type": "text", "text": "an abandoned branch"}]},
            {"uuid": "m3", "sender": "human", "parent_message_uuid": "m2",
             "content": [{"type": "text", "text": "thanks"}]},
        ],
    }

    def test_branch_and_artifacts(self):
        from backends import ClaudeAiBackend, _text_of
        branch = ClaudeAiBackend._current_branch(self.CONV)
        self.assertEqual([m["uuid"] for m in branch], ["m1", "m2", "m3"])
        self.assertIn("[Artifact: Snake", _text_of(branch[1]))

        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be._artifacts = {}
        be._harvest_artifacts(self.CONV)
        conv = dict(self.CONV, chat_messages=[{"content": [
            {"type": "tool_use", "name": "artifacts",
             "input": {"id": "snake", "command": "update", "old_str": "1", "new_str": "2"}}]}])
        be._harvest_artifacts(conv)
        (key, art), = be._artifacts.items()
        self.assertEqual(art["title"], "Snake")
        self.assertEqual(art["content"], "let x = 2;")


if __name__ == "__main__":
    unittest.main()


class Attachments(unittest.TestCase):
    """Files attached on the Atari: ATTACH <name> <size>, ADATA <hex>...,
    AEND, then the next SEND carries them."""
    PNG = b"\x89PNG\r\n\x1a\n" + bytes(range(40))

    def attach(self, s, name, data, size=None):
        s.handle(b"ATTACH\t" + name + b"\t" + str(len(data) if size is None else size).encode())
        for i in range(0, len(data), 7):
            s.handle(b"ADATA\t" + data[i:i + 7].hex().upper().encode())
        s.handle(b"AEND")

    def test_kinds(self):
        from backends import Attachment
        self.assertEqual(Attachment("A.PNG", self.PNG).mime, "image/png")
        self.assertEqual(Attachment("A.JPG", b"\xff\xd8\xff\xe0rest").mime, "image/jpeg")
        self.assertEqual(Attachment("A.PDF", b"%PDF-1.4\n\x00\x01").mime, "application/pdf")
        t = Attachment("READ.ME", b"Line one\r\nZ\x81rich\r\n")
        self.assertEqual((t.mime, t.text), ("text/plain", "Line one\nZ\u00fcrich\n"))
        self.assertEqual(Attachment("A.WEB", b"RIFF\0\0\0\0WEBPVP8 ").mime, "image/webp")
        prg = Attachment("GAME.PRG", b"\x60\x1a\x00\x00\x01\x02")     # any file goes
        self.assertEqual((prg.mime, prg.native, prg.text), ("application/octet-stream", False, None))
        self.assertEqual(Attachment("A.ZIP", b"PK\x03\x04\x00\x00").mime, "application/zip")
        self.assertIn("GAME.PRG (6 bytes, application/octet-stream), in base64:\n```\nYBoAAAEC\n```",
                      prg.as_text())

    def test_text_files_go_into_the_message(self):
        from backends import Attachment, with_text_files
        text, rest = with_text_files("look", [Attachment("A.C", b"int x;\n"), Attachment("A.PNG", self.PNG)])
        self.assertEqual(text, "look\n\nA.C:\n```\nint x;\n```")
        self.assertEqual([f.name for f in rest], ["A.PNG"])
        self.assertEqual(rest[0].block()["source"]["media_type"], "image/png")

    def test_over_the_protocol(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        self.attach(s, b"NOTES.TXT", b"remember the milk\r\n")
        self.attach(s, b"PIC.PNG", self.PNG)
        self.assertIn([b"N", b"Attached PIC.PNG"], link.lines())
        link.sent = b""
        s.handle(b"SEND")                       # files alone are a message
        lines = link.lines()
        self.assertIn([b"g", b"Attached NOTES.TXT"], lines)
        said = b"".join(l[1] for l in lines if l[0] == b"P")
        self.assertIn(b"Got NOTES.TXT, PIC.PNG", said)
        self.assertEqual(s.files, [])           # gone with the message
        link.sent = b""
        s.handle(b"SEND\thello")
        self.assertNotIn(b"Got", link.sent)

    def test_any_file_goes(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        self.attach(s, b"GAME.PRG", b"\x60\x1a\x00\x00\x01\x02")
        self.assertEqual([f.name for f in s.files], ["GAME.PRG"])
        self.assertNotIn(b"\na\t", b"\n" + link.sent)

    def test_cut_short(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        self.attach(s, b"NOTES.TXT", b"short", size=99)
        lines = link.lines()
        self.assertIn([b"a", b"NOTES.TXT"], lines)
        self.assertEqual(sum(1 for l in lines if l[0] == b"A"), 1)
        self.assertEqual(s.files, [])

    def test_detach(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        self.attach(s, b"A.TXT", b"one")
        self.attach(s, b"B.TXT", b"two")
        link.sent = b""
        s.handle(b"DETACH\tB.TXT")
        self.assertEqual([f.name for f in s.files], ["A.TXT"])
        self.assertIn([b"a", b"B.TXT"], link.lines())

    def test_unattach(self):
        s = Session(FakeLink(), DemoBackend())
        self.attach(s, b"NOTES.TXT", b"text")
        s.handle(b"UNATTACH")
        self.assertEqual(s.files, [])

    def test_claude_ai_body(self):
        from backends import Attachment, ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org, be.model, be.effort = "o1", "default", ""
        be._conversation = lambda cid: {"current_leaf_message_uuid": "m1", "name": "Chat"}
        be._upload = lambda f, chat: "file-" + f.name
        sent = []

        class R:
            status_code = 200

            def iter_lines(self):
                return iter([b'data: {"type": "completion", "completion": "Hi"}'])

        be._post = lambda path, body, **kw: (sent.append(body), R())[1]
        be.send("c1", None, "see", lambda d: None,
                files=[Attachment("A.TXT", b"abc"), Attachment("P.PNG", self.PNG),
                       Attachment("G.PRG", b"\x60\x1a\0")])
        self.assertEqual(sent[0]["files"], ["file-P.PNG", "file-G.PRG"])
        self.assertEqual(sent[0]["attachments"], [{"file_name": "A.TXT", "file_type": "text/plain",
                                                   "file_size": 3, "extracted_content": "abc"}])

    def test_upload_falls_back_to_the_chats_computer(self):
        from backends import Attachment, ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org, be.impersonating = "o1", False
        urls = []

        class R:
            def __init__(self, code, data):
                self.status_code, self._d, self.content, self.text = code, data, b"x", "{}"

            def json(self):
                return self._d

        def post(url, **kw):
            urls.append(url)
            return R(415, {}) if url.endswith("/upload") else R(200, {"file_uuid": "f1"})
        be.http = type("H", (), {"post": staticmethod(post)})()
        self.assertEqual(be._upload(Attachment("G.PRG", b"\x60\x1a\0"), "c1"), "f1")
        self.assertEqual(urls, ["https://claude.ai/api/o1/upload",
                                "https://claude.ai/api/organizations/o1/conversations/c1/wiggle/upload-file"])

    def test_a_working_reply_never_holds_up_the_atari(self):
        """a Code reply can run for many minutes; whatever the Atari asks
        meanwhile (another session, a message, a new connection after
        ClaudeST was quit) stops following it at once, and the Atari's line
        is served next (2 Dec 2026: Sending... and Loading... never ended)"""
        be, calls = CodeSessions().backend()
        be.get_code_session("session_b")
        link = FakeLink()
        s = Session(link, be)
        s.chat_id, s.chat_kind = "session_b", "CODE"
        link.buf = b"OPEN\tCODE\tsession_a\n"     # sent while Claude works
        start = time.time()
        s.handle(b"SEND\tand the tests?")
        self.assertLess(time.time() - start, 1)
        self.assertFalse(be.code_stopped)       # the next OPEN is read in full
        self.assertIsNone(be.code_stop)
        self.assertIn([b"Y", b"0"], link.lines())
        self.assertNotIn(b"hasn't answered", link.sent)
        self.assertEqual(link.buf, b"OPEN\tCODE\tsession_a\n")   # left for the loop to serve
        # the message itself went to claude.ai
        self.assertEqual(len([c for c in calls if c[0] == "post"]), 1)
        # and the session asked for meanwhile opens (the demo's reads don't clear code_stopped)
        link.sent, link.buf = b"", b""
        s.handle(b"OPEN\tCODE\tsession_a")
        self.assertIn([b"C", b"session_a"], link.lines())

    def test_a_long_chat_sends_its_last_fourteen(self):
        """14 sent to the Atari, and 20 messages' worth read from claude.ai
        for a Code session (halved and back again, decided 3 Dec 2026)"""
        import inspect
        import claude_bridge
        from backends import ClaudeAiBackend, DemoBackend
        self.assertEqual(claude_bridge.HISTORY_MESSAGES, 14)
        self.assertEqual(inspect.signature(ClaudeAiBackend._code_events).parameters["want"].default, 20)
        be = DemoBackend()
        cid = be.list_chats()[0][0]
        be.get_chat = lambda chat_id: ("Long", [("U" if i % 2 == 0 else "A", "m%02d" % i) for i in range(30)])
        link = FakeLink()
        Session(link, be).handle(("OPEN\tCHAT\t%s" % cid).encode())
        self.assertIn(b"16 earlier messages are not shown.", link.sent)
        self.assertNotIn(b"m15", link.sent)
        self.assertIn(b"m16", link.sent)
        self.assertIn(b"m29", link.sent)

    def test_a_chat_coming_in_stops_for_the_next(self):
        """another chat clicked while one comes in: the rest of the first is
        not sent, and the Atari's line is served next (2 Dec 2026)"""
        from backends import DemoBackend
        be = DemoBackend()
        cid = be.list_chats()[0][0]
        be.get_chat = lambda chat_id: ("Long", [("U", "q%d" % i) if i % 2 == 0 else ("A", "a%d" % i)
                                                for i in range(30)])
        link = FakeLink()
        s = Session(link, be)
        sent = []
        orig = s.message
        def message(role, body):
            sent.append(body)
            if len(sent) == 3:
                link.buf = b"OPEN\tCHAT\tother\n"     # clicked meanwhile
            orig(role, body)
        s.message = message
        s.handle(("OPEN\tCHAT\t%s" % cid).encode())
        self.assertEqual(len(sent), 3)
        self.assertNotIn(b"a29", link.sent)
        self.assertIn(b"S", [l[0] for l in link.lines()[-3:]])     # the command's end, as always
        self.assertEqual(link.buf, b"OPEN\tCHAT\tother\n")

    def test_a_session_still_at_work_is_followed_when_opened(self):
        be, calls = CodeSessions().backend()
        followed = []
        be.follow_code = lambda sid, on_delta, **kw: (followed.append(sid), on_delta("Still on it."))[1]
        link = FakeLink()
        s = Session(link, be)
        s.flags_sent["session_b"] = "W"
        s.handle(b"OPEN\tCODE\tsession_b")
        self.assertEqual(followed, ["session_b"])
        lines = link.lines()
        self.assertIn([b"Y", b"1"], lines)
        self.assertIn(b"Still on it.", link.sent)
        self.assertIn([b"Y", b"0"], lines)
        link.sent = b""
        s.flags_sent["session_b"] = ""            # done: opened, not followed
        s.handle(b"OPEN\tCODE\tsession_b")
        self.assertEqual(followed, ["session_b"])
        self.assertNotIn([b"Y", b"1"], link.lines())

    def test_following_stops_on_the_atari_alone(self):
        be, _ = CodeSessions().backend()
        asks = iter([False, False, True])
        be.code_stop = lambda: next(asks)
        start = time.time()
        self.assertTrue(be._nap(5))
        self.assertLess(time.time() - start, 1)
        be.code_stop = None
        self.assertFalse(be._nap(0))

    def test_code_session_blocks(self):
        from backends import Attachment
        be, calls = CodeSessions().backend()
        be.send_code("session_b", "what is this?", lambda d: None, poll=0,
                     files=[Attachment("A.TXT", b"abc"), Attachment("P.PNG", self.PNG),
                            Attachment("G.PRG", b"\x60\x1a\0")])
        content = [c for c in calls if c[0] == "post"][0][2]["json"]["events"][0]["message"]["content"]
        self.assertEqual(content[0], {"type": "text", "text": "what is this?\n\nA.TXT:\n```\nabc\n```\n\n"
                                      "G.PRG (3 bytes, application/octet-stream), in base64:\n```\nYBoA\n```"})
        self.assertEqual(content[1]["type"], "image")

    def test_history_shows_files(self):
        from backends import _attached
        self.assertEqual(_attached({"attachments": [{"file_name": "A.TXT"}], "files": [{"file_name": "P.PNG"}]}),
                         "\n\n\x01Attached A.TXT\n\n\x01Attached P.PNG")


class CodeColours(unittest.TestCase):
    """ClaudeST 1.41 on shows code blocks (c lines) in blue and inline
    code (between \\x14 marks) in red; older ones get plain text."""

    def test_inline_code(self):
        ops = format_text("Run `pure-pw mkdb` and **save** `a*b*c`.\n", styles=True)
        self.assertEqual(ops[0], ("P", "Run \x14pure-pw mkdb\x14 and save \x14a*b*c\x14."))
        self.assertEqual(to_atari("\x14x\x14"), b"\x14x\x14")
        self.assertEqual(format_text("Run `x`.\n")[0], ("P", "Run `x`."))     # older ClaudeST

    def test_code_block(self):
        ops = format_text("Start it\n```bash\nlsof -i UDP:16384\n```\nDone\n", styles=True)
        self.assertEqual(ops, [("P", "Start it"), ("B",), ("P", "[bash]"), ("B",),
                               ("c", "  lsof -i UDP:16384"), ("P", "[end]"), ("B",),
                               ("P", "Done"), ("B",)])

    def test_streamed_inline_code_waits_for_its_end(self):
        f = Formatter(styles=True)
        got = f.feed("Use the `pure-")
        self.assertEqual(got, [("P", "Use the ")])
        got = f.feed("ftpd` server\n")
        self.assertEqual(got[0], ("P", "\x14pure-ftpd\x14 server"))

    def test_by_version(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"HELLO\t1\t1.40")
        self.assertFalse(s.styles)
        s.handle(b"HELLO\t1\t1.41")
        self.assertTrue(s.styles)
        link.sent = b""
        s.message("A", "see `x`\n```\ny\n```")
        self.assertIn(b"P\tsee \x14x\x14\n", link.sent)
        self.assertIn(b"c\t  y\n", link.sent)


class KeepingUpToDate(unittest.TestCase):
    """With the window left open: PING is answered, and every 5 minutes the
    usage and whether claude.ai answers are checked."""

    def session(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"HELLO\t1\t1.42")
        return link, s

    def test_hello_says_it_answers_pings(self):
        link, s = self.session()
        self.assertEqual(link.lines()[0], [b"p"])
        link.sent = b""
        s.handle(b"PING")
        self.assertEqual(link.lines(), [[b"p"]])

    def test_idle_checks_usage_every_5_minutes(self):
        link, s = self.session()
        link.sent = b""
        s.idle()
        self.assertEqual(link.sent, b"")           # just checked at HELLO
        s._usage_at -= Session.IDLE_CHECK_EVERY
        s.idle()
        self.assertEqual([l[0] for l in link.lines()], [b"u"])      # status unchanged: no S

    def test_idle_reports_claude_ai_gone_and_back(self):
        link, s = self.session()
        asked = []

        def down(timeout=60):
            asked.append(timeout)
            raise RuntimeError("timed out")
        s.be.session_usage, up = down, s.be.session_usage
        s._usage_at -= Session.IDLE_CHECK_EVERY
        link.sent = b""
        s.idle()
        self.assertEqual(link.lines(), [[b"S", b"claude.ai silent"]])
        self.assertEqual(asked, [Session.IDLE_TIMEOUT])
        s.be.session_usage = lambda timeout=60: (_ for _ in ()).throw(
            RuntimeError("claude.ai refused the session (HTTP 401)."))
        s._usage_at -= Session.IDLE_CHECK_EVERY
        link.sent = b""
        s.idle()
        self.assertEqual(link.lines(), [[b"S", b"Not signed in to claude.ai"]])
        s.be.session_usage = up
        s._usage_at -= Session.IDLE_CHECK_EVERY
        link.sent = b""
        s.idle()
        self.assertEqual([l[:2] for l in link.lines()], [[b"S", b"Online: demo"], [b"u", link.lines()[1][1]]])

    def test_no_checks_before_hello(self):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.idle()
        self.assertEqual(link.sent, b"")

    def test_no_checks_for_a_quiet_or_closed_atari(self):
        link, s = self.session()
        s._usage_at -= Session.IDLE_CHECK_EVERY
        s._heard_at -= Session.IDLE_LISTENING        # switched off without BYE
        link.sent = b""
        s.idle()
        self.assertEqual(link.sent, b"")
        s.handle(b"BYE")
        s._usage_at -= Session.IDLE_CHECK_EVERY
        s.idle()
        self.assertEqual(link.sent, b"")


class ChatFiles(unittest.TestCase):
    """A chat's files, those you attached and those Claude made: an f line
    each for ClaudeST 2.25 on (a grey line before), saved by SAVE FILE and
    FETCH FILE (decided 9 Dec 2026)."""

    def open_d2(self, version):
        link = FakeLink()
        s = Session(link, DemoBackend())
        s.handle(b"HELLO\t1\t" + version)
        link.sent = b""
        s.handle(b"OPEN\tCHAT\td2")
        return s, link

    def test_a_new_claudest_gets_the_files_by_id(self):
        s, link = self.open_d2(b"2.25")
        files = [l for l in link.lines() if l[0] == b"f"]
        self.assertEqual([l[2] for l in files],
                         [b"Attached LOOP.LST", b"File loop_fast.lst", b"File timing.png"])
        self.assertTrue(all(len(l[1]) <= 39 for l in files))
        self.assertNotIn(b"Attached LOOP.LST", [l[1] for l in link.lines() if l[0] == b"g"])

    def test_an_older_claudest_sees_them_grey_as_before(self):
        s, link = self.open_d2(b"2.24")
        self.assertFalse([l for l in link.lines() if l[0] == b"f"])
        self.assertIn([b"g", b"Attached LOOP.LST"], link.lines())

    def test_save_and_fetch_a_text_file(self):
        s, link = self.open_d2(b"2.25")
        fid = [l for l in link.lines() if l[0] == b"f"][1][1]
        link.sent = b""
        s.handle(b"SAVE\tFILE\t" + fid)
        self.assertEqual(link.lines(), [[b"F", b"LOOP_FAS.LST"]])
        link.sent = b""
        s.handle(b"FETCH\tFILE\t" + fid)
        lines = link.lines()
        data = bytes.fromhex("".join(l[1].decode() for l in lines if l[0] == b"D"))
        self.assertEqual(data, b"FOR i%=1 TO 1000\r\n  PLOT i%,100\r\nNEXT i%\r\n")
        self.assertIn([b"G", str(len(data)).encode()], lines)

    def test_a_binary_file_reaches_the_atari_unchanged(self):
        s, link = self.open_d2(b"2.25")
        fid = [l for l in link.lines() if l[0] == b"f"][2][1]
        link.sent = b""
        s.handle(b"FETCH\tFILE\t" + fid)
        data = bytes.fromhex("".join(l[1].decode() for l in link.lines() if l[0] == b"D"))
        self.assertEqual(data, b"\x89PNG\r\n\x1a\n" + bytes(range(256)))

    def test_an_unknown_file_says_so(self):
        s, link = self.open_d2(b"2.25")
        link.sent = b""
        s.handle(b"SAVE\tFILE\tFnothing")
        self.assertIn(b"open the chat again", link.sent)

    def test_the_formatter_takes_a_file_line(self):
        self.assertEqual(format_text("Here:\n\n\x02F1\tFile a.py"),
                         [("P", "Here:"), ("B",), ("P", ""), ("B",), ("f", "F1", "File a.py")])

    def claudeai(self, responses):
        from backends import ClaudeAiBackend
        be = ClaudeAiBackend.__new__(ClaudeAiBackend)
        be.org = "org"
        asked = []

        class Resp:
            def __init__(self, code, content=b""):
                self.status_code, self.content = code, content

        def get(url, timeout=0):
            asked.append(url)
            for part, r in responses:
                if part in url:
                    return Resp(*r)
            return Resp(404)
        be.http = type("H", (), {"get": lambda self, url, timeout=0: get(url, timeout)})()
        return be, asked

    def test_claudeai_finds_attached_and_made_files(self):
        be, asked = self.claudeai([("/files/u1/document", (200, b"%PDF-1.4"))])
        user = {"sender": "human", "attachments": [{"file_name": "notes.txt", "extracted_content": "hi\nthere"}],
                "files_v2": [{"file_name": "spec.pdf", "file_uuid": "u1",
                              "document_asset": {"url": "/api/org/files/u1/document"}}]}
        claude = {"sender": "assistant", "content": [
            {"type": "text", "text": "[Your letter](computer:///mnt/user-data/outputs/Cover%20Letter.docx)"},
            {"type": "tool_use", "name": "present_files",
             "input": {"filepaths": ["/mnt/user-data/outputs/chart.png"]}}]}
        text = be._files_of("c1", user) + be._files_of("c1", claude)
        labels = [l.split("\t")[1].strip() for l in text.split("\x02")[1:]]
        self.assertEqual(labels, ["Attached notes.txt", "Attached spec.pdf",
                                  "File Cover Letter.docx", "File chart.png"])
        ids = [l.split("\t")[0] for l in text.split("\x02")[1:]]
        self.assertEqual(be.chat_file(ids[0]), ("NOTES.TXT", "hi\nthere"))
        self.assertEqual(be.chat_file(ids[1]), ("SPEC.PDF", b"%PDF-1.4"))
        self.assertEqual(asked, ["https://claude.ai/api/org/files/u1/document"])

    def test_claudeai_a_made_file_from_the_chats_file_store(self):
        be, asked = self.claudeai([("wiggle/download-file", (200, b"PK\x03\x04"))])
        text = be._files_of("c1", {"sender": "assistant", "content": [
            {"type": "text", "text": "[x](computer:///mnt/user-data/outputs/a.docx)"}]})
        fid = text.split("\x02")[1].split("\t")[0]
        self.assertEqual(be.chat_file(fid), ("A.DOC", b"PK\x03\x04"))
        self.assertIn("path=%2Fmnt%2Fuser-data%2Foutputs%2Fa.docx", asked[0])

    def test_claudeai_says_what_it_tried(self):
        be, asked = self.claudeai([])
        text = be._files_of("c1", {"sender": "human", "files_v2": [
            {"file_name": "p.png", "file_uuid": "u2", "preview_asset": {"url": "/api/org/files/u2/preview"}}]})
        fid = text.split("\x02")[1].split("\t")[0]
        with self.assertRaises(RuntimeError) as e:
            be.chat_file(fid)
        self.assertNotIn("p.png", str(e.exception))     # the log takes it too (guideline 7.3)
        self.assertIn("HTTP 404", str(e.exception))
        self.assertIn("not in the chat's file store", str(e.exception))

    def test_claudeai_never_sends_the_key_to_another_host(self):
        be, asked = self.claudeai([("", (200, b"x"))])
        text = be._files_of("c1", {"sender": "human", "files_v2": [
            {"file_name": "a.png", "file_uuid": "u3",
             "document_asset": {"url": "http://claude.ai/api/org/files/u3/document"},
             "preview_asset": {"url": "https://other.example/api/org/files/u3/preview"},
             "preview_url": "//other.example/p"}]})
        fid = text.split("\x02")[1].split("\t")[0]
        be._download = lambda a: (_ for _ in ()).throw(RuntimeError("no"))
        with self.assertRaises(RuntimeError) as e:
            be.chat_file(fid)
        self.assertEqual(asked, [])          # the session key went nowhere
        self.assertEqual(str(e.exception).count("not claude.ai's"), 3)

    def test_claudeai_a_failed_download_names_no_file(self):
        be, asked = self.claudeai([])
        with self.assertRaises(RuntimeError) as e:
            be._download({"conv": "c1", "path": "/mnt/user-data/outputs/secret plan.docx"})
        self.assertNotIn("secret", str(e.exception))
        self.assertIn("HTTP 404", str(e.exception))


class SessionFiles(unittest.TestCase):
    """A session's files (decided 10 Dec 2026), in moved chats and Claude
    Code sessions: those you attached, from the session's record, byte for
    byte; and those Claude Code wrote, "as written". Nothing fetched."""

    def setUp(self):
        from backends import Backend
        self.be = Backend.__new__(Backend)

    def files(self, text):
        import backends
        return [l.split("\t")[1].split("\n")[0] for l in text.split(backends.FILE)[1:]]

    def ids(self, text):
        import backends
        return [l.split("\t")[0] for l in text.split(backends.FILE)[1:]]

    def run_events(self, ev):
        from backends import code_messages
        return code_messages(ev, self.be._file_line, "s1")

    def test_a_picture_and_a_pdf_byte_for_byte(self):
        import base64
        png = b"\x89PNG\r\n\x1a\n" + bytes(range(200))
        ev = [{"id": "u1", "type": "user", "message": {"content": [
            {"type": "text", "text": "Look at these"},
            {"type": "image", "source": {"type": "base64", "media_type": "image/png",
                                         "data": base64.b64encode(png).decode()}},
            {"type": "document", "source": {"type": "base64", "media_type": "application/pdf",
                                            "data": base64.b64encode(b"%PDF-1.4 x").decode()}},
            {"type": "image", "source": {"type": "url", "url": "http://192.168.1.2/x.png"}}]}}]
        out = self.run_events(ev)
        self.assertEqual(out[0][0], "U")
        self.assertTrue(out[0][1].startswith("Look at these"))
        self.assertEqual(self.files(out[0][1]), ["Attached picture 1.png", "Attached document 1.pdf"])
        a, b = self.ids(out[0][1])
        self.assertEqual(self.be.chat_file(a), ("PICTURE1.PNG", png))
        self.assertEqual(self.be.chat_file(b)[1], b"%PDF-1.4 x")

    def test_files_claudest_wrote_into_the_text(self):
        from backends import Attachment, with_text_files
        prog = bytes([0x60, 0x1a, 0, 0, 0, 0x10]) + bytes(300)
        text, _ = with_text_files("Here they are", [Attachment("LOOP.LST", b"FOR i=1 TO 9\r\nNEXT i\r\n"),
                                                    Attachment("GAME.PRG", prog)])
        out = self.run_events([{"id": "u2", "type": "user", "message": {"content": text}}])
        self.assertEqual(self.files(out[0][1]), ["Attached LOOP.LST", "Attached GAME.PRG"])
        a, b = self.ids(out[0][1])
        self.assertEqual(self.be.chat_file(a), ("LOOP.LST", "FOR i=1 TO 9\nNEXT i\n"))
        self.assertEqual(self.be.chat_file(b), ("GAME.PRG", prog))
        self.assertIn("FOR i=1 TO 9", out[0][1])                # (the text shown as before)

    def test_a_fenced_block_inside_a_text_file_and_a_name_with_spaces(self):
        """a body ends at the last fence before the next file or the end,
        not at a fence inside it; a long name may have spaces (ClaudeST's
        review)"""
        from backends import Attachment, with_text_files
        md = "# Notes\r\n\r\n```\r\nprint(1)\r\n```\r\n\r\nThe end.\r\n"
        text, _ = with_text_files("Two files", [Attachment("My notes.md", md.encode()),
                                                Attachment("LOOP.LST", b"NEXT i\r\n")])
        text += "\n\nThanks"
        out = self.run_events([{"id": "u5", "type": "user", "message": {"content": text}}])
        self.assertEqual(self.files(out[0][1]), ["Attached My notes.md", "Attached LOOP.LST"])
        a, b = self.ids(out[0][1])
        self.assertEqual(self.be.chat_file(a)[1], md.replace("\r\n", "\n"))
        self.assertEqual(self.be.chat_file(b)[1], "NEXT i\n")

    def test_text_counted_in_the_64_mb(self):
        self.be.DATA_MAX = 1000
        first = self.be._file_line("File a.py (as written)", "k1", name="a.py", text="x" * 600).split("\t")[0][3:]
        second = self.be._file_line("File a.py (as written)", "k2", name="a.py", text="\u00e9" * 300)
        second = second.split("\t")[0][3:]
        with self.assertRaises(RuntimeError):
            self.be.chat_file(first)            # the oldest dropped: 600 + 600 bytes of UTF-8
        self.assertEqual(self.be.chat_file(second)[1], "\u00e9" * 300)

    def test_a_wrong_length_and_a_users_own_code(self):
        import base64
        b64 = base64.b64encode(b"abc").decode()
        text = ("Some code:\n```\nprint(1)\n```\n\nX.BIN (9 bytes, application/octet-stream), in base64:\n```\n%s\n```"
                % b64)
        out = self.run_events([{"id": "u3", "type": "user", "message": {"content": text}}])
        self.assertEqual(self.files(out[0][1]), [])

    def test_written_files(self):
        ev = [{"id": "a1", "type": "assistant", "message": {"content": [
                {"type": "text", "text": "Writing it."},
                {"type": "tool_use", "name": "Write", "input": {"file_path": "/w/a.py", "content": "print(1)\n"}},
                {"type": "tool_use", "name": "Edit", "input": {"file_path": "/w/a.py", "old_string": "1",
                                                               "new_string": "2"}}]}},
              {"id": "a2", "type": "assistant", "message": {"content": [
                {"type": "tool_use", "name": "Write", "input": {"file_path": "/w/a.py", "content": "print(3)\n"}},
                {"type": "tool_use", "name": "create_file", "input": {"path": "/out/n.md", "file_text": "# N"}}]}}]
        out = self.run_events(ev)
        self.assertEqual(len(out), 1)
        self.assertEqual(self.files(out[0][1]), ["File a.py (as written)", "File a.py (as written)",
                                                 "File n.md (as written)"])
        ids = self.ids(out[0][1])
        self.assertEqual(len(set(ids)), 3)
        self.assertEqual(self.be.chat_file(ids[0])[1], "print(1)\n")
        self.assertEqual(self.be.chat_file(ids[1])[1], "print(3)\n")
        self.assertEqual(self.be.chat_file(ids[2])[1], "# N")

    def test_without_a_callback_as_before(self):
        from backends import code_messages
        ev = [{"id": "a1", "type": "assistant", "message": {"content": [
            {"type": "tool_use", "name": "Write", "input": {"file_path": "/w/a.py", "content": "x"}}]}}]
        self.assertEqual(code_messages(ev), [("A", "\x01" + __import__("backends").tool_summary(
            ev[0]["message"]["content"]))])

    def test_pictures_held_at_most_64_mb(self):
        self.be.DATA_MAX = 1000
        first = self.be._file_line("Attached picture 1.png", "k1", name="a.png", data=bytes(600)).split("\t")[0][3:]
        second = self.be._file_line("Attached picture 2.png", "k2", name="b.png", data=bytes(600)).split("\t")[0][3:]
        with self.assertRaises(RuntimeError):
            self.be.chat_file(first)            # the oldest dropped
        self.assertEqual(len(self.be.chat_file(second)[1]), 600)

    def test_moved_chats_still_line_up(self):
        from backends import merge_moved, FILE
        classic = [("U", "Hello"), ("A", "Hi")]
        session = [("U", "Hello\n\n" + FILE + "F1\tAttached picture 1.png"), ("A", "Hi"), ("U", "More")]
        self.assertEqual(len(merge_moved(classic, session)), 3)
