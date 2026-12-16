# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Backends the bridge can serve to the Atari.

claudeai  - your claude.ai account (chats, projects, artifacts) through the
            same web endpoints the claude.ai site uses. Unofficial: needs your
            browser's sessionKey cookie and may break if claude.ai changes.
api       - the official Anthropic API; chats and projects are stored locally.
demo      - canned data, no network. For trying the Atari side out.
"""
import base64
import hashlib
import html
import json
import logging
import os
import re
import time
import uuid
from urllib.parse import unquote

log = logging.getLogger("claude-st")

Item = tuple  # (id, label)


# The models offered on the Atari, newest first: (model id, short label)
MODELS = [
    ("claude-opus-5-5", "Opus 5.5"),
    ("claude-fable-5-1", "Fable 5.1"),
    ("claude-sonnet-5-5", "Sonnet 5.5"),
    ("claude-haiku-4-5", "Haiku 4.5"),
    ("claude-opus-5", "Opus 5"),
    ("claude-opus-4-8", "Opus 4.8"),
]
EFFORTS = [("low", "Low"), ("medium", "Medium"), ("high", "High"),
           ("xhigh", "Extra high"), ("max", "Max")]
# these take the server-side refusal fallback ("fallbacks": "default")
FALLBACK_MODELS = {"claude-fable-5-1", "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5"}


def base_model(model):
    """The model's family id: "claude-opus-5-5[1m]" and dated ids such as
    "claude-sonnet-4-20250514" -> "claude-opus-5-5", "claude-sonnet-4"."""
    m = (model or "").split("[")[0]
    return re.sub(r"-\d{8}$", "", m)


def efforts_for(model):
    """The effort levels a model accepts (none for Haiku or older models)."""
    m = base_model(model)
    if not m or m == "default" or m.startswith("claude-haiku"):
        return []
    if m.startswith(("claude-fable", "claude-mythos", "claude-opus-5", "claude-sonnet-5",
                     "claude-opus-4-7", "claude-opus-4-8")):
        return EFFORTS                      # low, medium, high, xhigh, max
    if m in ("claude-opus-4-6", "claude-sonnet-4-6"):
        return [e for e in EFFORTS if e[0] != "xhigh"]
    if m == "claude-opus-4-5":
        return EFFORTS[:3]
    return []


def find_effort(obj, depth=0):
    """claude.ai's own record of an effort level, wherever a chat's or a
    session's details keep it: any key with "effort" in its name."""
    levels = {e[0] for e in EFFORTS}
    if depth > 4:
        return ""
    if isinstance(obj, dict):
        for k, v in obj.items():
            if k == "chat_messages":
                continue
            if "effort" in str(k).lower():
                if isinstance(v, str) and v.lower() in levels:
                    return v.lower()
                if isinstance(v, dict):
                    for kk in ("level", "value", "effort"):
                        if isinstance(v.get(kk), str) and v[kk].lower() in levels:
                            return v[kk].lower()
        for v in obj.values():
            if isinstance(v, (dict, list)) and v is not obj.get("chat_messages"):
                found = find_effort(v, depth + 1)
                if found:
                    return found
    elif isinstance(obj, list):
        for v in obj[:20]:
            found = find_effort(v, depth + 1)
            if found:
                return found
    return ""


def model_label(model):
    """A short name for a model id: claude-sonnet-4-20250514 -> Sonnet 4,
    claude-3-5-sonnet-20241022 -> 3.5 Sonnet."""
    model = (model or "").split("[")[0]
    if model in dict(MODELS):
        return dict(MODELS)[model]
    parts = [p for p in model.replace("claude-", "", 1).split("-")
             if not (p.isdigit() and len(p) >= 6)]
    out, nums = [], []
    for p in parts + [""]:
        if p.isdigit():
            nums.append(p)
            continue
        if nums:
            out.append(".".join(nums))
            nums = []
        if p:
            out.append(p.capitalize())
    return " ".join(out)[:19] or model[:19]


def default_effort(model):
    if not efforts_for(model):
        return ""
    return "medium" if model == "claude-opus-5-5" else "high"


# in English whatever the Pi's locale (strftime's %a and %b follow it)
DAYS = ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday")
MONTHS = ("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec")


def date_heading(when, now=None):
    """The heading a chat goes under in a list: "Today", "Yesterday", the
    day of the week ("Monday") for the rest of the last seven days, and
    before that the date ("Oct 22", "Oct 22, 2025" in another year; decided
    29 Oct 2026). `when` is an ISO time or a Unix time."""
    from datetime import datetime, timezone
    if when in (None, ""):
        return None
    try:
        if isinstance(when, (int, float)):
            t = datetime.fromtimestamp(when, timezone.utc)
        else:
            t = datetime.fromisoformat(str(when).replace("Z", "+00:00"))
            if t.tzinfo is None:
                t = t.replace(tzinfo=timezone.utc)
    except (ValueError, OverflowError, OSError):
        return None
    now = (now or datetime.now(timezone.utc)).astimezone()
    days = (now.date() - t.astimezone().date()).days
    if days <= 0:
        return "Today"
    if days == 1:
        return "Yesterday"
    local = t.astimezone()
    if days < 7:
        return DAYS[local.weekday()]
    if local.year != now.year:
        return "%s %d, %d" % (MONTHS[local.month - 1], local.day, local.year)
    return "%s %d" % (MONTHS[local.month - 1], local.day)



def usage_bar(pct, width=20):
    """[#####---------------] 25% -- a usage meter in plain text"""
    pct = max(0.0, min(100.0, float(pct or 0)))
    n = int(round(pct * width / 100))
    return "[%s%s] %d%%" % ("#" * n, "-" * (width - n), round(pct))


def reset_text(iso, now=None, verb="resets"):
    """'resets in 2 h 14 min (Sat 4 Oct, 17:00)', in the gateway's local time."""
    from datetime import datetime, timezone
    if not iso:
        return ""
    try:
        when = datetime.fromisoformat(str(iso).replace("Z", "+00:00"))
    except ValueError:
        return verb + " " + str(iso)
    if when.tzinfo is None:
        when = when.replace(tzinfo=timezone.utc)
    now = now or datetime.now(timezone.utc)
    mins = max(0, int((when - now).total_seconds() // 60))
    days, rest = divmod(mins, 24 * 60)
    span = ("%d d %d h" % (days, rest // 60) if days else
            "%d h %d min" % (rest // 60, rest % 60) if rest >= 60 else "%d min" % rest)
    local = when.astimezone()
    return "%s in %s (%s %d %s, %s)" % (verb, span, local.strftime("%a"), local.day,
                                            local.strftime("%b"), local.strftime("%H:%M"))


def _utc(t):
    """Seconds since 1970 for an ISO time (or a number); 0 if unreadable"""
    if isinstance(t, (int, float)):
        return float(t)
    from datetime import datetime, timezone
    try:
        d = datetime.fromisoformat(str(t).replace("Z", "+00:00"))
    except (TypeError, ValueError):
        return 0.0
    if d.tzinfo is None:
        d = d.replace(tzinfo=timezone.utc)
    return d.timestamp()


def short_span(iso, now=None):
    """'2h 10m', '3d 4h' or '25m' until ISO time, for the Atari's status area"""
    from datetime import datetime, timezone
    try:
        when = datetime.fromisoformat(str(iso).replace("Z", "+00:00"))
    except (TypeError, ValueError):
        return ""
    if when.tzinfo is None:
        when = when.replace(tzinfo=timezone.utc)
    mins = max(0, int((when - (now or datetime.now(timezone.utc))).total_seconds() // 60))
    days, rest = divmod(mins, 24 * 60)
    if days:
        return "%dd %dh" % (days, rest // 60)
    return "%dh %dm" % (rest // 60, rest % 60) if rest >= 60 else "%dm" % rest


def usage_lines(label, pct, resets_at=None, verb="resets"):
    """A usage limit for the Account page: its name, a meter, the reset."""
    out = [label, "  " + usage_bar(pct) + " used"]
    if resets_at:
        out.append("  " + reset_text(resets_at, verb=verb))
    return out


# claude.ai's usage limits, as its settings page names them
USAGE_NAMES = [
    ("five_hour", "Current session (5 hours)"),
    ("seven_day", "This week, all models"),
    ("seven_day_opus", "This week, Opus"),
    ("seven_day_sonnet", "This week, Sonnet"),
    ("seven_day_oauth_apps", "This week, Claude Code and apps"),
    # claude.ai's code name for the included cloud session credit
    ("iguana_necktie", "Cloud session credits"),
]
USAGE_EXPIRES = {"iguana_necktie"}     # a credit that expires rather than resets


def ring_usage(usage, limits):
    """(percent, resets_at, label) for the Atari's ring from claude.ai's
    usage answer: the first of LIMITS (key, label) the plan has in effect.
    Plans differ in which limits they have (some have no 5-hour one), so
    the ring follows what claude.ai reports. Failing those, the busiest
    other weekly limit; and with nothing reported at all (nothing used yet)
    0% with no reset."""
    def got(k):
        u = usage.get(k)
        return isinstance(u, dict) and u.get("utilization") is not None
    for k, label in limits:
        if got(k):
            return float(usage[k]["utilization"]), usage[k].get("resets_at"), label
    weekly = [k for k in usage if k.startswith("seven_day") and got(k)]
    if weekly:
        k = max(weekly, key=lambda k: float(usage[k]["utilization"]))
        return float(usage[k]["utilization"]), usage[k].get("resets_at"), "Week"
    return 0.0, None, "Usage"


def _expired(iso):
    from datetime import datetime, timezone
    try:
        t = datetime.fromisoformat(str(iso).replace("Z", "+00:00"))
    except (TypeError, ValueError):
        return False
    if t.tzinfo is None:
        t = t.replace(tzinfo=timezone.utc)
    return t < datetime.now(timezone.utc)


# the personal plans, highest first; a plan word claude.ai uses that isn't
# here (a plan newer than this list) counts above them all
PLAN_RANK = ["ultra", "max", "pro"]
NOT_PLANS = {"ai", "code", "chat"}     # "default_claude_ai" is the free tier


def plan_name(capabilities, tier="", billing=""):
    """The plan's name from what claude.ai says of the organisation. The
    plan words come from the rate-limit tier ("default_claude_max_20x") and
    the capabilities ("claude_max"); an account moved to a new plan can keep
    an older plan's word beside the new one, so the highest plan wins, and a
    word this list doesn't know is shown as it is, not mistaken for an older
    plan."""
    caps = [str(c).lower() for c in capabilities or []]
    tier = (tier or "").lower()
    billing = (billing or "").lower()
    if "raven" in caps or "team" in tier or "team" in billing:
        return "Team" if "enterprise" not in tier + billing else "Enterprise"
    if "enterprise" in tier:
        return "Enterprise"
    found = {}              # plan word -> its usage multiplier ("20x"), if any
    for m in re.finditer(r"claude_([a-z]+)(?:_(\d+x))?", tier):
        if m.group(1) not in NOT_PLANS:
            found.setdefault(m.group(1), m.group(2))
    for c in caps:
        m = re.fullmatch(r"claude_([a-z]+)", c)
        if m and m.group(1) in PLAN_RANK:
            found.setdefault(m.group(1), None)
    if not found:
        return "Free"
    word = min(found, key=lambda w: PLAN_RANK.index(w) if w in PLAN_RANK else -1)
    name = word.capitalize()
    return name + (" (%s usage)" % found[word] if found[word] else "")


def _event_payload(ev):
    """A Claude Code session event -> (type, payload). Events carry the
    stream-json message either directly or under "data", or (claude.ai's
    newer events) under their kind, with the message one level further in,
    in "internal_anthropic_catchall": {"assistant": {"uuid": ...,
    "internal_anthropic_catchall": {"message": ...}}}. Missed, a session
    showed only its older messages, stopping in its middle (27 Nov 2026)"""
    p = ev.get("data") if isinstance(ev.get("data"), dict) else ev
    t = p.get("type")
    if isinstance(p.get("payload"), dict) and ("event_type" in p or "sequence_num" in p):
        # claude.ai's Code page's address: {"event_type": "user", "event_id",
        # "sequence_num", "payload": {"type": "user", "message", "uuid"}}.
        # Missed, a session read from there showed nothing (27 Nov 2026)
        t, p = p.get("event_type") or p["payload"].get("type"), p["payload"]
    if t not in ("user", "assistant", "result", "system"):
        for k in ("user", "assistant", "result", "system"):
            if isinstance(p.get(k), dict):
                t, p = k, p[k]
                break
    inner = p.get("internal_anthropic_catchall")
    if isinstance(inner, dict) and "message" not in p:
        p = dict(inner, **{k: v for k, v in p.items() if k != "internal_anthropic_catchall"})
    return t, p


def event_id(ev):
    """A session event's id: "id", or the "uuid" of the message it carries
    (as claude.ai's events do), at the top or under "data" or its kind"""
    if not isinstance(ev, dict):
        return None
    if ev.get("id") or ev.get("uuid"):
        return ev.get("id") or ev.get("uuid")
    for v in ev.values():
        if isinstance(v, dict) and (v.get("id") or v.get("uuid")):
            return v.get("id") or v.get("uuid")
    return None


GREY = "\x01"       # starts a line the Atari shows in grey (atari_text.Formatter)
FILE = "\x02"       # starts a line naming a file in a chat: FILE id TAB label (atari_text.Formatter)


def _plural(n, word):
    return "%d %s%s" % (n, word, "" if n == 1 else "s")


def _short_path(p):
    return str(p).replace("\\", "/").rstrip("/").split("/")[-1] or str(p)


def tool_summary(blocks):
    """One line for a run of tool calls, as claude.ai shows them: the step's
    own description ("Waiting for the Release workflow"), or what was done
    ("Ran 2 commands, used 2 tools", "Read claudest.c", "Used github:
    actions list")."""
    if len(blocks) == 1:
        b = blocks[0]
        name = b.get("name") or "tool"
        inp = b.get("input") or {}
        desc = " ".join(str(inp.get("description") or "").split())
        if desc:
            return desc
        if name.startswith("mcp__"):
            parts = name.split("__")
            server = parts[1] if len(parts) > 2 else "a connector"
            return "Used %s: %s" % (server, (parts[-1] or "tool").replace("_", " "))
        if name == "Bash":
            cmd = " ".join(str(inp.get("command") or "").split())
            return "Ran " + (cmd[:57] + "..." if len(cmd) > 60 else cmd) if cmd else "Ran a command"
        path = inp.get("file_path") or inp.get("path") or inp.get("notebook_path")
        if name == "Read" and path:
            return "Read " + _short_path(path)
        if name in ("Edit", "Write", "MultiEdit", "NotebookEdit") and path:
            return ("Created " if name == "Write" else "Edited ") + _short_path(path)
        if name in ("Grep", "Glob") and inp.get("pattern"):
            return "Searched for " + str(inp["pattern"])[:50]
        if name in ("WebSearch",) and inp.get("query"):
            return "Searched the web for " + str(inp["query"])[:50]
        if name == "WebFetch" and inp.get("url"):
            return "Fetched " + str(inp["url"])[:60]
        return "Used " + name
    commands = sum(1 for b in blocks if b.get("name") == "Bash")
    files = sum(1 for b in blocks if b.get("name") in ("Read",))
    edits = sum(1 for b in blocks if b.get("name") in ("Edit", "Write", "MultiEdit", "NotebookEdit"))
    other = len(blocks) - commands - files - edits
    parts = []
    if commands:
        parts.append("ran " + _plural(commands, "command"))
    if files:
        parts.append("read " + _plural(files, "file"))
    if edits:
        parts.append("edited " + _plural(edits, "file"))
    if other:
        parts.append("used " + _plural(other, "tool"))
    text = ", ".join(parts)
    return text[:1].upper() + text[1:]


def merge_moved(classic, session):
    """A moved chat's messages: its session may hold the whole chat, or
    only what was said after the move."""
    if not session:
        return classic
    # (a message's own words: its file lines, which differ between the two, left out)
    key = lambda m: (m[0], " ".join(m[1].split("\n\n" + FILE)[0].split())[:200])
    if not classic or key(session[0]) == key(classic[0]):
        return session
    if any(key(m) == key(session[0]) for m in classic):     # overlap: join there
        i = [key(m) for m in classic].index(key(session[0]))
        return classic[:i] + session
    return classic + session


def code_state(s):
    """A Code session's dot on claude.ai: W while Claude works on it, A when
    it waits for you (a question, a permission); "" otherwise."""
    status = str(s.get("session_status") or "").lower()
    bucket = str(s.get("status_bucket") or "").lower()
    if "running" in status or "working" in bucket:
        return "W"
    summary = (s.get("post_turn_summary") or
               (s.get("external_metadata") or {}).get("post_turn_summary") or {})
    if (str(summary.get("status_category") or "").lower() in ("need_input", "blocked")
            or "blocked" in bucket or "requires_action" in status):
        return "A"
    return ""


def _event_error(ev):
    """The error a session event reports, or None. A session that can't
    answer (the usage limit is reached, the API failed) says so in a result
    or system event marked as an error, or in an assistant message with an
    "error" field, instead of in a reply."""
    t, p = _event_payload(ev)
    msg = p.get("message") if isinstance(p.get("message"), dict) else {}
    subtype = str(p.get("subtype") or "")
    err = p.get("error") or msg.get("error")
    if not (p.get("is_error") or err or (t in ("result", "system") and "error" in subtype)):
        return None
    for v in (p.get("result"), err, msg.get("content"), p.get("message"), subtype):
        if isinstance(v, dict):
            v = v.get("message") or v.get("type")
        if isinstance(v, list):
            v = " ".join(b.get("text", "") for b in v if isinstance(b, dict))
        if isinstance(v, str) and v.strip():
            return " ".join(v.split())[:300]
    return "claude.ai could not answer"


_REMINDER = re.compile(r"<system-reminder>.*?</system-reminder>", re.S)
_HOOK = re.compile(r"^[A-Za-z]+ ?[Hh]ook (feedback|blocking error|error)\b")


def system_turn(p, text):
    """A user event Claude Code sent, not the person: its grey line, as the
    Mac app folds it ("Hook re-prompted Claude", "Compacted the session"),
    else None. Shown as "You", a background task's notice read as if the
    person had typed it (30 Nov 2026)"""
    t = text.lstrip()
    if p.get("isCompactSummary") or t.startswith("This session is being continued from a previous conversation"):
        return "Compacted the session"
    if t.startswith("<task-notification>"):
        m = re.search(r"<summary>(.*?)</summary>", t, re.S)
        s = " ".join(html.unescape(m.group(1)).split()) if m else ""
        return (s[:77] + "..." if len(s) > 80 else s) or "A background task finished"
    if _HOOK.match(t) or t.startswith("<user-prompt-submit-hook>"):
        return "Hook re-prompted Claude"
    if t.startswith("<cross-session-message"):
        return "A message from another session"
    if (t.startswith(("[SYSTEM NOTIFICATION", "<system-reminder>", "<local-command",
                          "Caveat: The messages below were generated by the user while running local"))
            or p.get("isSynthetic") or p.get("isMeta")):
        return "Claude Code notice"
    return None


# the files ClaudeST writes into a message (Attachment.as_text), and only
# in that form: a text file's name (spaces and all, as MagiC's and MiNT's),
# then its body in a fence; any other file's name, size and type, then its
# base64 in a fence. A text body ends at the last fence before the next
# file or the end, so a fenced block inside it is kept (ClaudeST's review)
_AS_TEXT = re.compile(r"^(?P<name>[^\n/\\:`]{1,255}\.[A-Za-z0-9]{1,8}):\n```\n", re.M)
_FENCE_END = re.compile(r"\n```(?=\n\n|\Z)")
_AS_B64 = re.compile(r"^(?P<name>[^\n/\\`]{1,255}) \((?P<n>\d+) bytes, (?P<mime>[\w.+-]+/[\w.+-]+)\), in base64:\n"
                     r"```\n(?P<b64>[A-Za-z0-9+/=\n]+)\n```(?=\n\n|\Z)", re.M)
_EXT = {"image/png": "png", "image/jpeg": "jpg", "image/gif": "gif", "image/webp": "webp",
        "application/pdf": "pdf"}


def _held(f):
    """the bytes a chat's file holds in memory"""
    if f.get("data") is not None:
        return len(f["data"])
    t = f.get("text")
    return len(t.encode("utf-8", "replace")) if isinstance(t, str) else 0


def _session_files(file_line, key, content, text):
    """FILE lines for the files a session's user message holds (decided 10 Dec
    2026): pictures and PDFs sent as content blocks (base64 only: nothing is
    fetched), and the files ClaudeST wrote into its text (as_text)"""
    out, n = [], {}
    for i, b in enumerate(content if isinstance(content, list) else []):
        src = b.get("source") if isinstance(b, dict) else None
        if not (isinstance(src, dict) and b.get("type") in ("image", "document") and src.get("type") == "base64"):
            continue
        ext = _EXT.get(src.get("media_type"))
        try:
            data = base64.b64decode(src.get("data") or "", validate=True)
        except (ValueError, TypeError):
            continue
        if not ext or not data:
            continue
        kind = "document" if ext == "pdf" else "picture"
        n[kind] = n.get(kind, 0) + 1
        out.append(file_line("Attached %s %d.%s" % (kind, n[kind], ext), "%s:b%d" % (key, i),
                             name="%s%d.%s" % (kind, n[kind], ext), data=data))
    text = text or ""
    heads = [m.start() for m in _AS_TEXT.finditer(text)] + [m.start() for m in _AS_B64.finditer(text)]
    for m in _AS_TEXT.finditer(text):
        nxt = min([h for h in heads if h > m.start()] + [len(text)])
        ends = list(_FENCE_END.finditer(text, m.end() - 1, nxt))
        if not ends:
            continue
        out.append(file_line("Attached " + m.group("name"), "%s:t%d" % (key, m.start()),
                             name=m.group("name"),
                             # (as_text dropped the last line end: given back, as some
                             # Atari tools, GFA BASIC's loader among them, want one)
                             text=text[m.end():max(m.end(), ends[-1].start())] + "\n"))
    for m in _AS_B64.finditer(text or ""):
        try:
            data = base64.b64decode(m.group("b64"), validate=False)
        except (ValueError, TypeError):
            continue
        if len(data) != int(m.group("n")):
            continue
        out.append(file_line("Attached " + m.group("name"), "%s:x%d" % (key, m.start()),
                             name=m.group("name"), data=data))
    return "".join(out)


def _written_file(b):
    """(path, content) of a Write (Claude Code) or create_file (a moved
    chat) step, or None: the file as that step wrote it"""
    inp = b.get("input") if isinstance(b.get("input"), dict) else {}
    if b.get("name") == "Write":
        path, body = inp.get("file_path"), inp.get("content")
    elif b.get("name") == "create_file":
        path, body = inp.get("path"), inp.get("file_text", inp.get("content"))
    else:
        return None
    if isinstance(path, str) and path.strip() and isinstance(body, str):
        return path, body
    return None


def code_messages(events, file_line=None, sid=""):
    """Session events -> [(role, text)]: your messages, and Claude's text
    with each run of tool calls folded into one grey line, as claude.ai
    shows them (tool_summary); the turns Claude Code sent itself (a
    background task's notice, a hook, the compacted session) a grey line in
    Claude's message (system_turn); tool results and system events are left out,
    and Claude's consecutive events are joined into one message."""
    out, tools = [], []

    def add_a(text):
        if out and out[-1][0] == "A":
            out[-1] = ("A", out[-1][1] + "\n\n" + text)
        else:
            out.append(("A", text))

    def flush():
        if tools:
            add_a(GREY + tool_summary(tools))
            del tools[:]

    for ev in events:
        t, p = _event_payload(ev)
        msg = p.get("message") if isinstance(p.get("message"), dict) else p
        content = msg.get("content")
        if t == "user":
            if isinstance(content, str):
                text = content
            else:
                text = "\n".join(b.get("text", "") for b in content or []
                                 if isinstance(b, dict) and b.get("type") == "text")
            label = system_turn(p, text) if text.strip() else None
            text = _REMINDER.sub("", text) if not label else text
            files = (_session_files(file_line, "%s:%s" % (sid, event_id(ev)), content, text)
                     if file_line and not label else "")
            if label:
                flush()
                add_a(GREY + label)
            elif text.strip() or files:
                flush()
                out.append(("U", (text.strip() + files).strip()))
        elif t == "assistant":
            for b in content if isinstance(content, list) else [{"type": "text", "text": content or ""}]:
                if b.get("type") == "text" and b.get("text", "").strip():
                    flush()
                    add_a(b["text"].strip())
                elif b.get("type") == "tool_use":
                    tools.append(b)
                    w = _written_file(b) if file_line else None
                    if w:           # (the file as it was written: later edits aren't in it)
                        flush()
                        name = os.path.basename(w[0].rstrip("/")) or "file"
                        add_a(file_line("File %s (as written)" % name, "%s:%s:%s" % (sid, event_id(ev), w[0]),
                                        name=name, text=w[1]).strip())
    flush()
    return out


def _attached(m):
    """a claude.ai message's attached files, a grey line each"""
    names = []
    for key in ("attachments", "files", "files_v2"):
        for f in m.get(key) or []:
            name = isinstance(f, dict) and (f.get("file_name") or f.get("name"))
            if name and name not in names:
                names.append(name)
    return "".join("\n\n" + GREY + "Attached " + n for n in names)


def _plain(content):
    """A stored message's content as text: its text blocks, and a note for
    each attached picture or PDF"""
    if isinstance(content, str):
        return content
    return "\n\n".join(b.get("text", "") if b.get("type") == "text" else GREY + "(an attached %s)" % b.get("type")
                         for b in content if isinstance(b, dict))


class ChoiceMemory:
    """The effort chosen for each chat or Code session, which claude.ai
    doesn't store. Kept in a small JSON file so it survives restarts;
    only the most recent entries are kept."""
    LIMIT = 500

    def __init__(self, path=None):
        self.path = path
        self.efforts = {}
        if path:
            try:
                with open(path) as f:
                    self.efforts = dict(json.load(f))
            except (OSError, ValueError, TypeError):
                pass

    def get(self, chat_id):
        return self.efforts.get(chat_id, "")

    def set(self, chat_id, effort):
        self.efforts.pop(chat_id, None)
        if effort:
            self.efforts[chat_id] = effort          # newest last
        while len(self.efforts) > self.LIMIT:
            del self.efforts[next(iter(self.efforts))]
        if self.path:
            try:
                tmp = self.path + ".tmp"
                with open(tmp, "w") as f:
                    json.dump(self.efforts, f)
                os.replace(tmp, self.path)
            except OSError as e:
                log.info("could not save chat efforts: %s", e)


# ---------------------------------------------------------------------------
# files attached on the Atari
# ---------------------------------------------------------------------------

class Attachment:
    """A file from the Atari, of any kind. Text (in the Atari character
    set) is turned into Unicode; pictures and PDFs are known by their
    first bytes, as models read those directly."""
    KINDS = ((b"\x89PNG", "image/png"), (b"\xff\xd8\xff", "image/jpeg"), (b"GIF8", "image/gif"),
             (b"%PDF", "application/pdf"))

    def __init__(self, name, data):
        self.name = name
        self.data = bytes(data)
        self.mime = next((m for sig, m in self.KINDS if self.data.startswith(sig)), None)
        if not self.mime and self.data[:4] == b"RIFF" and self.data[8:12] == b"WEBP":
            self.mime = "image/webp"
        self.native = self.mime is not None     # a picture or PDF
        self.text = None
        if not self.mime and self.is_text(self.data):
            from atari_text import from_atari
            self.text = from_atari(self.data).replace("\r\n", "\n").replace("\r", "\n")
            self.mime = "text/plain"
        if not self.mime:
            import mimetypes
            self.mime = mimetypes.guess_type(name.lower())[0] or "application/octet-stream"

    @staticmethod
    def is_text(data):
        if b"\0" in data:
            return False
        control = sum(1 for b in data if b < 32 and b not in (9, 10, 12, 13, 26, 27))
        return control <= len(data) // 100

    def block(self):
        """A picture or PDF as an API content block."""
        data = base64.b64encode(self.data).decode()
        kind = "document" if self.mime == "application/pdf" else "image"
        return {"type": kind, "source": {"type": "base64", "media_type": self.mime, "data": data}}

    def as_text(self):
        """The file written into a message: text as it is, anything else
        (a program, an archive) in base64"""
        if self.text is not None:
            return "%s:\n```\n%s\n```" % (self.name, self.text.rstrip("\n"))
        return "%s (%d bytes, %s), in base64:\n```\n%s\n```" % (
            self.name, len(self.data), self.mime, base64.encodebytes(self.data).decode().rstrip("\n"))


def with_text_files(text, files):
    """TEXT with the files that can't go as content blocks written into
    it; returns (text, the pictures and PDFs)"""
    rest = []
    for f in files or []:
        if f.native:
            rest.append(f)
        else:
            text += "\n\n" + f.as_text()
    return text.strip(), rest


class Backend:
    name = "?"
    model = "claude-opus-5-5"
    effort = "medium"
    chat_choice = None      # (model, effort) of the chat get_chat() last read
    extra_models = ()       # models met in older chats, added to the menu

    def models(self):
        """-> [(id, label)] the Atari's model menu offers"""
        return MODELS + list(self.extra_models)

    def use_chat_model(self, model, effort=""):
        """Switch to the model a chat was using, even one no longer in the
        menu (e.g. an older chat's Sonnet 4)."""
        if model and model.startswith("claude-") and model not in dict(self.models()):
            self.extra_models = list(self.extra_models) + [(model, model_label(model))]
        # no effort recorded anywhere: the model's own default, which is
        # what claude.ai uses then
        return self.choose(model, effort)

    def set_chat_model(self, chat_id, model, effort):
        """Remember a chat's model, so it's still there when reopened."""

    chat_readonly = False   # get_chat() read a chat ClaudeST can't add to

    # Claude Code sessions (claude.ai/code)
    def list_code_sessions(self):
        """-> [(id, title)] newest first"""
        raise NotImplementedError("Claude Code sessions need the claude.ai backend")

    def get_code_session(self, session_id):
        """-> (title, [(role, text)])"""
        raise NotImplementedError("Claude Code sessions need the claude.ai backend")

    def send_code(self, session_id, text, on_delta, files=None):
        """Send a message to a session and pass on its replies; -> title"""
        raise NotImplementedError("Claude Code sessions need the claude.ai backend")

    def set_code_model(self, session_id, model, effort):
        raise NotImplementedError("Changing a session's model isn't supported by the %s backend" % self.name)

    def rename_code(self, session_id, title):
        raise NotImplementedError("Renaming sessions isn't supported by the %s backend" % self.name)

    def archive_code(self, session_id):
        raise NotImplementedError("Archiving sessions isn't supported by the %s backend" % self.name)

    def session_usage(self, timeout=60):
        """(percent used, resets_at ISO[, label]) of the limit the Atari's
        ring shows, or None where the backend has no limit. The label names
        the limit ("Session", "Week"); without one it is the session limit.
        TIMEOUT: seconds to wait for the server."""
        return None

    def mark_read(self, chat_id):
        """The chat was just read or answered on the Atari."""

    def account_report(self):
        """Markdown for the Account page: plan, usage and account details."""
        return "## Plan\n%s backend\n\nNo plan or usage information is available." % self.name

    def choose(self, model, effort=""):
        """Pick the model and effort for the next replies. An unknown model
        is ignored; an effort the model doesn't take becomes its default."""
        if model in dict(self.models()):
            self.model = model
        levels = [e[0] for e in efforts_for(self.model)]
        self.effort = effort if effort in levels else default_effort(self.model)
        return self.model, self.effort

    def whoami(self) -> str:
        return self.name

    def list_chats(self, limit=100):
        raise NotImplementedError

    def search(self, query):
        q = query.lower()
        return [c for c in self.list_chats(limit=500) if q in c[1].lower()]

    def list_projects(self):
        return []

    def project_chats(self, project_id):
        return "Project", []

    def get_chat(self, chat_id):
        """-> (title, [(role, text)]) with role 'U' or 'A'"""
        raise NotImplementedError

    def send(self, chat_id, project_id, text, on_delta, files=None):
        """Stream a reply. FILES: Attachments sent with it. Returns
        (chat_id, title)."""
        raise NotImplementedError

    def list_artifacts(self, progress=None):
        return []

    def get_artifact(self, artifact_id):
        return "Artifact", ""

    def artifact_file(self, artifact_id):
        """-> (8.3 file name, text) for saving an artifact on the Atari"""
        title, body = self.get_artifact(artifact_id)
        return artifact_filename(title), body

    def artifact_name(self, artifact_id):
        """The 8.3 file name alone, to suggest before saving."""
        return self.artifact_file(artifact_id)[0]

    def forget_artifact_data(self, artifact_id):
        """The Atari has the file now: let go of any copy held for it."""

    # -- the files in an open chat: those you attached and those Claude
    # made, each a FILE line in get_chat's text, saved on the Atari by its
    # id (SAVE FILE, FETCH FILE; decided 9 Dec 2026) ---------------------
    def _chat_files(self):
        if "_files" not in self.__dict__:
            self._files = {}
        return self._files

    def _file_line(self, label, key, **src):
        """A FILE line for a file in a chat; SRC says where its bytes are
        (text, data, a path in the chat's file store, urls), kept under a
        short id. At most 500 are kept: an older one opens again with its
        chat."""
        fid = "F" + hashlib.sha1(key.encode("utf-8", "replace")).hexdigest()[:12]
        files = self._chat_files()
        files.pop(fid, None)
        if len(files) >= 500:
            files.pop(next(iter(files)))
        files[fid] = dict(src)
        # what is held in memory (a session's pictures, the text of the files
        # it attached and wrote) at most DATA_MAX in all, the oldest dropped
        # first: it opens again with its chat
        held = sum(_held(f) for f in files.values())
        for old in list(files):
            if held <= self.DATA_MAX or old == fid:
                break
            if _held(files[old]):
                held -= _held(files.pop(old))
        return "\n\n" + FILE + fid + "\t" + label

    DATA_MAX = 64 << 20

    def chat_file_name(self, file_id):
        """The 8.3 name to suggest before saving a file of a chat."""
        f = self._chat_files().get(file_id)
        if not f:
            raise RuntimeError("The Gateway no longer has that file in mind: open the chat again.")
        return artifact_filename(f["name"], path=f["name"])

    def chat_file(self, file_id):
        """-> (8.3 file name, text or bytes) for a file of a chat: text goes
        to the Atari's character set with CR/LF ends, bytes as they are."""
        name = self.chat_file_name(file_id)
        f = self._chat_files()[file_id]
        if f.get("text") is not None:
            log.info("a chat's file: from its attachment text, %d characters", len(f["text"]))
            return name, f["text"]
        if f.get("data") is not None:
            log.info("a chat's file: from the session's record, %d bytes", len(f["data"]))
            return name, f["data"]
        return name, self._chat_file_bytes(f)

    def _chat_file_bytes(self, f):
        raise RuntimeError("The %s backend can't fetch that file." % self.name)

    def remember_effort(self, chat_id, effort):
        """A new chat was created with this effort."""

    # sidebar item actions; kind is "CHAT" or "PROJECT"
    def rename(self, kind, item_id, name):
        raise NotImplementedError("Renaming isn't supported by the %s backend" % self.name)

    def set_pinned(self, kind, item_id, pinned):
        raise NotImplementedError("Pinning isn't supported by the %s backend" % self.name)

    def delete(self, kind, item_id):
        raise NotImplementedError("Deleting isn't supported by the %s backend" % self.name)

    def archive_project(self, project_id):
        raise NotImplementedError("Archiving isn't supported by the %s backend" % self.name)

    def move_chat(self, chat_id, project_id):
        raise NotImplementedError("Moving chats isn't supported by the %s backend" % self.name)

    def create_project(self, name):
        """Create an empty project; -> its id"""
        raise NotImplementedError("Creating projects isn't supported by the %s backend" % self.name)


# ---------------------------------------------------------------------------
# claude.ai web account (unofficial)
# ---------------------------------------------------------------------------

def _http_session():
    """curl_cffi gets past claude.ai's browser checks far more reliably than
    plain requests, so prefer it when installed."""
    try:
        from curl_cffi import requests as creq
        return creq.Session(impersonate="chrome"), True
    except ImportError:
        import requests
        return requests.Session(), False


def _text_of(msg):
    """Flatten a claude.ai chat message into text, noting artifacts inline."""
    parts = []
    for block in msg.get("content") or []:
        t = block.get("type")
        if t == "text" and block.get("text"):
            parts.append(block["text"])
        elif t == "tool_use" and block.get("name") == "artifacts":
            inp = block.get("input") or {}
            title = inp.get("title") or inp.get("id") or "artifact"
            parts.append("[Artifact: %s - open it from Artifacts]" % title)
    if not parts and msg.get("text"):
        parts.append(msg["text"])
    return "\n\n".join(parts)


def _error_text(r, limit=400):
    """The body of a failed response, even a streamed one, whose .text is
    still empty because nothing has been read yet."""
    text = ""
    try:
        text = r.text or ""
    except Exception:
        pass
    if not text:
        try:
            chunks = []
            for chunk in r.iter_content():
                chunks.append(chunk if isinstance(chunk, bytes) else str(chunk).encode())
                if sum(map(len, chunks)) > limit:
                    break
            text = b"".join(chunks).decode("utf-8", "replace")
        except Exception:
            pass
    return " ".join(text.split())[:limit]


def _local_tz():
    """IANA name of the local time zone, as claude.ai expects."""
    if os.environ.get("TZ", "").count("/"):
        return os.environ["TZ"]
    try:
        target = os.path.realpath("/etc/localtime")
        if "zoneinfo/" in target:
            return target.split("zoneinfo/", 1)[1]
    except OSError:
        pass
    return "UTC"


# Artifacts appear in claude.ai conversations in several shapes:
#  - a tool call named "artifacts" (input: id, type, title, command, content)
#  - <antArtifact identifier=".." type=".." title=".."> ... </antArtifact>
#    inside an assistant's text (older chats)
#  - file tools, "create_file" (path, file_text) and "str_replace" (path,
#    old_str, new_str), used when Claude creates files
#  - "present_files" (filepaths): files Claude made some other way, e.g. a
#    .docx cover letter written by a script. Their bytes are fetched from
#    the conversation's file store when opened or saved.
_ANT_ARTIFACT = re.compile(r"<antArtifact\b([^>]*)>(.*?)</antArtifact>", re.S)
_ATTR = re.compile(r'(\w+)="([^"]*)"')
_FILE_LINK = re.compile(r"computer://(/mnt/user-data/outputs/[^)\s\"'>]+)")

_EXT_BY_TYPE = {
    "text/markdown": "MD", "text/html": "HTM", "image/svg+xml": "SVG",
    "application/vnd.ant.react": "JSX", "application/vnd.ant.mermaid": "MMD",
    "text/plain": "TXT",
}
_EXT_BY_LANG = {
    "python": "PY", "javascript": "JS", "typescript": "TS", "c": "C", "cpp": "CPP",
    "c++": "CPP", "java": "JAV", "html": "HTM", "css": "CSS", "json": "JSN",
    "shell": "SH", "bash": "SH", "sh": "SH", "sql": "SQL", "asm": "S", "assembly": "S",
    "basic": "BAS", "gfa": "LST", "markdown": "MD", "yaml": "YML", "xml": "XML",
    "rust": "RS", "go": "GO", "ruby": "RB", "php": "PHP", "pascal": "PAS",
}


_DOCX_PARA = re.compile(r"<w:p[ >].*?</w:p>", re.S)
_DOCX_TEXT = re.compile(r"<w:t(?: [^>]*)?>([^<]*)</w:t>|<w:(?:tab|br)/>")


def docx_text(data):
    """The plain text of a .docx file, one line per paragraph."""
    import html
    import io
    import zipfile
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        xml = z.read("word/document.xml").decode("utf-8", "replace")
    lines = []
    for para in _DOCX_PARA.findall(xml):
        lines.append("".join(m.group(1) if m.group(1) is not None else
                             ("\t" if "tab" in m.group(0) else "\n")
                             for m in _DOCX_TEXT.finditer(para)))
    return html.unescape("\n".join(lines))


_TEXT_EXT = {"txt", "md", "markdown", "html", "htm", "css", "js", "jsx", "ts", "tsx", "py", "c",
             "h", "cpp", "s", "asm", "json", "csv", "xml", "svg", "yaml", "yml", "sh", "sql",
             "bas", "lst", "rs", "go", "rb", "php", "pas", "java", "mmd", "tex", "ini", "inf"}


def artifact_filename(title, kind="", language="", path=""):
    """An 8.3 name for saving on the Atari, e.g. "SNAKE_GA.PY"."""
    stem, ext = "", ""
    if path:
        base = os.path.basename(path)
        stem, _, ext = base.rpartition(".") if "." in base else (base, "", "")
    if not ext:
        ext = _EXT_BY_LANG.get((language or "").lower()) or _EXT_BY_TYPE.get(kind, "TXT")
    stem = stem or title or "ARTIFACT"
    stem = re.sub(r"[^A-Za-z0-9_-]+", "_", stem).strip("_").upper()[:8] or "ARTIFACT"
    ext = re.sub(r"[^A-Za-z0-9]", "", ext).upper()[:3] or "TXT"
    return "%s.%s" % (stem, ext)


class ClaudeAiBackend(Backend):
    name = "claude.ai"
    BASE = "https://claude.ai/api"
    ROOT_PARENT = "00000000-0000-4000-8000-000000000000"

    def __init__(self, session_key, org_id=None, artifact_scan=40, state_dir=None):
        self.http, self.impersonating = _http_session()
        self.http.headers.update({
            "Cookie": "sessionKey=" + session_key,
            "Origin": "https://claude.ai",
            "Referer": "https://claude.ai/",
            "Accept": "application/json",
            "anthropic-client-platform": "web_claude_ai",
        })
        if not self.impersonating:
            self.http.headers["User-Agent"] = (
                "Mozilla/5.0 (Macintosh; Intel Mac OS X 14_0) AppleWebKit/537.36 "
                "(KHTML, like Gecko) Chrome/126.0 Safari/537.36")
        self.artifact_scan = artifact_scan
        self.org = org_id or self._pick_org()
        self._artifacts = {}
        self._scanned = {}      # conversation uuid -> updated_at already scanned
        state = os.path.expanduser(state_dir) if state_dir else None
        if state:
            os.makedirs(state, exist_ok=True)
        self.memory = ChoiceMemory(os.path.join(state, "chat-effort.json") if state else None)
        self.marks = ChoiceMemory(os.path.join(state, "code-marks.json") if state else None)

    def _get(self, path, timeout=60, **params):
        r = self.http.get(self.BASE + path, params=params or None, timeout=timeout)
        if r.status_code in (401, 403):
            raise RuntimeError("claude.ai refused the session (HTTP %d). "
                               "Is CLAUDE_SESSION_KEY current?" % r.status_code)
        r.raise_for_status()
        return r.json()

    def _post(self, path, body, **kw):
        r = self.http.post(self.BASE + path, json=body, timeout=kw.pop("timeout", 60), **kw)
        if r.status_code in (401, 403):
            raise RuntimeError("claude.ai refused the request (HTTP %d)." % r.status_code)
        return r

    def _pick_org(self):
        orgs = self._get("/organizations")
        if not orgs:
            raise RuntimeError("no organizations on this claude.ai account")
        for o in orgs:
            if "chat" in (o.get("capabilities") or []):
                self.org_name = o.get("name", "")
                return o["uuid"]
        self.org_name = orgs[0].get("name", "")
        return orgs[0]["uuid"]

    def whoami(self):
        return "claude.ai"

    # claude.ai picks the account's default model unless the request names one
    model = "default"
    effort = ""

    def models(self):
        return [("default", "Default model")] + MODELS + list(self.extra_models)

    # -- Claude Code sessions -------------------------------------------
    # claude.ai/code keeps sessions apart from chats, behind a sessions API
    # (/v1/sessions, beta "ccr-byoc"); unofficial like the rest.
    CODE_BASES = ("https://claude.ai/v1", "https://claude.ai/api/v1")

    def _code(self, method, path, body=None, **params):
        headers = {"anthropic-version": "2023-06-01",
                   "anthropic-beta": "ccr-byoc-2025-07-29",
                   "x-organization-uuid": self.org}
        bases = [self._code_base] if getattr(self, "_code_base", None) else self.CODE_BASES
        last = None
        for base in bases:
            kw = {"headers": headers, "timeout": 60}
            if params:
                kw["params"] = params
            if body is not None:
                kw["json"] = body
            r = getattr(self.http, method)(base + path, **kw)
            if r.status_code == 404 and len(bases) > 1:
                last = r
                continue
            if r.status_code in (401, 403):
                raise RuntimeError("claude.ai refused the Code sessions (HTTP %d)." % r.status_code)
            if r.status_code >= 400:
                raise RuntimeError("claude.ai Code sessions: HTTP %d %s" % (r.status_code, r.text[:120]))
            self._code_base = base
            return r.json() if r.content else {}
        raise RuntimeError("claude.ai's Code sessions were not found (HTTP %s)."
                           % (last.status_code if last is not None else "?"))

    @staticmethod
    def _data(page):
        return page.get("data", []) if isinstance(page, dict) else (page or [])

    def list_code_sessions(self):
        sessions = self._data(self._code("get", "/sessions", limit=50))
        sessions = [s for s in sessions if not s.get("archived_at")
                    and s.get("session_status") != "archived"]
        sessions.sort(key=lambda s: s.get("updated_at") or s.get("created_at") or "", reverse=True)
        return [(s["id"], s.get("title") or "Untitled session", False,
                 s.get("updated_at") or s.get("created_at"), bool(s.get("unread")),
                 code_state(s)) for s in sessions]

    def _code_events(self, session_id, after=None, cap=700, want=20, deadline=None):
        """The events after AFTER; with no AFTER, the session's latest
        events, enough for WANT messages. A long session holds tens of
        thousands of events (most of them tool calls), so it is read from
        the newest end where the server allows (_code_recent). Pages are
        followed by the server's last_id; self._code_tail is the last
        event read, where the next read starts."""
        if not after:
            return self._code_recent(session_id, cap, want)
        events, params = [], {"limit": 200, "after_id": after}
        self._code_tail = after
        while len(events) < cap:
            page = self._code("get", "/sessions/%s/events" % session_id, **params)
            batch = self._data(page)
            events += batch
            tail = batch and ((isinstance(page, dict) and page.get("last_id")) or event_id(batch[-1]))
            if tail:
                self._code_tail = tail
            if not (isinstance(page, dict) and page.get("has_more")) or not tail or tail == params["after_id"]:
                break
            if deadline and time.time() > deadline:
                break
            params["after_id"] = tail
        return events

    # seconds to spend walking forward through a session served oldest
    # first: the bridge answers nothing else meanwhile, and the Atari pings
    # after 30 quiet seconds. With code_progress (a function of the events
    # read, which the bridge shows on the Atari: any line keeps it waiting)
    # an open reads on until it reaches the session's latest messages
    # (decided 26 Nov 2026), saving its place as it goes; CODE_LONG only
    # stops a read that would never end, and the next open goes on from there
    CODE_SECONDS = 25
    CODE_LONG = 3600
    CODE_SHOWN = 200        # events kept from a read out of time, for the next to show
    # code_stop (the bridge's: whether the Atari sent a line or connected
    # again) ends a read at once, its place kept; code_stopped then says so
    _code_tail, code_partial, code_progress, code_stop, code_stopped = None, False, None, None, False
    # code_found (the bridge's, while a session opens): a function of the
    # messages found so far and those wanted, called after each page of a
    # newest-first read, for the Atari's progress bar (decided 16 Dec 2026)
    code_found = None

    def _marks(self):
        if not hasattr(self, "marks"):
            self.marks = ChoiceMemory()
        return self.marks

    # claude.ai's own Code page reads a session from its newest end: this
    # address, sort_order=desc, and a numeric cursor that counts back
    # (decided 27 Nov 2026: a session's last messages, no place to keep)
    CODE_LATEST = "https://claude.ai/v1/code/sessions/%s/events"
    CODE_SKIP = ("stream_event", "tool_progress", "keep_alive")

    def _code_latest(self, session_id, cap, want, deadline):
        """The session's latest events, oldest first, read newest first as
        claude.ai's Code page does; None where that address isn't served
        (the older read follows), or with no HTTP session (a test's backend)"""
        http = getattr(self, "http", None)
        if http is None:
            return None
        headers = {"anthropic-version": "2023-06-01", "anthropic-beta": "ccr-byoc-2025-07-29",
                   "anthropic-client-feature": "ccr", "anthropic-client-platform": "web_claude_ai",
                   "x-organization-uuid": getattr(self, "org", "")}
        base = [("limit", 200), ("sort_order", "desc")] + [("exclude_types", t) for t in self.CODE_SKIP]
        got, cursor = [], None
        while True:
            params = base + ([("cursor", cursor)] if cursor is not None else [])
            try:
                r = http.get(self.CODE_LATEST % session_id, headers=headers, params=params, timeout=60)
            except Exception as e:      # noqa: BLE001 - the network: the older read says so
                log.debug("Code session: newest-first read failed: %s", type(e).__name__)   # (its text names the session)
                return None if not got else got[::-1]
            if r.status_code != 200:
                log.debug("Code session: newest-first read: HTTP %s", r.status_code)
                if got:
                    break
                return None
            page = r.json() if r.content else {}
            data = self._data(page)
            got += data
            cursor = page.get("next_cursor") if isinstance(page, dict) else None
            found = len(code_messages(got[::-1]))
            if (not data or cursor in (None, "", 0, "0") or len(got) >= cap or time.time() >= deadline
                    or found >= want or self._stopped()):
                break
            if self.code_found:     # more to read: how far, for the Atari's bar
                self.code_found(found, want)
        events = got[::-1]
        self._code_tail = event_id(events[-1]) if events else None
        self._latest_served = True
        log.debug("Code session: newest first, %d events", len(events))
        return events

    def _code_since(self, session_id, last, cap=600):
        """The events after LAST, oldest first, and the id to go on from.
        Where the session was read newest first (_code_latest), its ids are
        that address's, so the newer events are asked of it too, back to
        LAST; the other address, given one of those ids, answered from the
        session's start, and a session followed after it was opened played
        its old messages again (3 Dec 2026). LAST not found within CAP
        events: none are taken as new, and following goes on from the
        newest. Elsewhere, the events after LAST as before."""
        if not getattr(self, "_latest_served", False) or not last:
            new = self._code_events(session_id, after=last)
            return new, (event_id(new[-1]) or self._code_tail or last) if new else last
        headers = {"anthropic-version": "2023-06-01", "anthropic-beta": "ccr-byoc-2025-07-29",
                   "anthropic-client-feature": "ccr", "anthropic-client-platform": "web_claude_ai",
                   "x-organization-uuid": getattr(self, "org", "")}
        base = [("limit", 50), ("sort_order", "desc")] + [("exclude_types", t) for t in self.CODE_SKIP]
        got, cursor, newest = [], None, None
        while True:
            params = base + ([("cursor", cursor)] if cursor is not None else [])
            r = self.http.get(self.CODE_LATEST % session_id, headers=headers, params=params, timeout=60)
            if r.status_code != 200:
                raise RuntimeError("claude.ai: the session's events: HTTP %s" % r.status_code)
            page = r.json() if r.content else {}
            data = self._data(page)
            for e in data:
                if newest is None:
                    newest = event_id(e)
                if event_id(e) == last:
                    return got[::-1], (event_id(got[0]) if got else last)
                got.append(e)
            cursor = page.get("next_cursor") if isinstance(page, dict) else None
            if not data or cursor in (None, "", 0, "0") or len(got) >= cap:
                log.debug("Code session: the last event read not found; going on from the newest")
                return [], newest or last

    def _code_recent(self, session_id, cap, want):
        path = "/sessions/%s/events" % session_id
        deadline = time.time() + (self.CODE_LONG if self.code_progress else self.CODE_SECONDS)
        self.code_partial = self.code_stopped = False
        latest = self._code_latest(session_id, cap, want, deadline)
        if latest is not None:
            return latest
        page = self._code("get", path, limit=200)
        events = self._data(page)
        tail = (isinstance(page, dict) and page.get("last_id")) or (events and event_id(events[-1])) or None
        self._code_tail = tail
        if not (isinstance(page, dict) and page.get("has_more")) or not events or not tail:
            log.debug("Code session: one page")
            return events
        # which end is this? Older events before it: not the start, so the
        # newest page (claude.ai's, with no cursor). Asking for newer ones
        # instead misjudged a session still running: its new events made
        # the newest page look like the oldest, and the bridge read on from
        # where an earlier read had stopped, out of time (decided 9 Nov 2026)
        seen = set(map(event_id, events))
        first = page.get("first_id") or event_id(events[0])
        older = []
        if first:
            back = self._code("get", path, limit=200, before_id=first)
            older = [e for e in self._data(back) if event_id(e) not in seen]
        if older:
            self._code_tail = tail
            page = back
            while True:
                seen.update(map(event_id, older))
                events = older + events
                first = (isinstance(page, dict) and page.get("first_id")) or event_id(older[0])
                if (not first or not (isinstance(page, dict) and page.get("has_more"))
                        or len(code_messages(events)) >= want or time.time() >= deadline
                        or self._stopped()):
                    break
                page = self._code("get", path, limit=200, before_id=first)
                older = [e for e in self._data(page) if event_id(e) not in seen]
                if not older:
                    break
            log.debug("Code session: newest first, read back")
            return events
        # nothing before it: the oldest page (or a server without before_id)
        newer = self._code_events(session_id, after=tail, cap=1)     # one page
        if not newer:       # and nothing after it either: all there is
            self._code_tail = tail
            log.debug("Code session: one page")
            return events
        # the oldest page: the newest end, if the server sorts on request
        latest = self._code_newest(session_id, path, events + newer, want, deadline)
        if latest:
            log.debug("Code session: oldest first, read with order=desc")
            return latest
        # else walk forward, keeping the latest: from where the last read
        # of this session got to (code-marks.json), or from the start
        mark = self._marks().get(session_id)
        log.debug("Code session: oldest first, walked from %s", "its mark" if mark else "the start")
        if mark:
            try:
                got = self._code_walk(session_id, mark, [], cap, deadline)
                if got:
                    return got
            except RuntimeError:
                pass
            if self.code_stopped:
                return []
            self.code_partial = False           # the mark is gone: from the start
        return self._code_walk(session_id, self._code_tail, events + newer, cap, deadline)

    def _code_walk(self, session_id, start, events, cap, deadline):
        """Forward from the end of EVENTS (with none, from START) to the
        session's end, keeping the latest CAP events. Where they begin is remembered,
        so the next read of the session starts there, not at its start;
        out of time, the next read goes on from as far as this one got."""
        mark, read, told = None if events else start, 0, time.time()
        self._code_tail = event_id(events[-1]) if events else start
        while True:
            if time.time() >= deadline or self._stopped():
                # out of time, or the Atari wants something else: the next
                # read goes on from here, keeping a page to show (had fewer
                # than CAP events come, the mark stayed where this read
                # began, and every open read the same stretch again)
                self.code_partial = True
                mark = self._walk_mark(events, mark)
                break
            more = self._code_events(session_id, after=self._code_tail, cap=cap, deadline=deadline)
            if not more:
                break
            events += more
            read += len(more)
            if len(events) > cap:
                mark = event_id(events[-cap - 1]) or mark
                events = events[-cap:]
            if self.code_progress and time.time() - told >= 5:
                self.code_progress(read)
                told = time.time()
                self._marks().set(session_id, self._walk_mark(events, mark))   # kept if cut off
        if mark:
            self._marks().set(session_id, mark)
        log.debug("Code session: walked %d events%s", read,
                  ", stopped" if self.code_stopped else ", out of time" if self.code_partial else "")
        return events

    def _stopped(self):
        if self.code_stop and self.code_stop():
            self.code_stopped = True
        return self.code_stopped

    def _walk_mark(self, events, mark):
        """Where a walk cut short goes on from: CODE_SHOWN events before as
        far as it got, so the next read has a page to show"""
        if not events:
            return mark
        keep = events[-self.CODE_SHOWN - 1] if len(events) > self.CODE_SHOWN else events[0]
        return event_id(keep) or mark

    def _code_newest(self, session_id, path, read, want, deadline):
        """The session's latest events with order=desc, oldest first; None
        where the server ignores or refuses it (the same events as READ,
        the oldest)"""
        try:
            page = self._code("get", path, limit=200, order="desc")
        except RuntimeError:
            return None
        got = self._data(page)
        seen = set(map(event_id, read))
        if not got or any(event_id(e) in seen for e in got):
            return None
        seen = set(map(event_id, got))
        newest = event_id(got[0])
        while (isinstance(page, dict) and page.get("has_more") and time.time() < deadline
               and len(code_messages(got[::-1])) < want and not self._stopped()):
            try:
                page = self._code("get", path, limit=200, order="desc",
                                  after_id=page.get("last_id") or event_id(got[-1]))
            except RuntimeError:
                break
            older = [e for e in self._data(page) if event_id(e) not in seen]
            if not older:
                break
            seen.update(map(event_id, older))
            got += older
        self._code_tail = newest
        return got[::-1]

    @staticmethod
    def _session_model(info):
        ctx = info.get("session_context") or {}
        model = ctx.get("model") or info.get("model") or ""
        return model.split("[")[0]      # "claude-opus-5-5[1m]" -> the model id

    def get_code_session(self, session_id):
        info = self._code("get", "/sessions/%s" % session_id)
        model = self._session_model(info)
        events = self._code_events(session_id)
        effort = (find_effort(info) or
                  find_effort([_event_payload(e)[1] for e in events if _event_payload(e)[0] == "system"]) or
                  self._memory().get(session_id))
        self.chat_choice = (model, effort) if model else None
        self._code_last = {session_id: (event_id(events[-1]) or self._code_tail) if events else None}
        return info.get("title") or "Untitled session", code_messages(events, self._file_line, session_id)

    # seconds to wait for the first sign of an answer: past it, the session
    # most likely can't answer (a usage limit), and the bridge, which serves
    # the Atari one command at a time, must not stay deaf for TIMEOUT
    NO_ANSWER = 90

    def send_code(self, session_id, text, on_delta, timeout=900, poll=2.0, settle=None, files=None):
        """SETTLE: stop this many seconds after the last new event once a
        reply has come (moved chats don't end their turn with a "result"
        event, so without it this would poll until TIMEOUT). An error event
        (the usage limit reached...) ends it at once, and so do NO_ANSWER
        seconds with nothing from Claude."""
        last = (getattr(self, "_code_last", None) or {}).get(session_id)
        if last is None:
            events = self._code_events(session_id)
            last = (event_id(events[-1]) or self._code_tail) if events else None
        text, rest = with_text_files(text, files)
        content = text if not rest else [{"type": "text", "text": text or "(attached)"}] + [f.block() for f in rest]
        self._code("post", "/sessions/%s/events" % session_id, {"events": [{
            "type": "user", "uuid": str(uuid.uuid4()), "session_id": session_id,
            "parent_tool_use_id": None,
            "message": {"role": "user", "content": content}}]})
        return self.follow_code(session_id, on_delta, last, timeout, poll, settle, sent=True)

    def _nap(self, seconds):
        """sleep SECONDS, or less once code_stop says the Atari wants
        something else; True then"""
        end = time.time() + seconds
        while True:
            if self.code_stop and self.code_stop():
                return True
            left = end - time.time()
            if left <= 0:
                return False
            time.sleep(min(left, 0.2))

    def follow_code(self, session_id, on_delta, last=None, timeout=900, poll=2.0, settle=None, sent=False):
        """Claude's new messages in the session, to on_delta as they come,
        until its turn ends. Anything the Atari does meanwhile (another
        session, a message of yours, New chat) stops following at once:
        the session works on on claude.ai, and opening it again shows how
        far it got (code_stopped; 2 Dec 2026: a reply that ran for minutes
        had held up everything else). SENT: a message of yours was just
        posted (NO_ANSWER applies)."""
        self.code_stopped = False
        if last is None:
            last = (getattr(self, "_code_last", None) or {}).get(session_id)
        start, said, wait = time.time(), 0, poll
        quiet_since, heard = start, False
        while time.time() - start < timeout:
            if self._nap(wait):
                self.code_stopped = True
                self._code_last = {session_id: last}
                return None
            new, after = self._code_since(session_id, last)
            if not new:
                last = after
                if settle and said and time.time() - quiet_since >= settle:
                    break
                if sent and not heard and time.time() - start >= self.NO_ANSWER:
                    self._code_last = {session_id: last}
                    raise RuntimeError(
                        "Claude hasn't answered for %d seconds. If your usage limit is reached "
                        "(F8 shows it), claude.ai can't answer until it resets. Your message "
                        "is sent; open the chat again later to see the answer." % self.NO_ANSWER)
                wait = min(wait * 1.5, 10.0)     # ask less often while it works
                continue
            wait, quiet_since = poll, time.time()
            last = after
            for role, body in code_messages(new):
                if role == "A":
                    on_delta(("\n\n" if said else "") + body)
                    said += 1
            errors = [e for e in map(_event_error, new) if e]
            if errors and not said:
                self._code_last = {session_id: last}
                raise RuntimeError("claude.ai: " + errors[-1])
            # Claude's own messages (text or tool calls): it is at work
            heard = heard or said or any(_event_payload(e)[0] in ("assistant", "result") for e in new)
            if errors or any(_event_payload(e)[0] == "result" for e in new):
                break
        else:
            on_delta("\n\n(Still working; open the session again later to see the rest.)")
        self._code_last = {session_id: last}
        return self._code("get", "/sessions/%s" % session_id).get("title")

    def set_code_model(self, session_id, model, effort):
        self._memory().set(session_id, effort)
        if model and model != "default":
            self._code("patch", "/sessions/%s" % session_id, {"session_context": {"model": model}})

    def rename_code(self, session_id, title):
        self._code("patch", "/sessions/%s" % session_id, {"title": title})

    def archive_code(self, session_id):
        self._code("post", "/sessions/%s/archive" % session_id, {})

    def _memory(self):
        if not hasattr(self, "memory"):
            self.memory = ChoiceMemory()
        return self.memory

    def remember_effort(self, chat_id, effort):
        self._memory().set(chat_id, effort)

    def set_chat_model(self, chat_id, model, effort):
        self._memory().set(chat_id, effort)     # also kept on the Pi
        # the web app keeps the model on the conversation, and the effort in
        # its settings ("effort_level"); replies sent with "model" update it too
        body = {}
        if model and model != "default":
            body["model"] = model
        if effort:
            try:
                settings = dict(self._conversation(chat_id).get("settings") or {})
                settings["effort_level"] = effort   # keep the chat's other settings
                body["settings"] = settings
            except Exception as e:
                log.info("could not read the chat's settings: %s", e)
        if body:
            try:
                self._send("put", self._item_path("CHAT", chat_id), body)
            except Exception as e:
                log.info("could not set the chat's model: %s", e)

    # the limits the ring can show, in the order it prefers them: the
    # session (5-hour) limit where the plan has one, else the weekly one
    RING_LIMITS = [("five_hour", "Session"), ("seven_day", "Week")]

    def session_usage(self, timeout=60):
        usage = self._get("/organizations/%s/usage" % self.org, timeout=timeout) or {}
        return ring_usage(usage, self.RING_LIMITS)

    def account_report(self):
        acct = self._get("/account")
        org = {}
        for m in acct.get("memberships") or []:
            if (m.get("organization") or {}).get("uuid") == self.org:
                org = m["organization"]
        log.info("plan: tier %s, billing %s, capabilities %s", org.get("rate_limit_tier"),
                 org.get("billing_type"), ",".join(map(str, org.get("capabilities") or [])))
        out = ["## Plan",
               plan_name(org.get("capabilities"), org.get("rate_limit_tier"), org.get("billing_type"))]
        out += ["", "## Usage"]
        try:
            usage = self._get("/organizations/%s/usage" % self.org) or {}
        except Exception as e:
            log.info("usage: %s", e)
            usage = None
        if not usage:
            out.append("claude.ai did not report your usage.")
        else:
            names = dict(USAGE_NAMES)
            # only the limits claude.ai's own Usage page shows; other entries
            # are internal (code names such as "iguana_necktie")
            hidden = sorted(k for k in usage if k not in names and k != "extra_usage")
            if hidden:
                log.info("usage: not shown: %s", ", ".join(hidden))
            for k in USAGE_EXPIRES:
                if usage.get(k):
                    log.info("usage: %s = %s", k, json.dumps(usage[k]))
            shown = 0
            for k in [k for k, _ in USAGE_NAMES] + ["extra_usage"]:
                u = usage.get(k)
                if not isinstance(u, dict) or u.get("utilization") is None:
                    continue
                if k == "extra_usage" and not u.get("is_enabled"):
                    continue
                if k in USAGE_EXPIRES and (float(u["utilization"]) >= 100 or _expired(u.get("resets_at"))):
                    continue        # a used-up or expired credit: claude.ai hides it too
                label = names.get(k, "Extra usage this month")
                if shown:
                    out.append("")      # a blank line between the limits
                out += usage_lines(label, u["utilization"], u.get("resets_at"),
                                   "expires" if k in USAGE_EXPIRES else "resets")
                shown += 1
            if not shown:
                out.append("No usage limits are in effect right now.")
        out += ["", "## Account"]
        name = acct.get("full_name") or acct.get("display_name")
        if name:
            out.append("Name: " + name)
        if acct.get("email_address"):
            out.append("Email: " + acct["email_address"])
        if org.get("name"):
            out.append("Organization: " + org["name"])
        if acct.get("created_at"):
            out.append("Member since: " + str(acct["created_at"])[:10])
        return "\n".join(out)

    def _conversations(self, limit, offset=0):
        return self._get("/organizations/%s/chat_conversations" % self.org,
                         limit=limit, offset=offset)

    def _recent_conversations(self, n, page=50):
        """The n most recently updated chats, fetched a page at a time."""
        out, seen = [], set()
        while len(out) < n:
            want = min(page, n - len(out))
            batch = self._conversations(want, offset=len(out))
            fresh = [c for c in batch or [] if c.get("uuid") not in seen]
            seen.update(c.get("uuid") for c in fresh)
            out += fresh
            if len(fresh) < want:
                break           # the last page (or offset is not supported)
        return out

    def list_chats(self, limit=100):
        """(id, title, pinned, updated, unread) for the most recent chats.
        claude.ai's newer list (the website's) also says when each chat was
        last read; the older one is the fallback."""
        try:
            page = self._get("/organizations/%s/chat_conversations_v2" % self.org,
                             limit=limit, offset=0, archived="false", consistency="eventual")
            convs = page.get("data", []) if isinstance(page, dict) else page
        except Exception as e:
            log.info("newer chat list unavailable (%s); using the older one", e)
            convs = self._conversations(limit)
        for c in convs:
            if c.get("workspace_session_id"):
                self._wsids()[c["uuid"]] = c["workspace_session_id"]
        return [(c["uuid"], c.get("name") or "Untitled", bool(c.get("is_starred")),
                 c.get("updated_at"), self._unread(c))
                for c in convs]

    def _unread(self, c):
        """Updated since it was last read, on claude.ai or here. Chats
        claude.ai keeps no read time for count as read."""
        read = c.get("last_read_at")
        if not read:
            return False
        # the end of the last reply; updated_at also moves on a rename
        changed = c.get("last_settled_at") or c.get("updated_at")
        mine = self._read_here().get(c.get("uuid"))
        read = max(_utc(read), _utc(mine)) if mine else _utc(read)
        return bool(changed) and _utc(changed) > read + 2

    def _read_here(self):
        """When each chat was last opened or answered on the Atari: claude.ai
        isn't told, so the bridge remembers it (in memory)."""
        if not hasattr(self, "_read_at"):
            self._read_at = {}
        return self._read_at

    def mark_read(self, chat_id):
        if chat_id:
            self._read_here()[chat_id] = time.time()
            if len(self._read_at) > 500:            # keep it bounded
                for k in sorted(self._read_at, key=self._read_at.get)[:100]:
                    del self._read_at[k]

    def list_projects(self):
        projs = self._get("/organizations/%s/projects" % self.org)
        projs = [p for p in projs if not p.get("archived_at") and not p.get("is_archived")]
        return [(p["uuid"], p.get("name") or "Untitled project", bool(p.get("is_starred")))
                for p in projs]

    def create_project(self, name):
        r = self._send("post", "/organizations/%s/projects" % self.org,
                       {"name": name, "description": "", "is_private": True})
        try:
            return r.json()["uuid"]
        except (ValueError, KeyError, TypeError):
            raise RuntimeError("claude.ai created no project (unexpected answer).")

    # The claude.ai web app's own (unofficial) endpoints for these actions.
    def _send(self, method, path, body=None):
        r = getattr(self.http, method)(self.BASE + path, json=body, timeout=60) if body is not None \
            else getattr(self.http, method)(self.BASE + path, timeout=60)
        if r.status_code >= 400:
            raise RuntimeError("claude.ai refused that (HTTP %d)." % r.status_code)
        return r

    def _item_path(self, kind, item_id):
        what = "projects" if kind == "PROJECT" else "chat_conversations"
        return "/organizations/%s/%s/%s" % (self.org, what, item_id)

    def rename(self, kind, item_id, name):
        self._send("put", self._item_path(kind, item_id), {"name": name})

    def set_pinned(self, kind, item_id, pinned):
        self._send("put", self._item_path(kind, item_id), {"is_starred": pinned})

    def delete(self, kind, item_id):
        self._send("delete", self._item_path(kind, item_id))

    def archive_project(self, project_id):
        self._send("put", self._item_path("PROJECT", project_id), {"is_archived": True})

    def move_chat(self, chat_id, project_id):
        try:
            self._send("put", self._item_path("CHAT", chat_id), {"project_uuid": project_id})
        except RuntimeError:
            self._send("post", "/organizations/%s/chat_conversations/move_many" % self.org,
                       {"conversation_uuids": [chat_id], "project_uuid": project_id})

    def project_chats(self, project_id):
        name = "Project"
        for proj in self.list_projects():
            if proj[0] == project_id:
                name = proj[1]
        try:
            convs = self._get("/organizations/%s/projects/%s/conversations" % (self.org, project_id))
        except Exception:
            convs = [c for c in self._conversations(500) if c.get("project_uuid") == project_id]
        return name, [(c["uuid"], c.get("name") or "Untitled", bool(c.get("is_starred")),
                       c.get("updated_at"))
                      for c in convs]

    def _conversation(self, chat_id):
        return self._get("/organizations/%s/chat_conversations/%s" % (self.org, chat_id),
                         tree="True", rendering_mode="messages", render_all_tools="true")

    @staticmethod
    def _current_branch(conv):
        msgs = conv.get("chat_messages") or []
        by_id = {m["uuid"]: m for m in msgs}
        leaf = conv.get("current_leaf_message_uuid")
        if leaf not in by_id:
            return sorted(msgs, key=lambda m: m.get("index", 0))
        branch = []
        while leaf in by_id:
            branch.append(by_id[leaf])
            leaf = by_id[leaf].get("parent_message_uuid")
        return branch[::-1]

    def get_chat(self, chat_id):
        conv = self._conversation(chat_id)
        effort = find_effort(conv) or self._memory().get(chat_id)
        self.chat_choice = (conv.get("model"), effort) if conv.get("model") else None
        self.chat_readonly = False
        out = []
        for m in self._current_branch(conv):
            role = "U" if m.get("sender") == "human" else "A"
            out.append((role, _text_of(m) + self._files_of(chat_id, m)))
        self._harvest_artifacts(conv)
        if conv.get("workspace_upgraded"):
            out = self._moved_messages(chat_id, conv, out)
        self.mark_read(chat_id)
        return conv.get("name") or "Untitled", out

    # -- chats claude.ai moved to its newer chat system -----------------
    # A moved chat ("workspace_upgraded") is continued in a session of the
    # same sessions API as Claude Code (its workspace_session_id); the
    # classic completion endpoint answers 409 conversation_upgraded.
    def _moved_session(self, conv):
        """A moved chat's session id. claude.ai's single-chat reply leaves
        it out; its newer chat list (chat_conversations_v2) has it."""
        if not conv.get("workspace_upgraded"):
            return None
        cid = conv.get("uuid")
        sid = conv.get("workspace_session_id") or self._wsids().get(cid)
        if sid:
            return sid
        for offset in range(0, 500, 100):
            try:
                page = self._get("/organizations/%s/chat_conversations_v2" % self.org,
                                 limit=100, offset=offset, archived="false",
                                 consistency="eventual")
            except Exception as e:
                log.info("could not list chats to find a moved chat's session: %s", e)
                return None
            batch = page.get("data", []) if isinstance(page, dict) else (page or [])
            for c in batch:
                if c.get("workspace_session_id"):
                    self._wsids()[c.get("uuid")] = c["workspace_session_id"]
            if cid in self._wsids():
                return self._wsids()[cid]
            if not (isinstance(page, dict) and page.get("has_more")) or not batch:
                break
        log.info("moved chat %s: no session found in the chat list", cid)
        return None

    def _wsids(self):
        if not hasattr(self, "_wsid_cache"):
            self._wsid_cache = {}
        return self._wsid_cache

    def _moved_messages(self, chat_id, conv, classic):
        """The classic messages plus what was said since the move, from
        the chat's session. A chat whose session can't be read is shown
        read-only."""
        sid = self._moved_session(conv)
        if not sid:
            self.chat_readonly = True
            return classic
        try:
            events = self._code_events(sid)
        except Exception as e:
            log.info("moved chat %s: could not read session %s: %s", chat_id, sid, e)
            self.chat_readonly = True
            return classic
        self._code_last = {sid: (event_id(events[-1]) or self._code_tail) if events else None}
        return merge_moved(classic, code_messages(events, self._file_line, sid))

    def send_moved(self, chat_id, sid, text, on_delta, files=None):
        try:
            title = self.send_code(sid, text, on_delta, timeout=600, settle=8, files=files)
        except RuntimeError as e:
            raise RuntimeError("ClaudeST could not continue this moved chat: %s. You can "
                               "start a new chat, or continue this one on claude.ai." % e)
        return chat_id, title

    def _post_file(self, url, f):
        if self.impersonating:          # curl_cffi has its own multipart form
            from curl_cffi import CurlMime
            form = CurlMime()
            form.addpart(name="file", content_type=f.mime, filename=f.name, data=f.data)
            try:
                return self.http.post(url, multipart=form, timeout=600)
            finally:
                form.close()
        return self.http.post(url, files={"file": (f.name, f.data, f.mime)}, timeout=600)

    def _upload(self, f, chat_id):
        """A file up to claude.ai, as its website does: -> its uuid for the
        message's "files". Pictures and PDFs go to the uploader; a kind it
        doesn't take goes to the chat's own computer (code execution)."""
        tried = []
        for url in ("%s/%s/upload" % (self.BASE, self.org),
                    "%s/organizations/%s/conversations/%s/wiggle/upload-file" % (self.BASE, self.org, chat_id)):
            r = self._post_file(url, f)
            if r.status_code < 400:
                got = r.json()
                fid = got.get("file_uuid") or got.get("uuid") or got.get("id")
                if fid:
                    return fid
                log.info("upload of %s: no file id in %s", f.name, str(got)[:300])
                tried.append("no file id")
                continue
            detail = _error_text(r) if r.content else ""
            log.info("upload of %s refused: HTTP %d %s", f.name, r.status_code, detail)
            tried.append("HTTP %d%s" % (r.status_code, ": " + detail[:150] if detail else ""))
        raise RuntimeError("claude.ai didn't take %s (%s). If it's not a picture or PDF, turn on "
                           "code execution and file creation in claude.ai's settings." % (f.name, "; ".join(tried)))

    def send(self, chat_id, project_id, text, on_delta, files=None):
        title = None
        if not chat_id:
            chat_id = str(uuid.uuid4())
            body = {"uuid": chat_id, "name": ""}
            if project_id:
                body["project_uuid"] = project_id
            r = self._post("/organizations/%s/chat_conversations" % self.org, body)
            r.raise_for_status()
            parent = self.ROOT_PARENT
            new = True
            try:                        # files go up first, as on the website
                uploaded = [self._upload(f, chat_id) for f in files or [] if f.text is None]
            except Exception:
                try:                    # leave no empty chat behind
                    self.delete("CHAT", chat_id)
                except Exception as e:
                    log.info("could not delete the empty chat: %s", e)
                raise
        else:
            conv = self._conversation(chat_id)
            sid = self._moved_session(conv)
            if sid:
                cid, stitle = self.send_moved(chat_id, sid, text, on_delta, files)
                return cid, conv.get("name") or stitle or text[:40]
            uploaded = [self._upload(f, chat_id) for f in files or [] if f.text is None]
            parent = conv.get("current_leaf_message_uuid") or self.ROOT_PARENT
            title = conv.get("name")
            new = False

        body = {
            "prompt": text,
            "parent_message_uuid": parent,
            "timezone": _local_tz(),
            # text files with their text, as claude.ai's website sends them
            "attachments": [{"file_name": f.name, "file_type": "text/plain", "file_size": len(f.data),
                             "extracted_content": f.text} for f in files or [] if f.text is not None],
            "files": uploaded,
            "rendering_mode": "messages",
        }
        if self.model and self.model != "default":
            body["model"] = self.model
        if self.effort:
            body["effort"] = self.effort      # unofficial: dropped if refused

        def post(body):
            return self._post("/organizations/%s/chat_conversations/%s/completion" % (self.org, chat_id),
                              body, stream=True, timeout=600,
                              headers={"Accept": "text/event-stream"})
        r = post(body)
        if r.status_code in (400, 422) and "effort" in body:
            del body["effort"]
            r = post(body)
            if r.status_code < 400:
                on_delta("(claude.ai did not take the effort setting, so this reply "
                         "uses the model's own.)\n\n")
        # 409 Conflict: the chat moved on (a newer message, or a reply still
        # being written, e.g. from the website). Wait, fetch the chat's
        # latest message again and retry; last, try without model/effort.
        for attempt in range(3):
            if r.status_code != 409:
                break
            detail = _error_text(r, 3000)
            log.info("completion conflict (409), attempt %d: %s", attempt + 1, detail)
            if "conversation_upgraded" in detail:
                # claude.ai moved this chat to its newer system, which this
                # interface can read but not continue: retrying can't help
                raise RuntimeError(
                    "claude.ai has moved this chat to its new chat system, which ClaudeST "
                    "can't continue yet. You can still read it here; to keep going, start "
                    "a new chat, or continue this one on claude.ai.")
            time.sleep(2 * (attempt + 1))
            try:
                conv = self._conversation(chat_id)
                body["parent_message_uuid"] = conv.get("current_leaf_message_uuid") or self.ROOT_PARENT
            except Exception as e:
                log.info("could not reload the chat: %s", e)
            if attempt == 2:
                body.pop("effort", None)
                body.pop("model", None)
            r = post(body)
        if r.status_code >= 400:
            detail = _error_text(r, 3000)
            log.info("completion failed: HTTP %d %s", r.status_code, detail)
            detail = detail[:300]
            if r.status_code == 429:
                raise RuntimeError(
                    "claude.ai says too many requests (HTTP 429). You may have reached your "
                    "usage limit: press F8 to see your usage, or wait a few minutes. "
                    + (("claude.ai: " + detail) if detail else ""))
            raise RuntimeError("claude.ai completion failed: HTTP %d%s" % (
                r.status_code, (": " + detail) if detail else ""))
        for raw in r.iter_lines():
            if not raw:
                continue
            line = raw.decode("utf-8", "replace") if isinstance(raw, bytes) else raw
            if not line.startswith("data:"):
                continue
            try:
                ev = json.loads(line[5:].strip())
            except ValueError:
                continue
            t = ev.get("type")
            if t == "completion" and ev.get("completion"):
                on_delta(ev["completion"])
            elif t == "content_block_delta":
                d = ev.get("delta") or {}
                if d.get("type") == "text_delta":
                    on_delta(d.get("text", ""))
            elif t == "content_block_start":
                cb = ev.get("content_block") or {}
                if cb.get("type") == "tool_use" and cb.get("name") == "artifacts":
                    on_delta("\n\n[Creating an artifact...]\n\n")
            elif t == "error":
                err = ev.get("error") or {}
                raise RuntimeError(err.get("message") or "claude.ai returned an error")

        if new:
            try:
                r = self._post("/organizations/%s/chat_conversations/%s/title" % (self.org, chat_id),
                               {"message_content": text, "recent_titles": []})
                if r.ok:
                    title = r.json().get("title")
            except Exception:
                pass
            if not title:
                try:
                    title = self._conversation(chat_id).get("name")
                except Exception:
                    pass
        return chat_id, title or text[:40]

    # Artifacts live inside conversations as "artifacts" tool calls; there
    # is no account-wide listing, so scan the most recent chats.
    def _harvest_artifacts(self, conv):
        cname = conv.get("name") or "Untitled"
        self._conv_uuid = conv.get("uuid", "")
        cid = self._conv_uuid[:8]
        msgs = sorted(conv.get("chat_messages") or [], key=lambda m: m.get("index", 0))
        for m in msgs:
            self._when = m.get("created_at") or conv.get("updated_at") or ""
            for block in m.get("content") or []:
                t = block.get("type")
                if t == "tool_use":
                    self._artifact_from_tool(cid, cname, block.get("name"), block.get("input") or {})
                elif t == "text" and block.get("text"):
                    self._artifacts_from_text(cid, cname, block["text"])
            if not m.get("content") and m.get("text"):
                self._artifacts_from_text(cid, cname, m["text"])

    def _art(self, key, title, cname):
        art = self._artifacts.setdefault(
            key, {"title": title, "content": "", "chat": cname, "type": "", "language": "",
                  "path": "", "when": "", "created": "", "conv": "", "remote": False})
        when = getattr(self, "_when", "") or ""
        art["when"] = max(art["when"], when)
        art["created"] = min(art.get("created") or when, when) if when else art.get("created", "")
        art["conv"] = getattr(self, "_conv_uuid", "")
        return art

    def _artifact_from_tool(self, cid, cname, name, inp):
        if name == "artifacts":
            aid = inp.get("id")
            if not aid:
                return
            art = self._art(cid + ":" + aid, inp.get("title") or aid, cname)
            for f in ("title", "type", "language"):
                if inp.get(f):
                    art[f] = inp[f]
            cmd = inp.get("command", "create")
            if cmd in ("create", "rewrite") and "content" in inp:
                art["content"] = inp["content"]
            elif cmd == "update" and inp.get("old_str") is not None:
                art["content"] = art["content"].replace(inp["old_str"], inp.get("new_str", ""), 1)
        elif name in ("create_file", "str_replace") and inp.get("path"):
            path = inp["path"]
            art = self._art(cid + ":" + path, os.path.basename(path), cname)
            art["path"] = path
            if name == "create_file":
                art["content"] = inp.get("file_text", inp.get("content", ""))
            elif inp.get("old_str") is not None:
                art["content"] = art["content"].replace(inp["old_str"], inp.get("new_str", ""), 1)
        elif name == "present_files":
            paths = inp.get("filepaths") or inp.get("paths") or inp.get("files") or []
            for path in [paths] if isinstance(paths, str) else paths:
                if not isinstance(path, str):
                    continue
                art = self._art(cid + ":" + path, os.path.basename(path), cname)
                art["path"] = path
                if not art["content"]:
                    art["remote"] = True    # made by a script: fetch it when needed

    def _artifacts_from_text(self, cid, cname, text):
        # links to files Claude made: [View it](computer:///mnt/user-data/outputs/x.docx)
        for path in _FILE_LINK.findall(text):
            path = unquote(path)
            art = self._art(cid + ":" + path, os.path.basename(path), cname)
            art["path"] = path
            if not art["content"]:
                art["remote"] = True
        for attrs, body in _ANT_ARTIFACT.findall(text):
            a = dict(_ATTR.findall(attrs))
            aid = a.get("identifier") or a.get("title") or "artifact"
            art = self._art(cid + ":" + aid, a.get("title") or aid, cname)
            art.update({k: a[k] for k in ("type", "language", "title") if a.get(k)})
            art["content"] = body.strip("\n")

    def list_artifacts(self, progress=None):
        convs = self._recent_conversations(self.artifact_scan)
        todo = [c for c in convs
                if not (c.get("updated_at") and self._scanned.get(c["uuid"]) == c["updated_at"])]
        for i, c in enumerate(todo):
            if progress and len(todo) > 3:
                progress(i + 1, len(todo))
            try:
                self._harvest_artifacts(self._conversation(c["uuid"]))
                self._scanned[c["uuid"]] = c.get("updated_at") or ""
            except Exception as e:
                log.info("skipping chat %s: %s", c["uuid"], e)
        self.last_scan = len(convs)
        # forget chats that were deleted or fell out of the scan, and their
        # artifacts, so the list stays accurate and memory stays bounded
        recent = {c["uuid"] for c in convs}
        for uid in [u for u in self._scanned if u not in recent]:
            del self._scanned[uid]
        short = {u[:8] for u in recent}
        for key in [k for k in self._artifacts if k.split(":", 1)[0] not in short]:
            del self._artifacts[key]
        # newest first: by when Claude last updated each artifact, then by
        # when it was created; dated, so the list gets date headings
        arts = self._artifacts
        keys = sorted(arts, key=lambda k: (arts[k]["when"], arts[k].get("created", "")), reverse=True)
        return [(k, arts[k]["title"], False, arts[k]["when"] or None) for k in keys]

    def _files_of(self, cid, m):
        """FILE lines for a message's files: those attached to it (where
        claude.ai keeps only their text, the text) and those Claude made
        (computer:// links, present_files), each one saveable by its id"""
        out, seen = [], set()
        for key in ("attachments", "files", "files_v2"):
            for f in m.get(key) or []:
                name = isinstance(f, dict) and (f.get("file_name") or f.get("name"))
                if not name or name in seen:
                    continue
                seen.add(name)
                src = {"name": name, "conv": cid, "path": "/mnt/user-data/uploads/" + name, "urls": []}
                if key == "attachments" and f.get("extracted_content") is not None:
                    src["text"] = f["extracted_content"]
                for k in ("document_asset", "preview_asset"):
                    a = f.get(k)
                    if isinstance(a, dict) and a.get("url"):
                        src["urls"].append(a["url"])
                if f.get("preview_url"):
                    src["urls"].append(f["preview_url"])
                uid = f.get("file_uuid") or f.get("uuid") or f.get("id") or name
                out.append(self._file_line("Attached " + name, "%s:%s" % (cid, uid), **src))
        if m.get("sender") != "human":
            content = m.get("content")
            blocks = content if isinstance(content, list) else []
            texts = [m.get("text") or ""] + [b.get("text") or "" for b in blocks if b.get("type") == "text"]
            paths = [unquote(p) for t in texts for p in _FILE_LINK.findall(t)]
            for b in blocks:
                if b.get("type") == "tool_use" and b.get("name") == "present_files":
                    inp = b.get("input") or {}
                    got = inp.get("filepaths") or inp.get("paths") or inp.get("files") or []
                    paths += [p for p in ([got] if isinstance(got, str) else got) if isinstance(p, str)]
            for path in paths:
                if path in seen:
                    continue
                seen.add(path)
                out.append(self._file_line("File " + os.path.basename(path), "%s:%s" % (cid, path),
                                           name=os.path.basename(path), conv=cid, path=path, urls=[]))
        return "".join(out)

    def _chat_file_bytes(self, f):
        """A chat's file from claude.ai: an upload from its own asset (a
        PDF's document, a picture's preview), else from the chat's file
        store (a file Claude made, or one put on its computer)"""
        tried = []
        for url in f.get("urls") or []:
            # claude.ai's own only: self.http sends the session key with every
            # request, so a URL to any other host (or plain http) is never
            # asked for (guideline 7.3)
            if url.startswith("/") and not url.startswith("//"):
                url = "https://claude.ai" + url
            elif not url.startswith("https://claude.ai/"):
                tried.append("not claude.ai's")
                continue
            r = self.http.get(url, timeout=60)
            if r.status_code == 200 and r.content:
                log.info("a chat's file: from its asset URL, %d bytes", len(r.content))
                return r.content
            tried.append("HTTP %s" % r.status_code)
        if f.get("path"):
            try:
                data = self._download({"conv": f["conv"], "path": f["path"]})
                log.info("a chat's file: from the chat's file store, %d bytes", len(data))
                return data
            except RuntimeError:
                tried.append("not in the chat's file store")
        # (no file name: the bridge's log takes this text too, guideline 7.3)
        raise RuntimeError("claude.ai would not hand over that file (%s)." % ("; ".join(tried) or "no source"))

    def _download(self, a):
        """The bytes of a file Claude made in a conversation's file store."""
        from urllib.parse import quote
        last = None
        for path in ("/organizations/%s/conversations/%s/wiggle/download-file?path=%s",
                     "/organizations/%s/chat_conversations/%s/wiggle/download-file?path=%s"):
            r = self.http.get(self.BASE + path % (self.org, a["conv"], quote(a["path"], safe="")),
                              timeout=60)
            if r.status_code == 200:
                return r.content
            last = r.status_code
        # (no file name: the bridge's log takes this text too, guideline 7.3)
        raise RuntimeError("claude.ai would not hand over that file (HTTP %s)." % last)

    def _artifact_bytes(self, a):
        """A file made by a script is downloaded when needed and held only
        until the Atari has it (see forget_artifact_data)."""
        if a["remote"] and "data" not in a:
            a["data"] = self._download(a)
        return a.get("data")

    def forget_artifact_data(self, artifact_id):
        a = self._artifacts.get(artifact_id)
        if a:
            a.pop("data", None)

    def artifact_name(self, artifact_id):
        a = self._artifacts.get(artifact_id)
        if not a:
            raise RuntimeError("Artifact not found - reopen the Artifacts list.")
        return artifact_filename(a["title"], a.get("type", ""), a.get("language", ""), a.get("path", ""))

    def get_artifact(self, artifact_id):
        a = self._artifacts.get(artifact_id)
        if not a:
            return "Artifact", "(artifact not found - reopen the Artifacts list)"
        if a["remote"]:
            data = self._artifact_bytes(a)
            a.pop("data", None)         # shown now; downloaded again to save
            ext = a["path"].rsplit(".", 1)[-1].lower() if "." in a["path"] else ""
            if ext == "docx":
                return a["title"], "From chat: %s\n\n%s" % (a["chat"], docx_text(data))
            if ext in _TEXT_EXT:
                return a["title"], "From chat: %s\n\n```%s\n%s\n```" % (
                    a["chat"], ext, data.decode("utf-8", "replace"))
            return a["title"], ("From chat: %s\n\nThis is a %s file (%d bytes), which can't "
                                "be shown here. Right-click it and choose Save to disk."
                                % (a["chat"], ext.upper() or "binary", len(data)))
        return a["title"], "From chat: %s\n\n```%s\n%s\n```" % (a["chat"], a.get("language", ""), a["content"])

    def artifact_file(self, artifact_id):
        a = self._artifacts.get(artifact_id)
        if not a:
            raise RuntimeError("Artifact not found - reopen the Artifacts list.")
        name = artifact_filename(a["title"], a.get("type", ""), a.get("language", ""), a.get("path", ""))
        if a["remote"]:
            return name, self._artifact_bytes(a)    # bytes: saved as they are
        return name, a["content"]

    def probe(self, limit=100, word=None):
        """What the recent chats contain, without any content: for the
        bridge's --probe option, to see where a missing artifact went.
        With a word, also say which chats have it in their title, how
        recent they are and which tools and files they use."""
        from collections import Counter
        seen = Counter()
        convs = self._recent_conversations(limit)
        for pos, c in enumerate(convs, 1):
            conv = self._conversation(c["uuid"])
            if word and word.lower() in (c.get("name") or "").lower():
                print("chat #%d: %s (updated %s)" % (pos, c.get("name"), c.get("updated_at")))
                print("    model: %r  effort found: %r  settings: %s" % (
                    conv.get("model"), find_effort(conv),
                    sorted((conv.get("settings") or {}).items())))
                print("    model fields in the chat list: %s" % {
                    k: v for k, v in c.items() if "model" in k.lower()})
                for m in conv.get("chat_messages") or []:
                    for block in m.get("content") or []:
                        if block.get("type") == "tool_use":
                            inp = block.get("input") or {}
                            print("    tool %s: %s %s" % (block.get("name"), sorted(inp),
                                  inp.get("path") or inp.get("filepaths") or inp.get("title") or ""))
            for m in conv.get("chat_messages") or []:
                for block in m.get("content") or []:
                    t = block.get("type")
                    seen[t + (":" + block.get("name") if t == "tool_use" else "")] += 1
                    if t == "text" and "<antArtifact" in (block.get("text") or ""):
                        seen["text:<antArtifact>"] += 1
                if not m.get("content") and "<antArtifact" in (m.get("text") or ""):
                    seen["text:<antArtifact>"] += 1
        return seen


class LazyBackend:
    """Builds the real backend on first use and retries on later commands if
    that fails (no network yet at boot, expired session key...). The error
    is shown on the Atari instead of crashing an unattended gateway."""

    def __init__(self, factory, name):
        self.factory = factory
        self.name = name
        self.real = None

    def _get(self):
        if self.real is None:
            self.real = self.factory()
        return self.real

    def whoami(self):
        return self.real.whoami() if self.real else self.name

    def __getattr__(self, attr):
        return getattr(self._get(), attr)

    def __setattr__(self, attr, value):
        """what the bridge sets (code_progress, code_stop) goes to the real
        backend: kept here, an open had 25 s, not CODE_LONG, and said "too
        long to read" (27 Nov 2026)"""
        if attr in ("factory", "name", "real"):
            object.__setattr__(self, attr, value)
        else:
            setattr(self._get(), attr, value)


# ---------------------------------------------------------------------------
# Official Anthropic API, local history
# ---------------------------------------------------------------------------

ST_SYSTEM = (
    "You are Claude, talking to the user through ClaudeST, a client running on "
    "an Atari ST/Falcon with a monochrome 80-column text display. Prefer plain "
    "prose and simple lists; avoid emoji, wide tables and images."
)


class ApiBackend(Backend):
    name = "Anthropic API"

    def __init__(self, store_dir, model="claude-opus-5-5"):
        import anthropic
        self.client = anthropic.Anthropic()
        self.model = model
        self.effort = default_effort(model)
        self.dir = os.path.expanduser(store_dir)
        os.makedirs(os.path.join(self.dir, "chats"), exist_ok=True)

    def _path(self, chat_id):
        if not re.fullmatch(r"[0-9a-f]{32}", chat_id or ""):
            raise ValueError("bad chat id")
        return os.path.join(self.dir, "chats", chat_id + ".json")

    def _load(self, chat_id):
        with open(self._path(chat_id)) as f:
            return json.load(f)

    def _save(self, chat):
        chat["updated"] = time.time()
        with open(self._path(chat["id"]), "w") as f:
            json.dump(chat, f, indent=1)

    def _all(self):
        chats = []
        d = os.path.join(self.dir, "chats")
        for fn in os.listdir(d):
            if fn.endswith(".json"):
                try:
                    with open(os.path.join(d, fn)) as f:
                        chats.append(json.load(f))
                except (OSError, ValueError):
                    pass
        return sorted(chats, key=lambda c: -c.get("updated", 0))

    def _projects(self):
        p = os.path.join(self.dir, "projects.json")
        if not os.path.exists(p):
            return []
        with open(p) as f:
            return json.load(f)

    def whoami(self):
        return "API " + dict(self.models()).get(self.model, self.model)

    def account_report(self):
        key = os.environ.get("ANTHROPIC_API_KEY", "")
        return "\n".join([
            "## Plan",
            "Anthropic API, billed per token (see the Claude Console for your bill)",
            "",
            "## Usage",
            "Since the gateway started: %d tokens in, %d tokens out"
            % (getattr(self, "used_in", 0), getattr(self, "used_out", 0)),
            "",
            "## Account",
            "API key: ...%s" % key[-6:] if key else "API key: from the gateway's credentials",
            "Model: %s" % dict(self.models()).get(self.model, self.model),
        ])

    def models(self):
        known = dict(MODELS)
        return MODELS if self.model in known else [(self.model, self.model[7:19])] + MODELS

    def _save_projects(self, projects):
        with open(os.path.join(self.dir, "projects.json"), "w") as f:
            json.dump(projects, f, indent=1)

    def list_chats(self, limit=100):
        return [(c["id"], c["title"], bool(c.get("pinned")), c.get("updated"))
                for c in self._all()[:limit]]

    def list_projects(self):
        return [(p["id"], p["name"], bool(p.get("pinned")))
                for p in self._projects() if not p.get("archived")]

    def project_chats(self, project_id):
        name = next((p["name"] for p in self._projects() if p["id"] == project_id), "Project")
        return name, [(c["id"], c["title"], bool(c.get("pinned")), c.get("updated"))
                      for c in self._all() if c.get("project") == project_id]

    def create_project(self, name):
        projects = self._projects()
        pid = uuid.uuid4().hex[:12]
        projects.append({"id": pid, "name": name})
        self._save_projects(projects)
        return pid

    def _edit_project(self, project_id, **changes):
        projects = self._projects()
        for p in projects:
            if p["id"] == project_id:
                p.update(changes)
        self._save_projects(projects)

    def rename(self, kind, item_id, name):
        if kind == "PROJECT":
            return self._edit_project(item_id, name=name)
        chat = self._load(item_id)
        chat["title"] = name
        self._save(chat)

    def set_pinned(self, kind, item_id, pinned):
        if kind == "PROJECT":
            return self._edit_project(item_id, pinned=pinned)
        chat = self._load(item_id)
        chat["pinned"] = pinned
        self._save(chat)

    def delete(self, kind, item_id):
        if kind == "PROJECT":
            self._save_projects([p for p in self._projects() if p["id"] != item_id])
            for c in self._all():  # its chats stay, outside any project
                if c.get("project") == item_id:
                    c["project"] = None
                    self._save(c)
            return
        os.remove(self._path(item_id))

    def archive_project(self, project_id):
        self._edit_project(project_id, archived=True)

    def move_chat(self, chat_id, project_id):
        chat = self._load(chat_id)
        chat["project"] = project_id
        self._save(chat)

    def set_chat_model(self, chat_id, model, effort):
        chat = self._load(chat_id)
        chat["model"], chat["effort"] = model, effort
        self._save(chat)

    def get_chat(self, chat_id):
        c = self._load(chat_id)
        self.chat_choice = (c["model"], c.get("effort", "")) if c.get("model") else None
        return c["title"], [("U" if m["role"] == "user" else "A", _plain(m["content"])) for m in c["messages"]]

    def send(self, chat_id, project_id, text, on_delta, files=None):
        if chat_id:
            chat = self._load(chat_id)
        else:
            chat = {"id": uuid.uuid4().hex, "title": text.strip()[:40] or (files[0].name if files else "New chat"),
                    "project": project_id, "messages": []}
        system = ST_SYSTEM
        proj = next((p for p in self._projects() if p["id"] == chat.get("project")), None)
        if proj and proj.get("instructions"):
            system += "\n\nProject instructions:\n" + proj["instructions"]
        text, rest = with_text_files(text, files)
        chat["messages"].append({"role": "user", "content": text if not rest else
                                 [{"type": "text", "text": text or "(attached)"}] + [f.block() for f in rest]})

        reply = []
        extra = {}
        if self.effort:
            extra["output_config"] = {"effort": self.effort}
        if self.model in FALLBACK_MODELS:
            extra.update(betas=["server-side-fallback-2026-07-01"], fallbacks="default")
        with self.client.beta.messages.stream(
            model=self.model,
            max_tokens=16000,
            system=system,
            messages=chat["messages"],
            **extra,
        ) as stream:
            for delta in stream.text_stream:
                reply.append(delta)
                on_delta(delta)
            final = stream.get_final_message()
        u = getattr(final, "usage", None)
        if u is not None:
            self.used_in = getattr(self, "used_in", 0) + (getattr(u, "input_tokens", 0) or 0)
            self.used_out = getattr(self, "used_out", 0) + (getattr(u, "output_tokens", 0) or 0)
        if final.stop_reason == "refusal":
            note = "\n\n(Claude declined to answer this request.)"
            reply.append(note)
            on_delta(note)
        chat["messages"].append({"role": "assistant", "content": "".join(reply)})
        chat["model"], chat["effort"] = self.model, self.effort
        self._save(chat)
        return chat["id"], chat["title"]

    _FENCE = re.compile(r"```(\w*)\n(.*?)```", re.S)

    def _artifact_index(self):
        out = []
        for c in self._all():
            n = 0
            for m in c["messages"]:
                if m["role"] != "assistant":
                    continue
                for lang, body in self._FENCE.findall(m["content"]):
                    if body.count("\n") < 4:
                        continue
                    n += 1
                    out.append(("%s.%d" % (c["id"], n), "%s %d: %s" % (lang or "code", n, c["title"]),
                                lang, body, c["title"]))
        return out

    def list_artifacts(self, progress=None):
        return [(a[0], a[1]) for a in self._artifact_index()]

    def get_artifact(self, artifact_id):
        for aid, label, lang, body, chat in self._artifact_index():
            if aid == artifact_id:
                return label, "From chat: %s\n\n```%s\n%s```" % (chat, lang, body)
        return "Artifact", "(not found)"

    def artifact_file(self, artifact_id):
        for aid, label, lang, body, chat in self._artifact_index():
            if aid == artifact_id:
                return artifact_filename(chat, language=lang), body
        raise RuntimeError("Artifact not found.")


# ---------------------------------------------------------------------------
# Demo
# ---------------------------------------------------------------------------

class DemoBackend(Backend):
    name = "demo"

    def session_usage(self, timeout=60):
        """A pretend session limit that grows a little with each message."""
        from datetime import datetime, timedelta, timezone
        said = sum(len(c.get("messages", [])) for c in self.chats.values())
        when = datetime.now(timezone.utc) + timedelta(hours=2, minutes=10)
        return min(100.0, 10.0 + 2.5 * said), when.isoformat()

    def __init__(self):
        self.chats = {
            "d1": {"title": "Atari Falcon DSP tricks", "project": "p1", "messages": [
                ("U", "What can the Falcon's DSP56001 do for audio?"),
                ("A", "Quite a lot. The **DSP56001** runs at 32 MHz and can:\n\n"
                      "- mix several channels of 16-bit audio in real time\n"
                      "- run MP3 decoding (as in *Aniplayer*)\n"
                      "- do effects like reverb and EQ\n\n"
                      "## Getting started\n\nLoad a program with `Dsp_LoadProg()` and "
                      "talk to it through the host port.")]},
            "d2": {"title": "Fix my GFA BASIC loop", "project": None, "messages": [
                ("U", "Why is my FOR loop so slow in GFA BASIC?" + self._file_line(
                    "Attached LOOP.LST", "d2:loop", name="LOOP.LST",
                    text="FOR i=1 TO 1000\n  PLOT i,100\nNEXT i\n")),
                ("A", "Use integer variables (`i%`) instead of floats, and compile it "
                      "with the GFA compiler:\n\n```\nFOR i%=1 TO 1000\n  PLOT i%,100\nNEXT i%\n```"
                      + self._file_line("File loop_fast.lst", "d2:fast", name="loop_fast.lst",
                                        text="FOR i%=1 TO 1000\n  PLOT i%,100\nNEXT i%\n")
                      + self._file_line("File timing.png", "d2:png", name="timing.png",
                                        data=b"\x89PNG\r\n\x1a\n" + bytes(range(256))))]},
            "d3": {"title": "Ideas for a demoscene intro", "project": None, "unread": True, "messages": [
                ("U", "Give me three ideas for a 4KB intro."),
                ("A", "1. A rotozoomer with a Claude spark\n2. Raster bars synced to YM music\n"
                      "3. A sync-scroller greeting every ST in the house")]},
        }
        self.chats["d2"]["model"] = ("claude-sonnet-4-20250514", "")    # an older chat
        self.chats["d4"] = {"title": "שאלה על Atari Falcon", "project": None, "messages": [
            ("U", "מה זה Atari Falcon?"),
            ("A", "ה-Atari Falcon 030 הוא מחשב ביתי משנת 1992, עם מעבד Motorola 68030 "
                  "ומעבד אותות DSP56001 (במהירות 32 מגה-הרץ).\n\n"
                  "## יתרונות\n\n- סאונד של 16 ביט\n- גרפיקה של עד 65,536 צבעים\n\n"
                  "It was the last computer Atari made, אחרי ה-TT030.")]}
        self.projects = {"p1": {"name": "Falcon audio"}, "p2": {"name": "Demoscene"}}
        for cid, days in (("d1", 0), ("d2", 1), ("d3", 3), ("d4", 20)):
            self.chats[cid]["updated"] = time.time() - days * 86400
        self.code = {
            "session_d1": {"title": "Port the bridge to MicroPython", "model": "claude-sonnet-5-5",
                           "messages": [
                ("U", "Can claude_bridge.py run on a Pico W?"),
                ("A", "Mostly. I'll check what it imports.\n\n" + GREY + "Ran grep -n ^import bridge/*.py"
                      "\n\nIt needs sockets and hashlib, both in MicroPython; serial would "
                      "use machine.UART instead of pyserial.")]},
            "session_d2": {"title": "Fix the 68000 store-merging crash", "messages": [
                ("U", "CLAUDEST.PRG crashes on /connect"),
                ("A", GREY + "Read claudest.c\n\nGCC merged two byte stores into one word write "
                      "at an odd address. Building with -fno-store-merging fixes it.")]},
        }

    def list_chats(self, limit=100):
        return [(k, v["title"], v.get("pinned", False), v.get("updated"), v.get("unread", False))
                for k, v in self.chats.items()][:limit]

    def mark_read(self, chat_id):
        if chat_id in self.chats:
            self.chats[chat_id]["unread"] = False

    def list_projects(self):
        return [(k, p["name"], p.get("pinned", False))
                for k, p in self.projects.items() if not p.get("archived")]

    def create_project(self, name):
        pid = "p%d" % (len(self.projects) + 1)
        while pid in self.projects:
            pid += "x"
        self.projects[pid] = {"name": name}
        return pid

    def project_chats(self, project_id):
        return self.projects.get(project_id, {}).get("name", "Project"), [
            (k, v["title"], v.get("pinned", False), v.get("updated"))
            for k, v in self.chats.items() if v["project"] == project_id]

    def _item(self, kind, item_id):
        table = self.projects if kind == "PROJECT" else self.chats
        if item_id not in table:
            raise KeyError("no such %s" % kind.lower())
        return table[item_id]

    def rename(self, kind, item_id, name):
        self._item(kind, item_id)["name" if kind == "PROJECT" else "title"] = name

    def set_pinned(self, kind, item_id, pinned):
        self._item(kind, item_id)["pinned"] = pinned

    def delete(self, kind, item_id):
        self._item(kind, item_id)
        if kind == "PROJECT":
            del self.projects[item_id]
            for c in self.chats.values():
                if c["project"] == item_id:
                    c["project"] = None
        else:
            del self.chats[item_id]

    def archive_project(self, project_id):
        self._item("PROJECT", project_id)["archived"] = True

    def move_chat(self, chat_id, project_id):
        self._item("PROJECT", project_id)
        self._item("CHAT", chat_id)["project"] = project_id

    def set_chat_model(self, chat_id, model, effort):
        self.chats[chat_id]["model"] = (model, effort)

    def get_chat(self, chat_id):
        c = self.chats[chat_id]
        self.chat_choice = c.get("model")
        return c["title"], list(c["messages"])

    def send(self, chat_id, project_id, text, on_delta, files=None):
        names = ", ".join(f.name for f in files or [])
        if not chat_id:
            chat_id = "d%d" % (len(self.chats) + 1)
            self.chats = {chat_id: {"title": text[:40], "project": project_id, "messages": []},
                          **self.chats}
        reply = ("You said: \"%s\".\n\nThis is the **demo** backend, so no real model "
                 "is answering (you picked %s%s). Run the bridge with `--backend claudeai` "
                 "to talk to your account.\n\n- Streaming works\n- Word wrap works\n%s"
                 % (text, dict(self.models()).get(self.model, self.model),
                    ", effort " + self.effort if self.effort else "",
                    "- Got %s\n" % names if names else ""))
        for i in range(0, len(reply), 7):
            on_delta(reply[i:i + 7])
            time.sleep(0.03)
        c = self.chats[chat_id]
        c["messages"] += [("U", text), ("A", reply)]
        c["model"] = (self.model, self.effort)
        c["updated"] = time.time()
        return chat_id, c["title"]

    def account_report(self):
        from datetime import datetime, timedelta, timezone
        now = datetime.now(timezone.utc)
        return "\n".join([
            "## Plan", "Max (5x usage) -- demo data", "", "## Usage",
            *usage_lines("Current session (5 hours)", 37, (now + timedelta(hours=2, minutes=14)).isoformat()),
            "",
            *usage_lines("This week, all models", 62, (now + timedelta(days=3, hours=5)).isoformat()),
            "", "## Account", "Name: Demo User", "Email: demo@example.com",
        ])

    def list_code_sessions(self):
        # the first works, the second waits for you, as claude.ai's dots show
        states = {"session_d1": ("W", False), "session_d2": ("A", False)}
        return [(k, v["title"], False, None, states.get(k, ("", False))[1], states.get(k, ("", False))[0])
                for k, v in self.code.items()]

    def get_code_session(self, session_id):
        s = self.code[session_id]
        self.chat_choice = (s["model"], "") if s.get("model") else None
        return s["title"], list(s["messages"])

    def set_code_model(self, session_id, model, effort):
        self.code[session_id]["model"] = model

    def send_code(self, session_id, text, on_delta, files=None):
        reply = GREY + "Ran echo working\n\nDone. (This is the demo backend: no session ran.)"
        on_delta(reply)
        self.code[session_id]["messages"] += [("U", text), ("A", reply)]
        return self.code[session_id]["title"]

    def rename_code(self, session_id, title):
        self.code[session_id]["title"] = title

    def archive_code(self, session_id):
        del self.code[session_id]

    def list_artifacts(self, progress=None):
        return [("a1", "falcon_mixer.s")]

    def artifact_file(self, artifact_id):
        return "FALCON_M.S", "; mix two channels\n    move.l  (a0)+,d0\n    add.l   (a1)+,d0\n    move.l  d0,(a2)+\n"

    def get_artifact(self, artifact_id):
        return "falcon_mixer.s", "```asm\n; mix two channels\n    move.l  (a0)+,d0\n    add.l   (a1)+,d0\n    move.l  d0,(a2)+\n```"
