#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""dashgate - the Gateway's dashboard, for a browser on the home network
(decided 10 Nov 2026).

One page, read-only, at http://GATEWAY:8888/, sent filled in (it reads the
same with a browser's scripts off: decided 10 Nov 2026): each service running or not
and since when, its ports, the connections today and this run, the Ataris
that came and where they went, the settings (never a password or a key)
and the computer's memory, disk, load and temperature. It refreshes
itself every few seconds. The same as JSON:

    GET /              the page (with /dash.css and /dash.js)
    GET /status.json   what the page shows

Where the numbers come from:
  - the gateways tell it, through aeragate (client_ok and lookup), one
    datagram each on its socket, /run/aera-dash/events.sock: "c CLIENT ok"
    or "c CLIENT no" when an Atari connects, "t CLIENT HOST" when it goes
    somewhere. It knows which gateway sent each by the sender's user, which
    the kernel gives it (SO_PASSCRED): any other user's are dropped;
  - ClaudeST's bridge, which doesn't use aeragate: its connections, as the
    kernel lists them (/proc/net/tcp);
  - systemd (on a Raspberry Pi, and in the Docker image, which is the same
    Gateway: decided 6 Dec 2026): each service's state and its settings,
    from its command line.
The counts start again when dashgate starts (decided 10 Nov 2026).

Who may see it: the home network, or with --allow only those addresses
(the rule the gateways share, aeragate.client_ok). Standard Python 3 only.
"""

import argparse
import collections
import html
import http.server
import ipaddress
import json
import os
import pwd
import re
import secrets
import shlex
import socket
import socketserver
import ssl
import struct
import subprocess
import sys
import threading
import time
from urllib.parse import parse_qs, urlsplit

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import aeragate  # noqa: E402
import dashadmin  # noqa: E402

aeragate.DASH_SOCKET = ""           # (its own visitors aren't the Ataris')

VERSION = "1.3"
HERE = os.path.dirname(os.path.realpath(__file__))

# key, its user (and unit), its script, the apps, what it speaks, its ports
SERVICES = [
    ("mail", "emailgate", "emailgate.py", "EMail", "IMAP · SMTP · POP3 to TLS", [143, 587, 110]),
    ("dav", "ecalgate", "ecalgate.py", "ECal · EContact", "CalDAV · CardDAV · calendar feeds", [8180]),
    ("ftp", "eftpgate", "eftpgate.py", "EFTP", "FTP to FTPS · SFTP", [2121]),
    ("web", "webgate", "webgate.py", "EWeb", "HTTP to HTTPS · pictures · scripts", [8280]),
    ("pdf", "pdfgate", "pdfgate.py", "EConvert · EPDF", "PDFs converted", [8380]),
    ("translate", "translategate", "translategate.py", "EMail · EWeb · EPDF", "translation on this computer",
     [8480]),
    ("radio", "radiogate", "radiogate.py", "EPlay", "web radio as MP3", [8580]),
    ("update", "updategate", "updategate.py", "EUpdate", "HTTP to GitHub's HTTPS", [8680]),
    ("video", "videogate", "videogate.py", "EVideo", "videos in the Atari's own frames", [8780]),
    ("backup", "backupgate", "backupgate.py", "EBackup", "backups kept as versions", [8980]),
    ("net", "netgate", "netgate.py", "NETTEST", "the network measured, TCP and UDP", [8799]),
    ("claude", "claude-st", "claude_bridge.py", "ClaudeST", "STinG to claude.ai", [2323]),
]
BY_KEY = {s[0]: s for s in SERVICES}
FLAGS = {"-v", "--verbose", "--allow-local", "--browser", "--no-allow-local", "--no-verbose", "--no-browser"}
RATES_KEPT = 500                    # transfers kept per service
RATE_WINDOW = 24 * 3600             # the dashboard's speeds: the last day's transfers
RATE_SMALLEST = 64 * 1024           # a transfer this big or bigger says what the speed can be
HOST_RE = re.compile(r"^[A-Za-z0-9._:\[\]-]{1,253}$")


class Config:
    port = 8888
    bind = "0.0.0.0"
    allow = []
    socket = "/run/aera-dash/events.sock"
    docker = False                      # in the Docker image (under its systemd, as on a Pi)
    container_file = "/run/systemd/container"
    units = "/etc/systemd/system"
    smb_conf = "/etc/samba/smb.conf"
    net_runs = "/var/lib/netgate/runs.jsonl"     # netgate's NETTEST runs (16 Dec 2026)
    models = "/opt/translategate/models"
    opt = HERE
    proc = "/proc"
    users = {s[1]: s[0] for s in SERVICES if s[0] != "claude"}   # who may tell it what
    verbose = False
    # the admin pages (decided 28 Nov 2026): HTTPS on their own port, behind
    # a password; off without --admin-port
    admin_port = 0
    admin_cert = "/var/lib/dashgate/admin.crt"
    admin_key = "/var/lib/dashgate/admin.key"
    admin_password = dashadmin.PASSWORD
    admin_request = dashadmin.REQUEST
    admin_result = dashadmin.RESULT
    idle = 15 * 60                      # a session ends after this long unused
    tries, lock_s = 5, 15 * 60          # bad passwords from one address before it waits, and how long
    all_tries = 20                      # from every address together


def say(*words):
    aeragate.say("dashgate:", *words)


def slurp(path):
    with open(path) as f:
        return f.read()


# ---------------------------------------------------------------- the counts

class Stats:
    """what the gateways told, since dashgate started"""

    def __init__(self, now=time.time):
        self.now = now
        self.lock = threading.Lock()
        self.events = collections.deque(maxlen=200)
        self.total = collections.Counter()
        self.days = collections.defaultdict(collections.Counter)     # key -> {date: n}
        self.hours = collections.defaultdict(collections.Counter)    # key -> {hour: n}
        self.last = {}
        self.clients = {}
        self.rates = collections.defaultdict(lambda: collections.deque(maxlen=RATES_KEPT))   # key -> transfers
        self.versions = {}                  # key -> (script, version, when) a gateway's process told (19 Dec 2026)
        self.born = now()

    def rate(self, key, client, way, nbytes, ms):
        """a transfer a gateway made (decided 16 Dec 2026): its figures only"""
        with self.lock:
            self.rates[key].append({"t": self.now(), "client": client, "way": way, "bytes": nbytes, "ms": ms})

    def rate_of(self, key, since=None):
        """the transfers of the last RATE_WINDOW seconds, summed each way:
        {"in"/"out": {"n", "bytes", "ms", "kbs", "best"}}, or {}"""
        since = self.now() - RATE_WINDOW if since is None else since
        out = {}
        with self.lock:
            rs = [r for r in self.rates.get(key, ()) if r["t"] >= since]
        for r in rs:
            w = out.setdefault(r["way"], {"n": 0, "bytes": 0, "ms": 0, "best": 0})
            w["n"] += 1
            w["bytes"] += r["bytes"]
            w["ms"] += r["ms"]
            if r["bytes"] >= RATE_SMALLEST:      # (a few bytes in a millisecond says nothing of the speed)
                w["best"] = max(w["best"], int(r["bytes"] / 1.024 / r["ms"]))
        for w in out.values():
            w["kbs"] = int(w["bytes"] / 1.024 / w["ms"]) if w["ms"] else 0
        return out

    def seen(self, key, client, ok):
        t = self.now()
        e = {"t": t, "client": client, "service": key, "to": "", "ok": ok}
        with self.lock:
            self.events.append(e)
            self.total[key] += 1
            self.days[key][time.strftime("%Y-%m-%d", time.localtime(t))] += 1
            self.hours[key][int(t // 3600)] += 1
            self.last[key] = e
            c = self.clients.setdefault(client, {"count": 0, "refused": 0, "services": set(), "last": 0})
            c["count"] += 1
            c["refused"] += 0 if ok else 1
            if ok:
                c["services"].add(key)
            c["last"] = t

    def went(self, key, client, host):
        """the latest connection of that client to that gateway went to host"""
        t = self.now()
        with self.lock:
            for e in reversed(self.events):
                if t - e["t"] > 120:
                    break
                if e["service"] == key and (client == "-" or e["client"] == client):
                    if not e["to"]:
                        e["to"] = host
                    elif e["to"] != host:
                        e2 = dict(e, to=host, t=t)
                        self.events.append(e2)
                        self.last[key] = e2
                    return

    def take(self, key, uid_name, line):
        """one datagram from a gateway"""
        parts = line.split(" ")
        if parts[0] == "v" and len(parts) == 3:
            # (a gateway's own process saying which program and version it runs: "v SCRIPT VERSION")
            if re.fullmatch(r"[A-Za-z0-9_-]{1,40}\.py", parts[1]) and re.fullmatch(r"[0-9][0-9A-Za-z.+-]{0,15}", parts[2]):
                with self.lock:
                    self.versions[(key, parts[1])] = (parts[2], self.now())
            return
        if parts[0] == "r" and len(parts) == 5:
            # (a transfer: "r CLIENT in|out BYTES MS", 16 Dec 2026)
            try:
                client = str(ipaddress.ip_address(parts[1]))
                nbytes, ms = int(parts[3]), int(parts[4])
            except ValueError:
                return
            if parts[2] in ("in", "out") and 0 < nbytes < 1 << 40 and 0 < ms < 1 << 31:
                self.rate(key, client, parts[2], nbytes, ms)
            return
        if len(parts) != 3 or parts[0] not in ("c", "t"):
            return
        client = parts[1]
        if client != "-":
            try:
                client = str(ipaddress.ip_address(client))
            except ValueError:
                return
        if parts[0] == "c" and parts[2] in ("ok", "no"):
            self.seen(key, client, parts[2] == "ok")
        elif parts[0] == "t" and HOST_RE.match(parts[2]):
            self.went(key, client, parts[2].lower())

    def today(self, key):
        return self.days[key][time.strftime("%Y-%m-%d", time.localtime(self.now()))]

    def trend(self, key, n=8):
        h = int(self.now() // 3600)
        return [self.hours[key][h - i] for i in range(n - 1, -1, -1)]


def listen(stats, path):
    """the gateways' datagrams, each from its user"""
    try:
        os.unlink(path)
    except OSError:
        pass
    s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_PASSCRED, 1)
    s.bind(path)
    os.chmod(path, 0o666)           # (anyone may send; only the gateways' users count)
    names = {}

    def run():
        size = socket.CMSG_SPACE(struct.calcsize("3i"))
        while True:
            try:
                data, anc, _, _ = s.recvmsg(1024, size)
            except OSError:
                continue
            uid = None
            for level, kind, raw in anc:
                if level == socket.SOL_SOCKET and kind == socket.SCM_CREDENTIALS:
                    uid = struct.unpack("3i", raw[:12])[1]
            if uid is None:
                continue
            if uid not in names:
                try:
                    names[uid] = pwd.getpwuid(uid).pw_name
                except KeyError:
                    names[uid] = None
            key = Config.users.get(names[uid])
            if key:
                stats.take(key, names[uid], data.decode("utf-8", "replace").strip())
    threading.Thread(target=run, daemon=True).start()
    return s


# ---------------------------------------------------------------- the kernel's lists

def tcp_peers(proc=None):
    """{local port: [the peers' addresses]}, the established connections"""
    proc = proc or Config.proc
    out = collections.defaultdict(list)
    for name, v6 in (("tcp", False), ("tcp6", True)):
        try:
            lines = slurp(os.path.join(proc, "net", name)).splitlines()[1:]
        except OSError:
            continue
        for line in lines:
            f = line.split()
            if len(f) < 4 or f[3] != "01":
                continue
            try:
                lport = int(f[1].split(":")[1], 16)
                raw = bytes.fromhex(f[2].split(":")[0])
                if v6:
                    raw = b"".join(raw[i:i + 4][::-1] for i in range(0, 16, 4))
                    ip = ipaddress.ip_address(raw)
                    ip = ip.ipv4_mapped or ip
                else:
                    ip = ipaddress.ip_address(raw[::-1])
            except (ValueError, IndexError):
                continue
            out[lport].append((str(ip), f[2]))
    return out


# what the services move now (decided 16 Dec 2026): from the Pi's own counts,
# nothing asked of the Ataris or the network. Each TCP connection to a
# service's port, as the kernel counts its bytes (ss); for a service whose
# stream to the Atari is UDP, systemd's count of what its unit sent
# (IPAccounting=yes, the installer's). Sampled every FLOW_EVERY seconds
# while someone looks at the dashboard
FLOW_EVERY = 2.0
FLOW_IDLE = 60.0                    # no page asked for this long: no sampling
FLOW_UNIT = {"video": ("down",), "net": ("down", "up")}     # ways systemd's own count gives
SS_BYTES = re.compile(r"\bbytes_(acked|received):(\d+)")


def ss_sockets(run=subprocess.run):
    """[(local port, peer address, bytes sent and acked, bytes received)] of the established TCP connections"""
    try:
        r = run(["ss", "-tinH", "state", "established"], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return []
    out, cur = [], None
    for line in r.stdout.splitlines():
        if line[:1] not in (" ", "\t"):
            f = line.split()
            cur = None
            if len(f) >= 4:
                try:
                    port = int(f[2].rsplit(":", 1)[1])
                    peer = f[3].rsplit(":", 1)[0].strip("[]")
                    peer = peer[7:] if peer.startswith("::ffff:") else peer
                    cur = [port, peer, 0, 0]
                    out.append(cur)
                except (ValueError, IndexError):
                    cur = None
        elif cur is not None:
            for k, v in SS_BYTES.findall(line):
                cur[2 if k == "acked" else 3] = int(v)
    return [tuple(x) for x in out]


def unit_bytes(units, run=subprocess.run):
    """{unit: (bytes sent, bytes received)} as systemd's IP accounting counts them"""
    if not units:
        return {}
    try:
        r = run(["systemctl", "show", "-p", "IPEgressBytes", "-p", "IPIngressBytes"] + [u + ".service" for u in units],
                capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.SubprocessError):
        return {}
    out = {}
    for unit, block in zip(units, r.stdout.strip().split("\n\n")):
        v = dict(ln.split("=", 1) for ln in block.splitlines() if "=" in ln)
        try:
            e, i = int(v.get("IPEgressBytes", "")), int(v.get("IPIngressBytes", ""))
        except ValueError:
            continue
        if e < 1 << 62 and i < 1 << 62:         # (systemd's "not set" is the largest number)
            out[unit] = (e, i)
    return out


class Flow:
    """KB/s each way now, per service: {key: {"down": to the Atari, "up": from it}}"""

    def __init__(self, now=time.monotonic, ss=ss_sockets, units=unit_bytes):
        self.now, self.ss, self.units = now, ss, units
        self.lock = threading.Lock()
        self.rates = {}
        self.asked = None
        self.prev = None            # (time, {socket: (sent, received)}, {unit: (sent, received)})

    def touch(self):
        self.asked = self.now()

    def wanted(self):
        return self.asked is not None and self.now() - self.asked < FLOW_IDLE

    def sample(self, found):
        """found: the services installed, {key: {"args": ...}}"""
        t = self.now()
        by_port = {}
        for key, s in found.items():
            for p in ports(key, s.get("args")):
                by_port[p] = key
        socks = {(p, peer): (a, b) for p, peer, a, b in self.ss()
                 if p in by_port and not _loopback(peer)}
        units = {k: BY_KEY[k][1] for k in FLOW_UNIT if k in found}
        ub = self.units(list(units.values()))
        prev, self.prev = self.prev, (t, socks, ub)
        if prev is None or t <= prev[0]:
            return
        dt = t - prev[0]
        moved = collections.defaultdict(lambda: {"down": 0, "up": 0})
        for (p, peer), (a, b) in socks.items():
            pa, pb = prev[1].get((p, peer), (0, 0))
            moved[by_port[p]]["down"] += max(0, a - pa)
            moved[by_port[p]]["up"] += max(0, b - pb)
        for key, unit in units.items():
            if unit in ub and unit in prev[2]:
                (e, i), (pe, pi) = ub[unit], prev[2][unit]
                for way, n in (("down", e - pe), ("up", i - pi)):
                    if way in FLOW_UNIT[key]:
                        moved[key][way] = max(0, n)
        with self.lock:
            self.rates = {k: {w: n / 1024 / dt for w, n in m.items()} for k, m in moved.items()}

    def idle(self):
        self.prev = None
        with self.lock:
            self.rates = {}

    def of(self, key):
        with self.lock:
            return dict(self.rates.get(key) or {})


def _loopback(addr):
    try:
        return ipaddress.ip_address(addr).is_loopback
    except ValueError:
        return False


FLOW = Flow()


class Claude:
    """ClaudeST's connections, counted as the kernel lists them"""

    def __init__(self, stats):
        self.stats, self.known = stats, set()

    def poll(self, port=2323, peers=None):
        peers = tcp_peers() if peers is None else peers
        now = set(peers.get(port, []))
        for ip, key in now - self.known:
            self.stats.seen("claude", ip, True)
        self.known = now


# ---------------------------------------------------------------- the services

def argv_after(words, script):
    for i, w in enumerate(words):
        if os.path.basename(w) == script:
            return words[i + 1:]
    return None


def unit_script(text, script):
    """the path of the program a unit starts (its ExecStart's word named script), or ''"""
    for line in (text or "").splitlines():
        if line.startswith("ExecStart="):
            try:
                words = shlex.split(line[len("ExecStart="):].lstrip("-@:+!"))
            except ValueError:
                return ""
            return next((w for w in words if os.path.basename(w) == script), "")
    return ""


def unit_args(text, script):
    for line in (text or "").splitlines():
        if line.startswith("ExecStart="):
            try:
                words = shlex.split(line[len("ExecStart="):].lstrip("-@:+!"))
            except ValueError:
                return []
            return [w.replace("%%", "%").replace("$$", "$") for w in argv_after(words, script) or []]
    return []


def opts(args):
    """(options: {name: [values]}, positionals) of a command line"""
    o, pos, i = collections.defaultdict(list), [], 0
    while i < len(args):
        a = args[i]
        if a.startswith("-") and "=" in a:
            k, v = a.split("=", 1)
            o[k].append(v)
        elif a in FLAGS:
            o[a].append("")
        elif a.startswith("-"):
            o[a].append(args[i + 1] if i + 1 < len(args) else "")
            i += 1
        else:
            pos.append(a)
        i += 1
    return o, pos


def boot_time(proc=None):
    try:
        return time.time() - float(slurp(os.path.join(proc or Config.proc, "uptime")).split()[0])
    except (OSError, ValueError, IndexError):
        return None


def from_systemd(run=subprocess.run):
    """{key: {state, since, args}} of the services installed here"""
    out, units = {}, []
    for key, user, script, *_ in SERVICES:
        path = os.path.join(Config.units, user + ".service")
        try:
            text = slurp(path)
        except OSError:
            continue
        out[key] = {"state": "stopped", "since": None, "args": unit_args(text, script),
                    "script": unit_script(text, script)}
        units.append((key, user))
    if units:
        try:
            r = run(["systemctl", "show", "-p", "ActiveState", "-p", "ActiveEnterTimestampMonotonic"] +
                    [u + ".service" for _, u in units], capture_output=True, text=True, timeout=10)
            blocks = r.stdout.strip().split("\n\n")
        except (OSError, subprocess.SubprocessError):
            blocks = []
        boot = boot_time()
        for (key, _), block in zip(units, blocks):
            v = dict(ln.split("=", 1) for ln in block.splitlines() if "=" in ln)
            state = v.get("ActiveState", "")
            out[key]["state"] = {"active": "running", "activating": "starting", "reloading": "running",
                                 "deactivating": "stopping"}.get(state, "stopped")
            mono = v.get("ActiveEnterTimestampMonotonic", "0")
            if out[key]["state"] == "running" and mono.isdigit() and int(mono) and boot:
                out[key]["since"] = boot + int(mono) / 1e6
    return out


def languages():
    try:
        names = sorted(os.listdir(Config.models))
    except OSError:
        return []
    out = []
    for n in names:
        m = re.search(r"([a-z]{2,3})_([a-z]{2,3})", n)
        if m and os.path.isdir(os.path.join(Config.models, n)):
            out.append("%s → %s" % m.groups())
    return out


def auto_update():
    """the Gateway's automatic update: every N hours, or None (off)"""
    try:
        with open(os.path.join(Config.units, "aera-gateway-autoupdate.timer")) as f:
            m = re.search(r"^OnUnitActiveSec=(\d+)h$", f.read(), re.M)
    except OSError:
        return None
    return int(m.group(1)) if m else None


def timemachine():
    """Time Machine's share: (folder, GB or None), or None (off)"""
    try:
        with open(Config.smb_conf) as f:
            conf = f.read()
    except OSError:
        return None
    m = re.search(r"^\[TimeMachine\]\n   comment = AERA Time Machine\n   path = ([^\n]+)$", conf, re.M)
    if not m:
        return None
    g = re.search(r"^   fruit:time machine max size = (\d+)G$", conf[m.end():], re.M)
    return m.group(1), int(g.group(1)) if g else None


def settings(found):
    allow, local, mail, browser, backend = [], False, [], None, None
    for key, s in found.items():
        o, pos = opts(s.get("args") or [])
        for a in o.get("--allow", []):
            for x in a.split(","):
                if x and x not in allow:
                    allow.append(x)
        local = local or "--allow-local" in o
        if key == "mail":
            mail = pos
        if key == "web":
            browser = "--browser" in o
        if key == "claude" and o.get("--backend"):
            backend = o["--backend"][-1]
    return {"allow": allow, "allow_local": local, "mail": mail, "browser": browser,
            "languages": languages() if "translate" in found else [], "claude": backend,
            "auto_update": None if Config.docker else auto_update(),
            "timemachine": timemachine() if "ftp" in found else None}


def ports(key, args):
    o, _ = opts(args or [])
    if key == "mail" and o.get("--ports"):
        try:
            return [int(p) for p in o["--ports"][-1].split(",") if p]
        except ValueError:
            pass
    if o.get("--port"):
        try:
            return [int(o["--port"][-1])]
        except ValueError:
            pass
    return list(BY_KEY[key][5])


# ---------------------------------------------------------------- the computer

def computer():
    p = Config.proc
    out = {}
    try:
        m = dict(re.findall(r"^(\w+):\s+(\d+)", slurp(os.path.join(p, "meminfo")), re.M))
        out["mem_total"] = int(m["MemTotal"]) * 1024
        out["mem_used"] = out["mem_total"] - int(m.get("MemAvailable", m.get("MemFree", 0))) * 1024
    except (OSError, KeyError, ValueError):
        pass
    try:
        st = os.statvfs("/data" if Config.docker and os.path.isdir("/data") else "/")
        out["disk_total"] = st.f_blocks * st.f_frsize
        out["disk_used"] = (st.f_blocks - st.f_bfree) * st.f_frsize
    except OSError:
        pass
    try:
        out["load"] = round(float(slurp(os.path.join(p, "loadavg")).split()[0]) * 100 /
                            (os.cpu_count() or 1))
    except (OSError, ValueError, IndexError):
        pass
    try:
        out["temp"] = round(int(slurp("/sys/class/thermal/thermal_zone0/temp")) / 1000)
    except (OSError, ValueError):
        pass
    boot = boot_time()
    if boot:
        out["up_since"] = boot
    return out


def model():
    try:
        return slurp("/proc/device-tree/model").strip("\0\n ")
    except OSError:
        return ""


def own_address(host_header=""):
    """the address the browser used, when it is one; else this computer's"""
    h = (host_header or "").rsplit(":", 1)[0].strip("[]") if host_header.count(":") <= 1 else \
        host_header.rsplit("]", 1)[0].strip("[")
    try:
        ip = ipaddress.ip_address(h)
        if not ip.is_loopback:
            return str(ip)
    except ValueError:
        pass
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.0.2.1", 9))            # (no packet is sent)
        return s.getsockname()[0]
    except OSError:
        return h or ""
    finally:
        s.close()


def gateway_version():
    for path in (os.path.join(Config.opt, "VERSION"), os.path.join(HERE, "VERSION")):
        try:
            return slurp(path).strip()
        except OSError:
            pass
    try:
        m = re.search(r'^VERSION = "([0-9.]+)"', slurp(os.path.join(HERE, "aera-gateway")), re.M)
        return m.group(1) if m else ""
    except OSError:
        return ""


# ---------------------------------------------------------------- versions (19 Dec 2026)

VERSION_LINE = re.compile(r'^VERSION = "([0-9][0-9A-Za-z.+-]{0,15})"', re.M)
SILENT_AFTER = 150          # seconds a running gateway may go without telling its version


def file_version(path):
    """the VERSION a program's file says, or None"""
    try:
        m = VERSION_LINE.search(slurp(path))
    except OSError:
        return None
    return m.group(1) if m else None


def version_of(stats, key, script_name, found, now):
    """what the dashboard says of a service's version: {"version", "state": ok | differs | silent, "why"} or
    None. The version is the one the running process told (aeragate.announce_version); it differs from the
    one the Gateway installed, or the unit runs a copy of its own, or the process never says (a gateway
    started before this report existed: not restarted since the update)"""
    s = found.get(key) or {}
    if not s or key == "claude":
        return None
    path = s.get("script") or ""
    own = bool(path) and os.path.dirname(path) != Config.opt
    installed = file_version(path if own else os.path.join(Config.opt, script_name))
    with stats.lock:
        told = (stats.versions.get((key, script_name)) or (None,))[0]
    running = s.get("state") == "running"
    out = {"version": told or installed, "told": told, "installed": installed, "state": "ok", "why": ""}
    if own:
        out.update(state="differs", why="runs a program of its own (outside the Gateway's folder): sudo aera-gateway update")
    elif running and told and installed and told != installed:
        out.update(state="differs", why="runs v%s, v%s is installed: restart it (sudo systemctl restart %s)" % (
            told, installed, BY_KEY[key][1]))
    elif running and not told and installed and now - max(stats.born, s.get("since") or 0) > SILENT_AFTER:
        out.update(state="silent", why="not restarted since its update: it doesn't say its version yet")
    return out


# ---------------------------------------------------------------- the status

def status(stats, host_header="", found=None, started=None, peers=None):
    FLOW.touch()
    if found is None:
        found = from_systemd()
    peers = tcp_peers() if peers is None else peers
    services, live_ips = [], set()
    for key, user, script, apps, speaks, _ in SERVICES:
        s = found.get(key)
        if s is None:
            services.append({"key": key, "name": user, "apps": apps, "speaks": speaks, "state": "not installed",
                             "ports": ports(key, []), "today": 0, "total": 0, "trend": [0] * 8, "live": 0,
                             "last": None, "since": None})
            continue
        ps = ports(key, s.get("args"))
        live = [ip for p in ps for ip, _ in peers.get(p, [])]
        live_ips.update(live)
        with stats.lock:
            last = dict(stats.last[key]) if key in stats.last else None
            services.append({"key": key, "name": user, "apps": apps, "speaks": speaks, "state": s.get("state"),
                             "since": s.get("since"), "ports": ps, "today": stats.today(key),
                             "total": stats.total[key], "trend": stats.trend(key), "live": len(live),
                             "last": last})
        services[-1]["rate"] = stats.rate_of(key)
        services[-1]["flow"] = FLOW.of(key)
        services[-1]["version"] = version_of(stats, key, script, found, time.time())
    with stats.lock:
        ataris = sorted(({"ip": ip, "count": c["count"], "refused": c["refused"],
                          "services": sorted(c["services"]), "last": c["last"], "live": ip in live_ips}
                         for ip, c in stats.clients.items() if ip != "-"),
                        key=lambda a: -a["last"])[:20]
        events = list(stats.events)[-50:][::-1]
    if not started:
        since = [s["since"] for s in services if s.get("since") and s["state"] == "running"]
        started = min(since) if since else None
    return {
        "gateway": {"version": gateway_version(), "dashgate": VERSION, "address": own_address(host_header),
                    "where": "container" if Config.docker else "systemd", "model": model(),
                    "since": started, "now": time.time(), "port": Config.port,
                    "admin_port": Config.admin_port or None},
        "services": services,
        "ataris": ataris,
        "events": events,
        "settings": settings(found),
        "computer": computer(),
        "network": network(stats),
    }


# ---------------------------------------------------------------- the web page
#
# The page comes filled in (decided 10 Nov 2026: EWeb shows it with its
# scripts off): dash.js only fetches it again every few seconds and puts
# the new parts in place, and picks out one service's activity. Without
# scripts it refreshes itself every 30 s (<noscript>).

# the SVGs' colours as attributes too, for a browser whose SVG doesn't take
# them from the page's CSS (EWeb): the light look's, which such a browser
# shows; the CSS gives the dark look's where it applies
ACCENT = "#127a6f"
SOFT = "#eef1f4"
STATE = {"running": ("ok", "Running"), "starting": ("warn", "Starting"), "stopping": ("warn", "Stopping"),
         "stopped": ("bad", "Stopped"), "not installed": ("off", "Not installed")}


def esc(x):
    return html.escape("" if x is None else str(x), quote=True)


def num(x):
    return "{:,}".format(int(x or 0))


def span(secs):
    if not secs or secs < 0:
        return "–"
    d, h, m = int(secs // 86400), int(secs % 86400 // 3600), int(secs % 3600 // 60)
    if d:
        return "%d %s %d h" % (d, "day" if d == 1 else "days", h)
    if h:
        return "%d h %d min" % (h, m)
    return "%d min" % m


def when(t, now=None):
    if not t:
        return ""
    lt, ln = time.localtime(t), time.localtime(now or time.time())
    hm = time.strftime("%H:%M:%S", lt)
    if lt[:3] == ln[:3]:
        return hm
    return "%d %s %s" % (lt.tm_mday, time.strftime("%b", lt), hm)


def size(b):
    b, units, i = float(b or 0), ["B", "KB", "MB", "GB", "TB"], 0
    while b >= 1024 and i < len(units) - 1:
        b /= 1024
        i += 1
    return ("%d" % round(b) if b >= 10 or i == 0 else "%.1f" % b) + " " + units[i]


def spark(values):
    top = max(values + [1])
    pts = " ".join("%.1f,%.1f" % (i * 96 / max(1, len(values) - 1), 26 - v / top * 24) for i, v in enumerate(values))
    return ('<svg class="spark-line" width="96" height="28" viewBox="0 0 96 28" aria-hidden="true">'
            '<polyline points="%s" fill="none" stroke="%s" stroke-width="2" stroke-linejoin="round" '
            'stroke-linecap="round"></polyline></svg>' % (pts, ACCENT))


def bar(pct):
    pct = max(0, min(100, round(pct or 0)))
    return ('<svg class="bar" width="100%%" height="8" aria-hidden="true">'
            '<rect class="track" width="100%%" height="8" rx="4" fill="%s"></rect>'
            '<rect class="fill%s" width="%d%%" height="8" rx="4" fill="%s"></rect></svg>'
            % (SOFT, " hot" if pct >= 85 else "", pct, ACCENT))


def last_line(s, now):
    if s["state"] == "not installed":
        return "Not installed on this Gateway"
    live = " · %d connected now" % s["live"] if s["live"] else ""
    if not s["last"]:
        return ("%d connected now" % s["live"]) if s["live"] else "Nothing yet this run"
    e = s["last"]
    return "%s%s%s, %s%s" % ("Last: " if e["ok"] else "Refused: ", e["client"],
                              " → " + e["to"] if e["to"] else "", when(e["t"], now), live)


def part_overall(d):
    inst = [s for s in d["services"] if s["state"] != "not installed"]
    run = sum(1 for s in inst if s["state"] == "running")
    cls = "off" if not inst else "ok" if run == len(inst) else "warn" if run else "bad"
    text = "%d of %d services running" % (run, len(inst)) if inst else "No service installed"
    return '<span id="overall" class="pill %s">%s</span>' % (cls, esc(text))


def part_tiles(d):
    g = d["gateway"]
    bad = differing(d)
    total = sum(s["total"] for s in d["services"])
    today = sum(s["today"] for s in d["services"])
    tiles = [("Running for", span(g["now"] - g["since"]) if g["since"] else "–", "",
              "since " + when(g["since"], g["now"]) if g["since"] else ""),
             ("Connections this run", num(total), "", "%s today" % num(today)),
             ("Gateway address", g["address"] or "–", " mono",
              "in a Docker container" if g["where"] == "container" else g["model"]),
             ("Version", g["version"] or "–", "",
              ("%d service%s differ: %s" % (len(bad), "" if len(bad) == 1 else "s", ", ".join(bad)) if bad else
               "the Docker image" if g["where"] == "container" else "all services on this release"))]
    return ('<section id="tiles" class="tiles" aria-label="This Gateway">' + "".join(
        '<div class="card tile"><div class="label">%s</div><div class="big%s">%s</div>'
        '<div class="small muted">%s</div></div>' % (esc(a), b2, esc(b), esc(c)) for a, b, b2, c in tiles) +
        '</section>')


def kbs_now(v):
    return "%.1f" % v if v < 10 else num(v)


def flow(s):
    """what the service moves now, KB/s: down to the Atari, up from it;
    nothing on a quiet card (decided 16 Dec 2026)"""
    f, parts = s.get("flow") or {}, []
    for way, arrow, label in (("down", "\u2193", "to the Atari"), ("up", "\u2191", "from the Atari")):
        v = f.get(way) or 0
        if v >= 0.1:
            parts.append('<span class="fl fl-%s" title="%s KB/s %s"><span aria-hidden="true">%s</span> %s</span>'
                         % (way, kbs_now(v), label, arrow, kbs_now(v)))
    return '<span class="flow mono">%s</span>' % " ".join(parts) if parts else ""


def vtag(v):
    """a service's version beside its name: red, with the reason on hover, when it differs"""
    if not v or not v.get("version"):
        return ""
    bad = v["state"] != "ok"
    return '<span class="ver%s" title="%s">v %s</span>' % (" bad" if bad else "", esc(v["why"] or "the version it runs"),
                                                          esc(v["version"]))


def differing(d):
    """the services whose version is wrong, by key"""
    return [s["key"] for s in d["services"] if (s.get("version") or {}).get("state") in ("differs", "silent")]


def part_services(d):
    now, out = d["gateway"]["now"], []
    for s in d["services"]:
        cls, word = STATE.get(s["state"], ("off", s["state"]))
        title = ' title="since %s"' % esc(when(s["since"], now)) if s.get("since") and s["state"] == "running" else ""
        out.append(
            '<button type="button" class="svc%s" data-key="%s" aria-pressed="false">'
            '<span class="row"><span><span class="name">%s</span>%s<span class="small muted">%s</span></span>'
            '<span class="chip %s"%s>%s</span></span>'
            '<span class="tags"><span class="tag mono">%s</span><span class="tag muted">%s</span></span>%s'
            '<span class="nums"><span class="num"><b>%s</b><span class="small muted">today</span></span>'
            '<span class="num"><b>%s</b><span class="small muted">this run</span></span>'
            '<span class="spark">%s</span></span>'
            '<span class="lastline">%s</span></button>' % (
                " absent" if s["state"] == "not installed" else "", esc(s["key"]), esc(s["key"]), vtag(s.get("version")),
                esc(s["apps"]),
                cls, title, esc(word), esc(" · ".join(str(p) for p in s["ports"])), esc(s["speaks"]), flow(s),
                num(s["today"]), num(s["total"]), spark(s.get("trend") or [0] * 8), esc(last_line(s, now))))
    return '<div class="grid" id="services">%s</div>' % "".join(out)


# ---------------------------------------------------------------- the network (16 Dec 2026)

NET_HISTORY = 30                    # runs in an Atari's chart
WAYS = (("tcp_in", "TCP in"), ("tcp_out", "TCP out"), ("udp_in", "UDP in"), ("udp_out", "UDP out"))
WAY_COLOURS = {"tcp_in": "#127a6f", "tcp_out": "#2f6fb0", "udp_in": "#b26a00", "udp_out": "#8a4fb5"}
# NETTEST's verdicts, its codes in its REPORT, in its own words
VERDICTS = {
    "ring_full": "The card's ring filled (frames missed or overruns, with TCP waits of 250 ms or more): take "
                 "STinG's Receive Window one step down (5840 to 4380, 4380 to 2920).",
    "dup_mismatch": "Bad CRCs with no collisions, or the card in full duplex: the card is in full duplex on a "
                    "half-duplex switch port. Run NECDUPLX HALF.",
    "slow_irq": "Interrupts were held off over 1 ms: another driver or program held them, and the card may lose "
                "frames meanwhile.",
    "mss_bad": "An MSS of 512 or 1024 stops STinG's TCP for good: set it to 1460.",
    "ok": "Nothing wrong seen.",
}


def best(run, way):
    xs = run.get(way) or []
    return max((x.get("kbs") or 0 for x in xs if isinstance(x, dict)), default=None) if xs else None


def network(stats, path=None):
    """netgate's runs, each Atari's last with its history, and the apps'
    speeds of the last day"""
    runs = []
    try:
        with open(path or Config.net_runs, encoding="utf-8") as f:
            for line in f:
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                if isinstance(r, dict) and isinstance(r.get("atari"), str) and isinstance(r.get("t"), (int, float)):
                    runs.append(r)
    except OSError:
        pass
    by = collections.OrderedDict()
    for r in sorted(runs, key=lambda r: r["t"]):
        by.setdefault(r["atari"], []).append(r)
    ataris = []
    for ip, rs in sorted(by.items(), key=lambda kv: -kv[1][-1]["t"]):
        ataris.append({"ip": ip, "last": rs[-1], "runs": len(rs),
                       "history": [dict({"t": r["t"]}, **{w: best(r, w) for w, _ in WAYS}) for r in rs[-NET_HISTORY:]]})
    apps = {}
    for key, *_ in SERVICES:
        r = stats.rate_of(key)
        if r:
            apps[key] = r
    return {"ataris": ataris, "apps": apps}


def chart(history):
    """an Atari's runs, KB/s each way, as lines: in the page itself, no
    script needed (EWeb shows it)"""
    w, h, pad = 560, 120, 6
    top = max([x[k] or 0 for x in history for k, _ in WAYS] + [1])
    n = len(history)
    lines, legend = [], []
    for k, word in WAYS:
        pts = [(i, x[k]) for i, x in enumerate(history) if x[k] is not None]
        if not pts:
            continue
        xy = " ".join("%.1f,%.1f" % (pad + (i * (w - 2 * pad) / max(1, n - 1) if n > 1 else (w - 2 * pad) / 2),
                                     h - pad - v / top * (h - 2 * pad)) for i, v in pts)
        lines.append('<polyline class="way-%s" points="%s" fill="none" stroke="%s" stroke-width="2" '
                     'stroke-linejoin="round" stroke-linecap="round"></polyline>' % (k, xy, WAY_COLOURS[k]))
        if len(pts) == 1:
            x, y = xy.split(",")
            lines.append('<circle class="way-%s" cx="%s" cy="%s" r="3" fill="%s"></circle>' % (k, x, y, WAY_COLOURS[k]))
        legend.append('<span class="key"><i class="sw way-%s" style="background:%s"></i>%s</span>'
                      % (k, WAY_COLOURS[k], esc(word)))
    if not lines:
        return ""
    return ('<figure class="chart"><svg viewBox="0 0 %d %d" width="100%%" height="%d" role="img" '
            'aria-label="KB/s of the last %d runs, up to %s KB/s"><line x1="%d" y1="%d" x2="%d" y2="%d" '
            'stroke="%s" stroke-width="1"></line>%s</svg><figcaption class="small muted">%s · the last %d runs, '
            'up to %s KB/s</figcaption></figure>' % (w, h, h, n, num(top), pad, h - pad, w - pad, h - pad, SOFT,
                                                     "".join(lines), " ".join(legend), n, num(top)))


def kbs_word(v):
    return "–" if v is None else "%s KB/s" % num(v)


def part_network(d):
    net = d.get("network") or {"ataris": [], "apps": {}}
    installed = any(s["key"] == "net" and s["state"] != "not installed" for s in d["services"])
    out = []
    if not net["ataris"]:
        out.append('<p class="empty">%s</p>' % (
            "No NETTEST run yet. Run NETTEST on the Atari with this Gateway's address: each run shows here."
            if installed else "NETTEST's runs show here once netgate is installed: sudo aera-gateway install net"))
    for a in net["ataris"]:
        r = a["last"]
        rep = r.get("report") or {}
        rows = []
        for way, word, more in (("tcp_in", "TCP, Atari to Pi", None), ("tcp_out", "TCP, Pi to Atari", "tcp_out"),
                                ("udp_in", "UDP, Atari to Pi", None), ("udp_out", "UDP, Pi to Atari", "udp_out")):
            if not r.get(way):
                continue
            note = ""
            if more == "tcp_out":
                x = max(r[way], key=lambda x: x.get("stall_ms") or 0)
                note = "longest wait %s ms, %s sent again" % (num(x.get("stall_ms")), num(sum(y.get("retrans") or 0
                                                                                           for y in r[way])))
            elif more == "udp_out" and str(rep.get("src_got", "")).isdigit():
                sent = sum(y.get("datagrams") or 0 for y in r[way])
                note = "%s of %s datagrams arrived" % (num(rep["src_got"]), num(sent))
            rows.append('<tr><th scope="row">%s</th><td class="mono">%s</td><td class="small muted">%s</td></tr>'
                        % (esc(word), esc(kbs_word(best(r, way))), esc(note)))
        if "echo_ms" in rep:
            rows.append('<tr><th scope="row">Echo</th><td class="mono">%s ms</td><td></td></tr>' % esc(rep["echo_ms"]))
        side = []
        if rep:
            side.append(" · ".join(esc(x) for x in (
                ("%s %s" % (rep.get("driver", ""), rep.get("drv_ver", ""))).strip(),
                "MSS %s" % rep["mss"] if "mss" in rep else "", "window %s" % rep["rwin"] if "rwin" in rep else "",
                "Delay %s" % rep["delay"] if "delay" in rep else "") if x))
            side.append(" · ".join("%s %s" % (word, esc(num(rep[k]) if str(rep[k]).isdigit() and k != "cpu"
                                                         else rep[k]))
                                   for k, word in (("missed", "missed"), ("overruns", "overruns"),
                                                   ("badcrc", "bad CRC"), ("colls", "collisions"),
                                                   ("ring", "ring (frames)"), ("irq_off_us", "interrupts off (µs)"),
                                                   ("duplex", "duplex"), ("cpu", "CPU"))
                                   if k in rep))
            got = [(w, rep[k]) for k, w in (("tcp_out_kbs", "TCP"), ("udp_out_kbs", "UDP")) if k in rep]
            if got or "wait_ms" in rep:
                side.append("The Atari received " + ", ".join("%s %s KB/s" % (w, esc(v)) for w, v in got) +
                            (" · its longest TCP wait %s ms" % esc(rep["wait_ms"]) if "wait_ms" in rep else ""))
        else:
            side.append("This NETTEST sends no report: the Pi's side only.")
        verdicts = [v for v in str(rep.get("verdict", "")).split(",") if v]
        out.append(
            '<article class="net-atari"><div class="row"><h3 class="mono">%s</h3><span class="small muted">last run %s'
            ' · %s run%s</span></div><div class="scroll"><table class="net"><tbody>%s</tbody></table></div>'
            '<p class="small">%s</p>%s%s</article>' % (
                esc(a["ip"]), esc(when(r["t"], d["gateway"]["now"])), num(a["runs"]), "" if a["runs"] == 1 else "s",
                "".join(rows) or '<tr><td class="muted">No test finished in this run.</td></tr>',
                "<br>".join(x for x in side if x),
                "".join('<p class="verdict">%s</p>' % esc(VERDICTS.get(v, v.replace("_", " "))) for v in verdicts),
                chart(a["history"])))
    if net["apps"]:
        names = {k: (u, apps) for k, u, _, apps, _, _ in SERVICES}
        rows = []
        for key, r in net["apps"].items():
            def way(w):
                x = r.get(w)
                return ("%s KB/s, best %s" % (num(x["kbs"]), num(x["best"])) if x["best"] else
                        "%s KB/s" % num(x["kbs"])) + " · %s" % num(x["n"]) if x else "–"
            rows.append('<tr><td class="strong">%s</td><td>%s</td><td class="mono">%s</td><td class="mono">%s</td></tr>'
                        % (esc(names.get(key, (key, ""))[0]), esc(names.get(key, ("", key))[1]),
                           esc(way("out")), esc(way("in"))))
        out.append('<h3>The apps today</h3><div class="scroll"><table><thead><tr><th scope="col">Service</th>'
                   '<th scope="col">For</th><th scope="col">To the Atari</th><th scope="col">From the Atari</th>'
                   '</tr></thead><tbody>%s</tbody></table></div><p class="small muted">Each way: the bytes a '
                   'second over the last day\'s transfers, from the Atari\'s request to the answer sent (the '
                   'site\'s own time in it), the best of those of 64 KB or more, and how many.</p>'
                   % "".join(rows))
    return '<div id="network" class="list">%s</div>' % "".join(out)


def part_events(d):
    now = d["gateway"]["now"]
    rows = ['<tr data-service="%s"><td class="mono muted">%s</td><td class="mono">%s</td><td class="strong">%s</td>'
            '<td class="mono muted">%s</td><td class="%s">%s</td></tr>' % (
                esc(e["service"]), esc(when(e["t"], now)), esc("" if e["client"] == "-" else e["client"]),
                esc(e["service"]), esc(e["to"] or "–"), "" if e["ok"] else "refused",
                "connected" if e["ok"] else "refused: not allowed") for e in d["events"]]
    rows.append('<tr class="none"%s><td colspan="5" class="muted">Nothing yet this run</td></tr>' %
                (" hidden" if rows else ""))
    return '<tbody id="events">%s</tbody>' % "".join(rows)


def part_ataris(d):
    now = d["gateway"]["now"]
    if not d["ataris"]:
        return '<div id="ataris" class="list"><div class="empty">None yet this run</div></div>'
    out = []
    for a in d["ataris"]:
        refused = a["refused"] and not a["services"]
        st = ("st-live", "Connected") if a["live"] else ("st-bad", "Refused") if refused else \
            ("st", "Seen " + when(a["last"], now))
        count = ("%s %s" % (num(a["refused"]), "try" if a["refused"] == 1 else "tries")) if refused else \
            "%s this run" % num(a["count"])
        out.append('<div class="atari"><div><div class="mono">%s</div><div class="small muted">%s</div></div>'
                   '<div class="r"><div class="%s">%s</div><div class="small muted">%s</div></div></div>' % (
                       esc(a["ip"]), esc(", ".join(a["services"]) or "nothing allowed"), st[0], esc(st[1]),
                       esc(count)))
    return '<div id="ataris" class="list">%s</div>' % "".join(out)


def part_settings(d):
    s, out = d["settings"], []
    have = {x["key"]: x["state"] != "not installed" for x in d["services"]}

    def add(k, v, mono=False):
        if v in (None, ""):
            return
        lines = isinstance(v, list)
        v = "\n".join(v) if lines else v
        out.append('<dt>%s</dt><dd class="%s%s">%s</dd>' % (esc(k), "mono" if mono else "",
                                                             " lines" if "\n" in v else "", esc(v)))
    if not any(have.values()):
        add("Services", "none installed")
    else:
        add("Who may connect", s["allow"] if s["allow"] else "the home network", bool(s["allow"]))
        add("Servers at home", "may be reached" if s["allow_local"] else "not reached")
        if have.get("mail"):
            add("Mail servers", s["mail"], True)
        if s["browser"] is not None:
            add("Browser", "on, for EWeb's snapshots" if s["browser"] else "off")
        if have.get("translate"):
            add("Translate", ", ".join(s["languages"]) or "no languages yet")
        if s["claude"]:
            add("ClaudeST", {"claudeai": "claude.ai", "api": "the Anthropic API"}.get(s["claude"], s["claude"]))
        if have.get("ftp"):
            tm = s.get("timemachine")
            add("Time Machine", ("%s, up to %d GB" % tm if tm[1] else "%s, no limit" % tm[0]) if tm else "off",
                bool(tm))
        if not d["gateway"].get("where") == "container":
            n = s.get("auto_update")
            add("Automatic update", ("every %d hours" % n if n != 1 else "every hour") if n else "off")
        add("The log", "who connected where, never contents")
    return '<dl id="settings">%s</dl>' % "".join(out)


def part_meters(d):
    c, out = d["computer"], []

    def meter(label, value, pct):
        out.append('<div><div class="meter-top"><span class="muted">%s</span><b>%s</b></div>%s</div>' % (
            esc(label), esc(value), bar(pct)))
    if c.get("mem_total"):
        meter("Memory", "%s of %s" % (size(c["mem_used"]), size(c["mem_total"])), c["mem_used"] * 100 / c["mem_total"])
    if c.get("disk_total"):
        meter("Disk", "%s of %s" % (size(c["disk_used"]), size(c["disk_total"])),
              c["disk_used"] * 100 / c["disk_total"])
    if "load" in c:
        meter("Processor", "%d%%" % c["load"] + ("  ·  %d °C" % c["temp"] if "temp" in c else ""), c["load"])
    if c.get("up_since"):
        out.append('<div class="small muted">The computer has been up for %s</div>' %
                   esc(span(d["gateway"]["now"] - c["up_since"])))
    return '<div id="meters" class="list">%s</div>' % "".join(out)


def part_admin(d):
    """Configure: the admin pages, in a window of their own; how to turn
    them on, when they aren't (decided 28 Nov 2026)"""
    g = d["gateway"]
    if not g.get("admin_port"):
        return '<a class="btn" href="/configure">Configure</a>'
    host = g["address"] if ":" not in (g["address"] or "") else "[%s]" % g["address"]
    return ('<a class="btn" href="https://%s:%d/" target="_blank" rel="noopener noreferrer">Configure</a>'
            % (esc(host), g["admin_port"]))


CONFIGURE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Configure AERA-Gateway</title>
<link rel="stylesheet" href="/dash.css">
</head>
<body class="admin">
<div class="wrap">
<section class="card"><h2>Configure</h2>
<p>The pages where each service's settings and log are seen and changed aren't turned on yet. To turn them
on, with a password of your own, run this on the Gateway:</p>
<pre class="mono">sudo aera-gateway install dash --password</pre>
<p>Then Configure opens them, at https://GATEWAY_IP:8889/. The browser asks you to trust the Gateway's own
certificate the first time.</p>
<p><a class="btn" href="/">Back to the dashboard</a></p>
</section>
</div>
</body>
</html>
"""


def page(d):
    return PAGE % {
        "accent": ACCENT, "admin": part_admin(d), "overall": part_overall(d), "updated": esc("updated " + when(d["gateway"]["now"])),
        "tiles": part_tiles(d), "services": part_services(d), "events": part_events(d),
        "ataris": part_ataris(d), "settings": part_settings(d), "meters": part_meters(d),
        "network": part_network(d)}


PAGE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>AERA-Gateway</title>
<noscript><meta http-equiv="refresh" content="30"></noscript>
<link rel="stylesheet" href="/dash.css">
<script src="/dash.js" defer></script>
</head>
<body>
<div class="wrap">
<header class="top">
  <div class="brand">
    <svg width="40" height="40" viewBox="0 0 40 40" aria-hidden="true"><rect x="1" y="1" width="38" height="38" rx="10"
      class="logo" fill="none" stroke="%(accent)s" stroke-width="2"></rect><path d="M11 28 L20 11 L29 28 M14.5 22 H25.5"
      class="logo-a" fill="none" stroke="%(accent)s" stroke-width="2.4" stroke-linecap="round"
      stroke-linejoin="round"></path></svg>
    <div><h1>AERA-Gateway</h1><div class="sub">The Atari's way to the modern internet</div></div>
  </div>
  <div class="tools">
    %(overall)s
    <span id="updated" class="mono small muted">%(updated)s</span>
    %(admin)s
    <button type="button" id="theme" class="btn js-only" aria-label="Switch between light and dark">
      <svg width="16" height="16" viewBox="0 0 24 24" aria-hidden="true" fill="none" stroke="currentColor"
        stroke-width="2" stroke-linecap="round"><circle cx="12" cy="12" r="4"></circle><path
        d="M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"></path></svg>
      <span id="theme-word">Light</span>
    </button>
  </div>
</header>
<p id="lost" class="lost" hidden>The Gateway doesn't answer: showing what it said last.</p>
%(tiles)s
<div class="cols">
<main class="main">
  <section aria-labelledby="svc-h">
    <div class="head"><h2 id="svc-h">Services</h2><span class="small muted js-only">Select one to see only its
      activity</span></div>
    %(services)s
  </section>
  <section class="card pad" aria-labelledby="net-h"><h2 id="net-h">Network</h2>%(network)s</section>
  <section class="card table-card" aria-labelledby="act-h">
    <div class="table-head">
      <h2 id="act-h">Recent activity <span class="muted normal" id="filter-word">&middot; every service</span></h2>
      <button type="button" class="btn small-btn" id="clear" hidden>Show every service</button>
    </div>
    <div class="scroll"><table>
      <thead><tr><th scope="col">Time</th><th scope="col">Atari</th><th scope="col">Service</th>
        <th scope="col">To</th><th scope="col">Result</th></tr></thead>
      %(events)s
    </table></div>
  </section>
</main>
<aside class="side">
  <section class="card pad" aria-labelledby="atari-h"><h2 id="atari-h">Ataris</h2>%(ataris)s</section>
  <section class="card pad" aria-labelledby="cfg-h"><h2 id="cfg-h">Settings</h2>%(settings)s</section>
  <section class="card pad" aria-labelledby="sys-h"><h2 id="sys-h">The computer</h2>%(meters)s</section>
</aside>
</div>
<footer class="foot small muted">
  <span>Read-only. The counts start again when the Gateway starts. The same as JSON: <a href="/status.json"
    class="mono">/status.json</a></span>
  <span>AERA | Erez Yaary &middot; GPL</span>
</footer>
</div>
</body>
</html>
"""

CSS = """
:root{--bg:#0e1217;--card:#161c23;--soft:#1f2730;--line:#2a3440;--text:#e8edf2;--muted:#9aa7b4;
--ok:#5fd39a;--okbg:rgba(95,211,154,.14);--warn:#f0b45a;--warnbg:rgba(240,180,90,.15);
--bad:#ff8a7a;--badbg:rgba(255,138,122,.15);--off:#9aa7b4;--offbg:rgba(154,167,180,.12);--accent:#4cc3b5;--up:#7fb2ea;
color-scheme:dark}
:root[data-theme=light]{--bg:#f4f6f8;--card:#fff;--soft:#eef1f4;--line:#dde3e9;--text:#16202a;--muted:#5a6773;
--ok:#167a4a;--okbg:#dff3e8;--warn:#8a5a00;--warnbg:#fbeed3;--bad:#b3261e;--badbg:#fbe1de;--off:#5a6773;
--offbg:#eef1f4;--accent:#127a6f;--up:#2f6fb0;color-scheme:light}
@media (prefers-color-scheme:light){:root:not([data-theme=dark]){--bg:#f4f6f8;--card:#fff;--soft:#eef1f4;
--line:#dde3e9;--text:#16202a;--muted:#5a6773;--ok:#167a4a;--okbg:#dff3e8;--warn:#8a5a00;--warnbg:#fbeed3;
--bad:#b3261e;--badbg:#fbe1de;--off:#5a6773;--offbg:#eef1f4;--accent:#127a6f;--up:#2f6fb0;color-scheme:light}}
*{box-sizing:border-box}
[hidden]{display:none!important}
html:not(.js) .js-only{display:none!important}
body{margin:0;background:var(--bg);color:var(--text);font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",
Roboto,"Helvetica Neue",Arial,sans-serif}
a{color:var(--accent)}
.mono{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,"Liberation Mono",monospace}
.small{font-size:12px}.muted{color:var(--muted)}.normal{font-weight:400}
.wrap{max-width:1280px;margin:0 auto;padding:28px 16px 48px;display:flex;flex-direction:column;gap:24px}
.top{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:16px}
.brand{display:flex;align-items:center;gap:14px}
.logo{fill:none;stroke:var(--accent);stroke-width:2}
.logo-a{fill:none;stroke:var(--accent);stroke-width:2.4;stroke-linecap:round;stroke-linejoin:round}
h1{margin:0;font-size:22px;font-weight:700;letter-spacing:-.01em}
h2{margin:0;font-size:16px;font-weight:600}
.sub{color:var(--muted);font-size:13px}
.tools{display:flex;flex-wrap:wrap;align-items:center;gap:10px}
.pill{display:inline-flex;align-items:center;gap:8px;padding:6px 12px;border-radius:999px;font-weight:600;
font-size:13px;background:var(--offbg);color:var(--off)}
.pill::before,.chip::before{content:"";width:8px;height:8px;border-radius:50%;background:currentColor}
.ok{background:var(--okbg);color:var(--ok)}.warn{background:var(--warnbg);color:var(--warn)}
.bad{background:var(--badbg);color:var(--bad)}.off{background:var(--offbg);color:var(--off)}
.btn{min-height:44px;padding:0 16px;border-radius:10px;border:1px solid var(--line);background:var(--card);
color:var(--text);cursor:pointer;display:inline-flex;align-items:center;gap:8px;font:inherit}
.small-btn{min-height:36px;padding:0 12px;background:var(--soft)}
.lost{margin:0;padding:10px 14px;border-radius:10px;background:var(--warnbg);color:var(--warn);font-weight:500}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px}
.pad{padding:16px 18px}.pad h2{margin-bottom:12px}
.tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px}
.tile{padding:16px 18px}
.label{color:var(--muted);font-size:12px;text-transform:uppercase;letter-spacing:.06em}
.big{font-size:26px;font-weight:700;margin-top:4px;overflow-wrap:anywhere}
.big.mono{font-size:22px;font-weight:500;margin-top:6px}
.cols{display:flex;flex-wrap:wrap;gap:24px;align-items:flex-start}
.main{flex:999 1 640px;min-width:0;display:flex;flex-direction:column;gap:24px}
.side{flex:1 1 300px;min-width:0;display:flex;flex-direction:column;gap:24px}
.head{display:flex;flex-wrap:wrap;align-items:baseline;justify-content:space-between;gap:12px;margin-bottom:12px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:12px}
.svc{text-align:left;cursor:pointer;background:var(--card);color:var(--text);border:1px solid var(--line);
border-radius:14px;padding:16px 18px;display:flex;flex-direction:column;gap:10px;font:inherit;min-height:44px}
.svc[aria-pressed=true]{border:2px solid var(--accent);padding:15px 17px}
.svc.absent{opacity:.6}
.row{display:flex;align-items:center;justify-content:space-between;gap:8px;width:100%}
.name{font-size:16px;font-weight:700;margin-right:8px}
.chip{display:inline-flex;align-items:center;gap:6px;padding:3px 10px;border-radius:999px;font-size:12px;
font-weight:600;white-space:nowrap}
.chip::before{width:7px;height:7px}
.tags{display:flex;flex-wrap:wrap;gap:6px}
.ver{font-size:13px;font-weight:700;color:var(--muted);margin:0 8px 0 2px;font-variant-numeric:tabular-nums}.ver.bad{color:var(--bad)}.tag{font-size:12px;padding:2px 8px;border-radius:6px;background:var(--soft)}
.tag.muted{color:var(--muted)}
.nums{display:flex;gap:20px;width:100%;align-items:flex-end}
.flow{display:flex;gap:18px;align-items:baseline;font-size:20px;font-weight:700}
.fl-down{color:var(--accent)}.fl-up{color:var(--up)}
.num b{display:block;font-size:20px}
.spark{flex:1;display:flex;justify-content:flex-end}
.spark polyline{stroke:var(--accent)}
.lastline{color:var(--muted);font-size:12px;border-top:1px solid var(--line);padding-top:8px;width:100%;
overflow-wrap:anywhere}
.table-card{overflow:hidden}
.table-head{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:10px;padding:14px 18px;
border-bottom:1px solid var(--line)}
.scroll{overflow-x:auto}
table{width:100%;border-collapse:collapse;font-size:13px;min-width:560px}
.net-atari{display:flex;flex-direction:column;gap:8px;padding:12px 0;border-top:1px solid var(--line)}
.net-atari:first-child{border-top:0;padding-top:0}
.net-atari h3,#network h3{margin:0;font-size:15px}
table.net{min-width:420px}table.net th{color:var(--text);font-weight:500;width:34%}
.verdict{margin:0;padding:8px 12px;border-radius:10px;background:var(--warnbg);color:var(--warn);font-size:13px}
.chart{margin:0}.chart svg{display:block;max-width:100%}.chart figcaption{margin-top:4px}
.key{display:inline-flex;align-items:center;gap:4px;margin-right:10px}.sw{display:inline-block;width:10px;height:3px}
th{color:var(--muted);text-align:left;font-weight:500;padding:10px 8px}
td{padding:9px 8px;border-top:1px solid var(--line);overflow-wrap:anywhere}
th:first-child,td:first-child{padding-left:18px}th:last-child,td:last-child{padding-right:18px}
td.strong{font-weight:600}
td.mono{white-space:nowrap;overflow-wrap:normal}
dd.lines{white-space:pre-line}
td.refused{color:var(--bad);font-weight:500}
.list{display:flex;flex-direction:column;gap:10px}
.atari{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:10px 12px;border-radius:10px;
background:var(--soft)}
.atari .r{text-align:right}
.st-live{color:var(--ok);font-weight:600}.st-bad{color:var(--bad);font-weight:600}.st{color:var(--muted);font-weight:600}
dl{margin:0;display:grid;grid-template-columns:auto 1fr;column-gap:14px;row-gap:10px;font-size:13px}
dt{color:var(--muted)}dd{margin:0;overflow-wrap:anywhere}
.meter-top{display:flex;justify-content:space-between;font-size:13px;margin-bottom:6px}
.bar{display:block}.bar .track{fill:var(--soft)}.bar .fill{fill:var(--accent)}.bar .fill.hot{fill:var(--warn)}
.foot{display:flex;flex-wrap:wrap;justify-content:space-between;gap:8px}
.empty{color:var(--muted);padding:6px 0}
.inline{display:inline}form label{display:inline-block;margin:6px 0}
input[type=text],input[type=password],input[type=number]{font:inherit;padding:6px 8px;border-radius:8px;border:1px solid var(--muted);
background:var(--soft);color:inherit;max-width:100%}
pre.log{max-height:60vh;overflow:auto;white-space:pre-wrap;overflow-wrap:anywhere;margin:0}
.admin .card{padding:16px 18px}.admin .card>h2{margin-bottom:12px}
.admin .card p{margin:0 0 12px}.admin .card pre{margin:0 0 12px;overflow-x:auto}
.admin .card form{margin-top:12px}.admin .card .inline{display:inline-block;margin:12px 8px 0 0}
.admin .card form label:has(input[type=checkbox]){display:flex;align-items:center;gap:8px}
.admin .table-card{padding:0}.admin .table-card>h2{padding:16px 18px 4px;margin:0}
"""

JS = r"""
(function () {
  "use strict";
  // the page comes filled in; this fetches it again every few seconds and
  // puts the new parts in place (never as markup: DOMParser, then nodes),
  // picks out one service's activity, and keeps the light or dark look
  var pick = null, root = document.documentElement;
  var PARTS = ["overall", "updated", "tiles", "services", "network", "events", "ataris", "settings", "meters"];
  root.className += " js";
  function $(id) { return document.getElementById(id); }

  function theme() {
    var t = root.getAttribute("data-theme");
    if (!t) t = window.matchMedia && window.matchMedia("(prefers-color-scheme: light)").matches ? "light" : "dark";
    return t;
  }
  try { var saved = localStorage.getItem("aera-dash-theme"); if (saved) root.setAttribute("data-theme", saved); } catch (e) {}

  function filter() {
    var cards = $("services").getElementsByTagName("button"), i, shown = 0, rows = $("events").rows;
    for (i = 0; i < cards.length; i++)
      cards[i].setAttribute("aria-pressed", cards[i].getAttribute("data-key") === pick ? "true" : "false");
    for (i = 0; i < rows.length; i++) {
      var key = rows[i].getAttribute("data-service");
      if (key === null) continue;
      rows[i].hidden = !!pick && key !== pick;
      if (!rows[i].hidden) shown++;
    }
    for (i = 0; i < rows.length; i++)
      if (rows[i].getAttribute("data-service") === null) rows[i].hidden = shown > 0;
    $("filter-word").textContent = "· " + (pick ? pick + " only" : "every service");
    $("clear").hidden = !pick;
  }

  function refresh() {
    var x = new XMLHttpRequest();
    x.open("GET", "/");
    x.timeout = 8000;
    x.onload = function () {
      if (x.status !== 200) return lost();
      var doc = new DOMParser().parseFromString(x.responseText, "text/html");
      for (var i = 0; i < PARTS.length; i++) {
        var now = $(PARTS[i]), next = doc.getElementById(PARTS[i]);
        if (now && next) now.parentNode.replaceChild(document.importNode(next, true), now);
      }
      $("lost").hidden = true;
      filter();
    };
    x.onerror = x.ontimeout = lost;
    x.send();
  }
  function lost() { $("lost").hidden = false; }

  document.addEventListener("DOMContentLoaded", function () {
    $("theme-word").textContent = theme() === "dark" ? "Light" : "Dark";
    $("theme").addEventListener("click", function () {
      var t = theme() === "dark" ? "light" : "dark";
      root.setAttribute("data-theme", t);
      try { localStorage.setItem("aera-dash-theme", t); } catch (e) {}
      $("theme-word").textContent = t === "dark" ? "Light" : "Dark";
    });
    document.addEventListener("click", function (ev) {
      var b = ev.target;
      while (b && b !== document && !(b.getAttribute && b.getAttribute("data-key"))) b = b.parentNode;
      if (b && b !== document) { pick = pick === b.getAttribute("data-key") ? null : b.getAttribute("data-key"); filter(); }
    });
    $("clear").addEventListener("click", function () { pick = null; filter(); });
    filter();
    setInterval(refresh, 4000);
  });
})();
"""

FILES = {"/dash.css": ("text/css; charset=utf-8", CSS), "/dash.js": ("text/javascript; charset=utf-8", JS)}


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "dashgate/" + VERSION
    protocol_version = "HTTP/1.1"
    # an answer's head and body go out at once: with Nagle, a kept-open
    # connection's every answer waited for the browser's delayed ACK
    disable_nagle_algorithm = True
    stats = None

    def log_message(self, fmt, *args):
        """-v: who asked for which of its own pages; never another path or a
        query, nor a malformed request's line (7.3: never a path)"""
        if Config.verbose:
            path = urlsplit(getattr(self, "path", "") or "").path
            say("%s %s %s" % (self.client_address[0], getattr(self, "command", None) or "-",
                              path if path in FILES or path in ("/", "/status.json", "/configure") else "(another page)"))

    def send(self, status, ctype, body):
        body = body.encode("utf-8") if isinstance(body, str) else body
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Content-Security-Policy",
                         "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; "
                         "img-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_GET(self):
        if not aeragate.client_ok(self.client_address[0], Config.allow):
            return self.send(403, "text/plain; charset=utf-8", "dashgate: not from this computer\n")
        path = self.path.split("?", 1)[0]
        if path == "/":
            return self.send(200, "text/html; charset=utf-8", page(status(self.stats, self.headers.get("Host", ""))))
        if path in FILES:
            return self.send(200, *FILES[path])
        if path == "/configure":
            return self.send(200, "text/html; charset=utf-8", CONFIGURE)
        if path == "/status.json":
            body = json.dumps(status(self.stats, self.headers.get("Host", "")), separators=(",", ":"))
            return self.send(200, "application/json", body)
        self.send(404, "text/plain; charset=utf-8", "dashgate: no such page\n")

    do_HEAD = do_GET


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


# ---------------------------------------------------------------- the admin pages
#
# Decided 28 Nov 2026: per service, its statistics, its settings and its
# log, and its settings changed or the service restarted, behind a
# password, over HTTPS with the Pi's own certificate on a port of their
# own (the overview stays open to the home network on --port). What 7.3
# asks of them: the password stored hashed (dashadmin), never logged; a
# session cookie (HttpOnly, Secure, SameSite=Strict) that ends after
# Config.idle unused; an address that gets the password wrong
# Config.tries times waits Config.lock_s, and so does everyone after
# Config.all_tries; a token in every form that changes something, and its
# Origin checked; the home network only, as the overview. Changes go
# through dashadmin, as root, which runs the installer: never a unit
# edited here.

class Admin:
    def __init__(self, now=time.time):
        self.now = now
        self.lock = threading.Lock()
        self.sessions = {}              # token -> {"ip", "last", "csrf", "said"}
        self.fails = collections.defaultdict(list)     # ip -> times
        self.all_fails = []
        self.asking = threading.Lock()  # one request to dashadmin at a time

    def locked(self, ip):
        t = self.now()
        with self.lock:
            self.fails[ip] = [x for x in self.fails[ip] if t - x < Config.lock_s]
            self.all_fails[:] = [x for x in self.all_fails if t - x < Config.lock_s]
            return len(self.fails[ip]) >= Config.tries or len(self.all_fails) >= Config.all_tries

    def sign_in(self, ip, password):
        """a session's token, or None ("locked" while it waits)"""
        if self.locked(ip):
            return "locked"
        try:
            stored = slurp(Config.admin_password)
        except OSError:
            stored = ""
        if password and dashadmin.check_password(password, stored):
            token = secrets.token_urlsafe(32)
            with self.lock:
                self.fails.pop(ip, None)
                if len(self.sessions) >= 16:        # (the oldest goes)
                    del self.sessions[min(self.sessions, key=lambda k: self.sessions[k]["last"])]
                self.sessions[token] = {"ip": ip, "last": self.now(), "csrf": secrets.token_urlsafe(24),
                                        "said": None}
            say("%s signed in to the admin pages" % ip)
            return token
        with self.lock:
            self.fails[ip].append(self.now())
            self.all_fails.append(self.now())
        say("%s: a wrong admin password" % ip)
        return "locked" if self.locked(ip) else None

    def session(self, cookie, ip):
        token = None
        for part in (cookie or "").split(";"):
            k, _, v = part.strip().partition("=")
            if k == "aera_admin":
                token = v
        if not token:
            return None, None
        with self.lock:
            s = self.sessions.get(token)
            if s is None:
                return None, None
            if s["ip"] != ip or self.now() - s["last"] > Config.idle:
                del self.sessions[token]
                return None, None
            s["last"] = self.now()
            return token, s

    def sign_out(self, token):
        with self.lock:
            self.sessions.pop(token, None)

    def ask(self, req, wait=20.0):
        """(ok, text) of dashadmin's answer to req (checked here too)"""
        req = dashadmin.request(dict(req, id=secrets.token_hex(8)))
        with self.asking:
            tmp = Config.admin_request + ".new"
            try:
                os.makedirs(os.path.dirname(Config.admin_request), exist_ok=True)
                with private_file(tmp) as f:
                    json.dump(req, f)
                os.replace(tmp, Config.admin_request)
            except OSError as e:
                return False, "dashgate couldn't ask (%s)" % (e.strerror or type(e).__name__)
            end = self.now() + wait
            while self.now() < end:
                try:
                    with open(Config.admin_result) as f:
                        r = json.load(f)
                    if isinstance(r, dict) and r.get("id") == req["id"]:
                        return bool(r.get("ok")), str(r.get("text") or "")
                except (OSError, ValueError):
                    pass
                time.sleep(0.2)
            return False, ("It is still going: look again in a minute." if req["do"] == "set" else
                           "The Gateway didn't answer in time (is dashgate-admin.path running?).")


class private_file:
    """a new file only dashgate reads"""

    def __init__(self, path):
        self.path = path

    def __enter__(self):
        try:
            os.unlink(self.path)
        except FileNotFoundError:
            pass
        self.f = os.fdopen(os.open(self.path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600), "w")
        return self.f

    def __exit__(self, *exc):
        self.f.close()


def unit_stats(user, run=subprocess.run):
    """what systemd says of the service's unit: memory, CPU, restarts"""
    try:
        r = run(["systemctl", "show", "-p", "MemoryCurrent", "-p", "CPUUsageNSec", "-p", "NRestarts",
                 "-p", "MainPID", user + ".service"], capture_output=True, text=True, timeout=10)
        v = dict(ln.split("=", 1) for ln in r.stdout.splitlines() if "=" in ln)
    except (OSError, subprocess.SubprocessError):
        return {}
    out = {}
    for k, name in (("MemoryCurrent", "memory"), ("CPUUsageNSec", "cpu_ns"), ("NRestarts", "restarts"),
                    ("MainPID", "pid")):
        if v.get(k, "").isdigit() and int(v[k]) < 1 << 62:
            out[name] = int(v[k])
    return out


def unit_env_names(user):
    """the names of the unit's Environment= settings (never their values:
    a proxy's may hold a password)"""
    try:
        text = slurp(os.path.join(Config.units, user + ".service"))
    except OSError:
        return []
    names = []
    for line in text.splitlines():
        if line.startswith("Environment="):
            try:
                words = shlex.split(line[len("Environment="):])
            except ValueError:
                continue
            names += [w.split("=", 1)[0] for w in words if "=" in w]
    return names


ADMIN_PAGE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%(title)s</title>
<link rel="stylesheet" href="/dash.css">
</head>
<body class="admin">
<div class="wrap">
<header class="top">
  <div class="brand"><div><h1>%(title)s</h1><div class="sub">%(sub)s</div></div></div>
  <div class="tools">%(tools)s</div>
</header>
%(body)s
</div>
</body>
</html>
"""


def admin_page(title, sub, body, csrf=None):
    tools = ""
    if csrf:
        tools = ('<a class="btn" href="/">Services</a> <form method="post" action="/logout" class="inline">'
                 '<input type="hidden" name="csrf" value="%s"><button class="btn" type="submit">Sign out</button>'
                 '</form>' % esc(csrf))
    return ADMIN_PAGE % {"title": esc(title), "sub": esc(sub), "tools": tools, "body": body}


def login_body(msg=""):
    return ('<section class="card"><h2>Sign in</h2>%s<form method="post" action="/login">'
            '<label>Password <input type="password" name="password" autocomplete="current-password" '
            'autofocus required></label> <button class="btn" type="submit">Sign in</button></form></section>'
            % ('<p class="lost">%s</p>' % esc(msg) if msg else ""))


def auto_card(csrf, said=None):
    """the automatic update, on the admin pages' first page: its hours, or off"""
    if Config.docker:
        return ""
    n = auto_update()
    now = ("on, every %d hours" % n if n != 1 else "on, every hour") if n else "off"
    result = ""
    if said:
        result = '<pre class="mono small">%s</pre>' % esc(said[1]) if said[1] else ""
        result = '<p>%s</p>%s' % ("Done." if said[0] else "It didn't work.", result)
    off = ('<form method="post" action="/auto" class="inline"><input type="hidden" name="csrf" value="%s">'
           '<input type="hidden" name="every" value="0"><button class="btn" type="submit">Turn off</button></form>'
           % esc(csrf)) if n else ""
    return ('<section class="card"><h2>Automatic update</h2><p>Now: %s.</p><p class="small muted">The Gateway '
            'looks for a new release this often, and installs it with every setting kept; when there is '
            'nothing new it changes nothing.</p>%s<form method="post" action="/auto"><input type="hidden" '
            'name="csrf" value="%s"><label>Every <input type="number" name="every" min="1" max="%d" value="%d" '
            'size="4"> hours</label> <button class="btn" type="submit">Save</button></form> %s</section>'
            % (esc(now), result, esc(csrf), dashadmin.AUTO_MAX, n or 24, off))


def admin_index(d):
    rows = []
    for s in d["services"]:
        label, word = STATE.get(s["state"], ("off", s["state"]))[0], STATE.get(s["state"], ("", s["state"]))[1]
        name = ('<a href="/s/%s">%s</a>' % (esc(s["key"]), esc(s["name"])) if s["state"] != "not installed"
                else esc(s["name"]))
        rows.append("<tr><td>%s</td><td>%s</td><td class=\"st-%s\">%s</td><td class=\"mono\">%s</td>"
                    "<td class=\"mono\">%s</td></tr>" % (name, esc(s["apps"]), esc(label), esc(word),
                                                        esc(" ".join(str(p) for p in s["ports"])),
                                                        esc(num(s["today"]))))
    return ('<section class="card table-card"><h2>Services</h2><div class="scroll"><table><thead><tr>'
            '<th scope="col">Service</th><th scope="col">For</th><th scope="col">State</th>'
            '<th scope="col">Ports</th><th scope="col">Today</th></tr></thead><tbody>%s</tbody></table>'
            '</div></section>' % "".join(rows))


def service_body(key, d, found, sess, log, said):
    s = next(x for x in d["services"] if x["key"] == key)
    user = BY_KEY[key][1]
    args = (found.get(key) or {}).get("args") or []
    o, pos = opts(args)
    st = unit_stats(user)
    word = STATE.get(s["state"], ("", s["state"]))[1]
    facts = [("State", word + (" since " + when(s["since"]) if s.get("since") else "")),
             ("For", s["apps"]), ("What it does", s["speaks"]),
             ("Ports", " ".join(str(p) for p in s["ports"])),
             ("Connections today", num(s["today"])), ("Since dashgate started", num(s["total"])),
             ("Connected now", num(s["live"]))]
    if "memory" in st:
        facts.append(("Memory", size(st["memory"])))
    if "cpu_ns" in st:
        facts.append(("Processor time", span(st["cpu_ns"] / 1e9) if st["cpu_ns"] >= 60e9 else
                      "%.1f s" % (st["cpu_ns"] / 1e9)))
    if "restarts" in st:
        facts.append(("Restarts", num(st["restarts"])))
    stats = "".join("<dt>%s</dt><dd>%s</dd>" % (esc(k), esc(v)) for k, v in facts)
    sets = [("%s" % k, ", ".join(v) if any(v) else "on") for k, v in sorted(o.items())]
    if pos:
        sets.insert(0, ("servers", " ".join(pos)))
    sets += [("Environment", n) for n in unit_env_names(user)]
    settings_dl = "".join("<dt class=\"mono\">%s</dt><dd class=\"mono\">%s</dd>" % (esc(k), esc(v))
                          for k, v in sets) or "<dt>Settings</dt><dd>its defaults</dd>"
    csrf = esc(sess["csrf"])
    change = ""
    if key in dashadmin.CHANGE:
        allow = ", ".join(x for a in o.get("--allow", []) for x in a.split(",") if x) or "any"
        boxes = ""
        if key in dashadmin.LOCAL:
            boxes += ('<input type="hidden" name="has_allow_local" value="1"><label><input type="checkbox" '
                      'name="allow_local" value="1"%s> Also reach servers on the home network</label><br>'
                      % (" checked" if "--allow-local" in o else ""))
        if key in dashadmin.VERBOSE:
            boxes += ('<input type="hidden" name="has_verbose" value="1"><label><input type="checkbox" '
                      'name="verbose" value="1"%s> Log every request</label><br>'
                      % (" checked" if "-v" in o or "--verbose" in o else ""))
        note = ("<p class=\"small muted\">Saving restarts the dashboard: sign in again after.</p>"
                if key == "dash" else "")
        change = ('<section class="card"><h2>Change</h2><form method="post" action="/s/%s">'
                  '<input type="hidden" name="csrf" value="%s"><input type="hidden" name="do" value="set">'
                  '<label>Who may connect <input type="text" name="allow" value="%s" size="40" '
                  'spellcheck="false"></label><div class="small muted">Addresses, separated by commas, or '
                  '"any" for the whole home network. The ports stay as they are: each app has its own in '
                  'its settings.</div>%s%s<button class="btn" type="submit">Save</button></form></section>'
                  % (esc(key), csrf, esc(allow), boxes, note))
    restart = ('<form method="post" action="/s/%s" class="inline"><input type="hidden" name="csrf" value="%s">'
               '<input type="hidden" name="do" value="restart"><button class="btn" type="submit">Restart '
               '%s</button></form>' % (esc(key), csrf, esc(user)))
    result = ""
    if said:
        result = ('<section class="card"><h2>%s</h2><pre class="mono small">%s</pre></section>'
                  % ("Done" if said[0] else "It didn't work", esc(said[1])))
    return ('%s<div class="cols"><main class="main"><section class="card"><h2>Statistics</h2><dl>%s</dl>'
            '<p>%s</p></section>%s<section class="card"><h2>Log</h2><p class="small muted">The last %d '
            'lines, as the service keeps them: who connected where, never contents or passwords.</p>'
            '<pre class="mono small log">%s</pre></section></main><aside class="side"><section class="card">'
            '<h2>Settings</h2><dl>%s</dl></section></aside></div>'
            % (result, stats, restart, change, dashadmin.LOG_LINES, esc(log), settings_dl))


class AdminHandler(http.server.BaseHTTPRequestHandler):
    server_version = "dashgate/" + VERSION
    protocol_version = "HTTP/1.1"
    # an answer's head and body go out at once: with Nagle, a kept-open
    # connection's every answer waited for the browser's delayed ACK
    disable_nagle_algorithm = True
    stats = None
    admin = None

    def log_message(self, fmt, *args):
        pass                            # (what it does is said by Admin and below, never a path)

    def send(self, status, body, ctype="text/html; charset=utf-8", headers=()):
        body = body.encode("utf-8") if isinstance(body, str) else body
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Referrer-Policy", "same-origin")
        self.send_header("Strict-Transport-Security", "max-age=31536000")
        self.send_header("Content-Security-Policy",
                         "default-src 'none'; style-src 'self'; img-src 'self'; base-uri 'none'; "
                         "form-action 'self'; frame-ancestors 'none'")
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def go(self, where, cookie=None):
        h = [("Location", where)]
        if cookie is not None:
            h.append(("Set-Cookie", cookie))
        self.send(303, "", "text/plain; charset=utf-8", h)

    def ip(self):
        return self.client_address[0]

    def allowed(self):
        if aeragate.client_ok(self.ip(), Config.allow):
            return True
        self.send(403, "dashgate: not from this computer\n", "text/plain; charset=utf-8")
        return False

    def do_GET(self):
        if not self.allowed():
            return
        path = self.path.split("?", 1)[0]
        if path == "/dash.css":
            return self.send(200, CSS, "text/css; charset=utf-8")
        token, sess = self.admin.session(self.headers.get("Cookie"), self.ip())
        if sess is None:
            if path != "/":
                return self.go("/")
            return self.send(200, admin_page("AERA-Gateway admin", "Sign in to see and change the services",
                                             login_body()))
        found, started = from_systemd(), None
        d = status(self.stats, self.headers.get("Host", ""), found, started)
        if path == "/":
            said, sess["said"] = sess.get("said"), None
            said = said if said and said[0] == "auto" else None
            return self.send(200, admin_page("AERA-Gateway admin", "Each service's statistics, settings and log",
                                             admin_index(d) + auto_card(sess["csrf"], said and said[1:]),
                                             sess["csrf"]))
        m = re.fullmatch(r"/s/([a-z]+)", path)
        if not m or m.group(1) not in BY_KEY or m.group(1) not in found:
            return self.send(404, "dashgate: no such page\n", "text/plain; charset=utf-8")
        key = m.group(1)
        ok, log = self.admin.ask({"do": "log", "key": key})
        log = log or ("(nothing yet)" if ok else "")
        said, sess["said"] = sess.get("said"), None
        said = said if said and said[0] == key else None
        self.send(200, admin_page(BY_KEY[key][1], "%s, on AERA-Gateway" % BY_KEY[key][3],
                                  service_body(key, d, found, sess, log, said and said[1:]), sess["csrf"]))

    do_HEAD = do_GET

    def form(self):
        try:
            n = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            n = -1
        if not 0 <= n <= 8192:
            return None
        try:
            return {k: v[-1] for k, v in parse_qs(self.rfile.read(n).decode("utf-8"), keep_blank_values=True,
                                                  max_num_fields=20).items()}
        except (UnicodeDecodeError, ValueError):
            return None

    def same_origin(self):
        """not from another site's page. A browser sends its page's origin
        (Referrer-Policy: same-origin), or "null" when it holds it back (a
        privacy setting): the token in the form decides then. Refused
        before (1.63): every browser's "null" under no-referrer, so nobody
        could sign in"""
        origin = self.headers.get("Origin")
        return origin in (None, "null") or origin == "https://" + (self.headers.get("Host") or "")

    def do_POST(self):
        if not self.allowed():
            return
        path = self.path.split("?", 1)[0]
        f = self.form()
        if f is None or not self.same_origin():
            return self.send(400, "dashgate: not a request this takes\n", "text/plain; charset=utf-8")
        if path == "/login":
            token = self.admin.sign_in(self.ip(), f.get("password", ""))
            if token == "locked":
                return self.send(429, admin_page("AERA-Gateway admin", "Sign in", login_body(
                    "Too many wrong passwords: try again in %d minutes." % (Config.lock_s // 60))))
            if token is None:
                return self.send(403, admin_page("AERA-Gateway admin", "Sign in", login_body("Wrong password.")))
            return self.go("/", "aera_admin=%s; Path=/; Secure; HttpOnly; SameSite=Strict" % token)
        token, sess = self.admin.session(self.headers.get("Cookie"), self.ip())
        if sess is None or not secrets.compare_digest(f.get("csrf", ""), sess["csrf"]):
            return self.send(403, "dashgate: sign in again\n", "text/plain; charset=utf-8")
        if path == "/logout":
            self.admin.sign_out(token)
            return self.go("/", "aera_admin=; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=0")
        if path == "/auto" and not Config.docker:
            try:
                req = {"do": "auto", "every": int(f.get("every", ""))}
                ok, text = self.admin.ask(req, wait=30.0)
            except (ValueError, dashadmin.Bad) as e:
                ok, text = False, ("the hours are 1 to %d" % dashadmin.AUTO_MAX if isinstance(e, ValueError)
                                   else str(e))
            say("%s set the automatic update: %s" % (self.ip(), "done" if ok else "it didn't work"))
            sess["said"] = ("auto", ok, text)
            return self.go("/")
        m = re.fullmatch(r"/s/([a-z]+)", path)
        if not m or m.group(1) not in BY_KEY:
            return self.send(404, "dashgate: no such page\n", "text/plain; charset=utf-8")
        key = m.group(1)
        if f.get("do") == "restart":
            req = {"do": "restart", "key": key}
        elif f.get("do") == "set":
            allow = [x.strip() for x in re.split(r"[,\s]+", f.get("allow", "")) if x.strip()] or ["any"]
            req = {"do": "set", "key": key, "allow": allow}
            if f.get("has_allow_local"):
                req["allow_local"] = f.get("allow_local") == "1"
            if f.get("has_verbose"):
                req["verbose"] = f.get("verbose") == "1"
        else:
            return self.send(400, "dashgate: not a request this takes\n", "text/plain; charset=utf-8")
        try:
            ok, text = self.admin.ask(req, wait=120.0 if req["do"] == "set" else 30.0)
        except dashadmin.Bad as e:
            ok, text = False, str(e)
        say("%s %s %s: %s" % (self.ip(), "restarted" if req["do"] == "restart" else "changed the settings of",
                              key, "done" if ok else "it didn't work"))
        sess["said"] = (key, ok, text)
        self.go("/s/" + key)


class AdminServer(Server):
    """HTTPS, TLS 1.2 or newer, each handshake in its own thread"""

    def __init__(self, addr, handler, cert, key):
        super().__init__(addr, handler)
        self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        self.ctx.load_cert_chain(cert, key)

    def finish_request(self, request, client_address):
        if not aeragate.client_ok(client_address[0], Config.allow):
            return                  # (no handshake for those who may not)
        request.settimeout(30)
        try:
            tls = self.ctx.wrap_socket(request, server_side=True)
        except (ssl.SSLError, OSError):
            return
        try:
            self.RequestHandlerClass(tls, client_address, self)
        finally:
            try:
                tls.close()
            except OSError:
                pass


def start_admin(stats):
    """the admin pages, when they're set up: a password and a certificate"""
    if not Config.admin_port:
        return None
    missing = [p for p in (Config.admin_password, Config.admin_cert, Config.admin_key) if not os.path.exists(p)]
    if missing:
        say("the admin pages are off: %d of their files aren't there (sudo aera-gateway install dash --password)"
            % len(missing))
        return None
    AdminHandler.stats, AdminHandler.admin = stats, Admin()
    srv = AdminServer((Config.bind, Config.admin_port), AdminHandler, Config.admin_cert, Config.admin_key)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    say("dashgate's admin pages on https://%s:%d" % (Config.bind, Config.admin_port))
    return srv


def parser():
    ap = argparse.ArgumentParser(description="The Gateway's dashboard, for a browser on the home network")
    ap.add_argument("--port", type=int, default=8888)
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--allow", action="append", default=[],
                    help="only this address may see it (more: repeat); default: the home network")
    ap.add_argument("--socket", default="/run/aera-dash/events.sock", help="where the gateways tell it")
    ap.add_argument("--admin-port", type=int, default=0, help="the admin pages' HTTPS port (none by default)")
    ap.add_argument("--admin-cert", default=Config.admin_cert, help="their certificate")
    ap.add_argument("--admin-key", default=Config.admin_key, help="its key")
    ap.add_argument("-v", "--verbose", action="store_true", help="log every request")
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    Config.port, Config.bind, Config.socket = a.port, a.bind, a.socket
    Config.allow = [x for v in a.allow for x in v.split(",") if x]
    Config.verbose = a.verbose
    try:
        Config.docker = slurp(Config.container_file).strip() == "docker"    # (systemd's own record)
    except OSError:
        pass
    Config.admin_port, Config.admin_cert, Config.admin_key = a.admin_port, a.admin_cert, a.admin_key
    stats = Stats()
    Handler.stats = stats
    try:
        listen(stats, Config.socket)
    except OSError as e:
        say("can't listen on %s (%s): no counts" % (Config.socket, e.strerror or e))
    claude = Claude(stats)

    def poll():
        while True:
            try:
                claude.poll(ports("claude", None)[0])
            except Exception:       # (the dashboard goes on without ClaudeST's counts)
                pass
            time.sleep(3)
    threading.Thread(target=poll, daemon=True).start()

    def flows():
        while True:
            try:
                if FLOW.wanted():
                    FLOW.sample(from_systemd())
                else:
                    FLOW.idle()
            except Exception:       # (the dashboard goes on without the speeds now)
                pass
            time.sleep(FLOW_EVERY)
    threading.Thread(target=flows, daemon=True).start()
    try:
        start_admin(stats)
    except (OSError, ssl.SSLError) as e:
        say("the admin pages are off: %s" % (getattr(e, "strerror", None) or type(e).__name__))
    srv = Server((Config.bind, Config.port), Handler)
    say("dashgate %s listening on %s:%d" % (VERSION, Config.bind, Config.port))
    srv.serve_forever()


if __name__ == "__main__":
    main()
