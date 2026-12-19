#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""aera-gateway on a stand-in Pi: its files in a folder of their own, its
commands (systemctl, ufw, apt-get...) played by the test. The services'
units, settings, the take-over of the apps' own set-ups and the way back
when a new gateway doesn't start.

    python3 -m unittest gateway/test_installer.py
"""
import argparse
import contextlib
import importlib.machinery
import importlib.util
import io
import ipaddress
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import unittest.mock

HERE = os.path.dirname(os.path.abspath(__file__))
_loader = importlib.machinery.SourceFileLoader("aera_gateway", os.path.join(HERE, "aera-gateway"))
_spec = importlib.util.spec_from_loader("aera_gateway", _loader)
ag = importlib.util.module_from_spec(_spec)
_loader.exec_module(ag)


class FakePi(ag.Pi):
    def __init__(self, root):
        super().__init__(root)
        self.cmds = []
        self.debs = set()           # Debian packages installed (dpkg -s)
        self.users = set()
        self.active = set()
        self.ports = set()
        self.broken = False         # the next gateway started doesn't answer
        self.ufw = False
        self.owners = {}            # a folder's owner (user, group): media shares
        self.rules = []
        self.answers = []
        self.busy = set()           # ports another program has
        self.programs = set()       # installed beyond python3 (chromium, Xvfb...)
        self.paths = {}             # where one of them is, when not /usr/bin (the Chromium snap's)
        self.snaps = set()          # snaps installed
        self.homes = {}             # users' homes
        self.homedirs = ""          # snapd's homedirs setting
        self.no_modules = set()     # Python modules that aren't there
        self.arch = "aarch64"       # uname -m
        self.groups = set()         # groups added
        self.broken_build = False   # make fails (aerapdf's build)
        self.stdin = []             # lines a script gives on stdin

    def have(self, prog):
        return prog == "python3" or (prog == "ufw" and self.ufw is not None)

    def which(self, *progs):
        return next((self.paths.get(p, "/usr/bin/" + p) for p in progs if p in self.programs), None)

    def is_root(self):
        return True

    def tty(self):
        return bool(self.answers)

    def ask(self, prompt, secret=False):
        return self.answers.pop(0) if self.answers else ""

    def stdin_line(self):
        return self.stdin.pop(0) if self.stdin else ""

    def sleep(self, s):
        pass

    def own(self, fd, p, owner):
        self.cmds.append(("chown", owner, p))

    def started(self, name):
        unit = self.read(ag.unit_path(name)) or ""
        self.active.discard(name)
        if name == "claude-st":
            # it answers on its --tcp port, unless the bridge is broken
            env = self.read("/etc/claude-st/claude-st.env") or ""
            m = re.search(r"--tcp \S*:(\d+)", env)
            bridge = self.read("/opt/claude-st/bridge/claude_bridge.py") or ""
            if "BROKEN" in bridge or not m:
                return
            self.active.add(name)
            self.ports.add(m.group(1))
            return
        script, args = ag.exec_args(unit, name + ".py")
        if script is None:                  # not a gateway (stunnel4)
            return
        if self.broken and script.startswith(ag.OPT) or not os.path.exists(self.path(script)):
            return
        if name == "emailgate":
            ports = args[args.index("--ports") + 1].split(",")
        else:
            ports = [args[args.index("--port") + 1]]
            if "--admin-port" in args:          # (dashgate's admin pages)
                ports.append(args[args.index("--admin-port") + 1])
        if self.busy & set(ports):
            return
        self.active.add(name)
        self.ports |= set(ports)

    def run(self, *cmd, check=True, out="show", errors=True, input=None):
        self.cmds.append(cmd)
        rc, text = 0, ""
        c = list(cmd)
        if c[0] == "id":
            rc = 0 if c[1] in self.users else 1
        elif c[0] == "useradd":
            self.users.add(c[-1])
            self.homes[c[-1]] = c[c.index("--home-dir") + 1] if "--home-dir" in c else "/home/" + c[-1]
        elif c[0] == "usermod" and "--home" in c:
            self.homes[c[-1]] = c[c.index("--home") + 1]
        elif c[:2] == ["getent", "passwd"]:
            rc = 0 if c[2] in self.users else 2
            text = "%s:x:999:999::%s:/usr/sbin/nologin\n" % (c[2], self.homes.get(c[2], "/home/" + c[2]))
        elif c[:2] == ["snap", "list"]:
            rc = 0 if c[2] in self.snaps else 1
        elif c[:4] == ["snap", "get", "system", "homedirs"]:
            rc, text = (0, self.homedirs + "\n") if self.homedirs else (1, "")
        elif c[:3] == ["snap", "set", "system"]:
            self.homedirs = c[3].split("=", 1)[1]
        elif c[:2] == ["systemctl", "restart"]:
            self.started(c[2].replace(".service", ""))
        elif c[:3] == ["systemctl", "disable", "--now"]:
            self.active.discard(c[3].replace(".service", ""))
        elif c[:2] == ["systemctl", "is-active"]:
            name = c[-1]
            rc = 0 if name in self.active else 3
            text = "active\n" if rc == 0 else "inactive\n"
        elif c[0] == "ss" and "established" in c:
            text = getattr(self, "ss_established", "")
        elif c[0] == "ss":
            port = c[-1].split(":")[-1].strip(" )")
            text = "LISTEN 0 5 0.0.0.0:%s\n" % port if port in self.ports | self.busy else ""
        elif c[:2] == ["ufw", "status"]:
            text = "Status: active\n" if self.ufw else "Status: inactive\n"
        elif c[:2] == ["ufw", "allow"]:
            self.rules.append((c[3], c[7]))
        elif c[:2] == ["getent", "group"]:
            rc = 0 if c[2] in self.groups else 2
        elif c[0] == "groupadd":
            self.groups.add(c[-1])
        elif c[:2] == ["uname", "-m"]:
            text = self.arch + "\n"
        elif c[:2] == ["dpkg", "-s"]:
            rc = 0 if c[2] in self.debs else 1
        elif c[:2] == ["apt-get", "install"]:
            self.debs.update(x for x in c[2:] if not x.startswith("-"))
        elif c[:2] == ["hostname", "-I"]:
            text = "192.168.1.50 fd00::10\n"
        elif c == ["hostname"]:
            text = "aera-gateway\n"
        elif c[0] == "openssl":         # a certificate and its key: stand-ins
            for flag, what in (("-keyout", "KEY"), ("-out", "CERT")):
                with open(c[c.index(flag) + 1], "w") as f:
                    f.write("-----BEGIN %s-----\n" % what)
        elif c[:3] == ["python3", "-m", "venv"]:
            os.makedirs(os.path.join(c[3], "bin"), exist_ok=True)
            for py in ("python", "python3", "pip"):
                with open(os.path.join(c[3], "bin", py), "w"):
                    pass
                os.chmod(os.path.join(c[3], "bin", py), 0o755)
        elif c[0].endswith("/venv/bin/python3") and c[1] == "-c":
            rc = 0 if os.path.exists(c[0]) and os.path.exists(os.path.join(os.path.dirname(c[0]), "pip-done")) else 1
        elif c[0].endswith("/venv/bin/pip") and c[1] == "install":
            with open(os.path.join(os.path.dirname(c[0]), "pip-done"), "w"):
                pass
        elif c[0] == "ls":
            rc = 2
        elif c[0] == "cc" and "-o" in c:    # aeravid's build: a stand-in
            if self.broken_build:
                rc = 1
            else:
                with open(c[c.index("-o") + 1], "w") as f:
                    f.write("#!/bin/sh\n")
        elif c[0] == "make":            # aerapens', aerajsc's or aerapdf's build: a stand-in for what it makes
            where = c[c.index("-C") + 1]
            if self.broken_build:
                rc = 2
                if check:
                    raise ag.Failed("%s failed" % " ".join(cmd))
                return subprocess.CompletedProcess(cmd, rc, "", "")
            made = {"jsc": ("aerajsc",), "pdf": ("aerapdf", "pdftext", "pdfedit")}.get(os.path.basename(where),
                                                                                     ("aerapens",))
            for m in made:
                with open(os.path.join(where, m), "wb") as f:
                    f.write(b"\x7fELF\x02\x01\x01\0" + bytes(range(256)))   # a program's bytes, not text
        elif c[:2] == ["python3", "-c"] and c[2].startswith("import "):
            rc = 1 if c[2][7:] in self.no_modules else 0
        if check and rc:
            raise ag.Failed("%s failed" % " ".join(cmd))
        return subprocess.CompletedProcess(cmd, rc, text if out == "keep" else None)


OLD_MAIL = """[Unit]
Description=EMail gateway for the Atari (TLS to the mail provider)
After=network-online.target
Wants=network-online.target

[Service]
User=emailgate
ExecStart=/usr/bin/python3 /usr/local/bin/emailgate.py -v --ports 2143,2587,2110 --allow 192.168.1.60 \
imap.mail.me.com smtp.mail.me.com:587
Restart=always
RestartSec=5
# the mail ports are below 1024: that one privilege, and no other
AmbientCapabilities=CAP_NET_BIND_SERVICE
CapabilityBoundingSet=CAP_NET_BIND_SERVICE
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes

[Install]
WantedBy=multi-user.target
"""

OLD_DAV = """[Unit]
Description=ECal gateway for the Atari (HTTPS for CalDAV and subscriptions)
After=network-online.target
Wants=network-online.target

[Service]
User=ecalgate
ExecStart=/usr/bin/python3 /usr/local/bin/ecalgate.py --port 8180 --allow-local
Environment=HTTPS_PROXY=http://192.168.1.2:3128
Restart=always
RestartSec=5
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes

[Install]
WantedBy=multi-user.target
"""

OLD_FTP = """[Unit]
Description=EFTP gateway for the Atari (FTPS and SFTP)
After=network-online.target
Wants=network-online.target

[Service]
User=eftpgate
ExecStart=/usr/bin/python3 /usr/local/bin/eftpgate.py --port 2121 --pasv-ports 30000-30099 --allow 192.168.1.60 \
--cafile /etc/ssl/nas-ca.pem -v
StateDirectory=eftpgate
Restart=always
RestartSec=5
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes

[Install]
WantedBy=multi-user.target
"""


def _owner(self, p):
    return self.owners.get(p, ("pat", "pat"))


FakePi.owner = _owner


class Base(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="aera-gateway-test.")
        self.addCleanup(shutil.rmtree, self.root, True)
        self.pi = FakePi(self.root)
        self.pi.write("/etc/ssl/certs/ca-certificates.crt", "roots")
        self.fetched = []

        def fetch(gw, pi, pairs):           # Argos Translate's models, without the network
            self.fetched.append(sorted(pairs))
            for a, b in pairs:
                pi.write("%s/%s_%s/metadata.json" % (ag.Translate.MODELS, a, b), '{"from_code": "%s"}' % a)
        patch = unittest.mock.patch.object(ag.Translate, "fetch", fetch)
        patch.start()
        self.addCleanup(patch.stop)
        self.downloads = []

        def download(gw, url, sums_url, name, dest):    # yt-dlp's and Deno's builds, without the network
            self.downloads.append((url, sums_url, name))
            if name.endswith(".zip"):
                import zipfile
                with zipfile.ZipFile(dest, "w") as z:
                    z.writestr("deno", "#!/bin/sh\n")
            else:
                with open(dest, "w") as f:
                    f.write("#!/bin/sh\n")
        patch = unittest.mock.patch.object(ag.Video, "download", download)
        patch.start()
        self.addCleanup(patch.stop)

    def run_ag(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = ag.main(list(argv), self.pi)
        self.out, self.err = out.getvalue(), err.getvalue()
        return rc

    def unit(self, name):
        return self.pi.read(ag.unit_path(name))

    def execstart(self, name):
        return [line for line in self.unit(name).splitlines() if line.startswith("ExecStart=")][0]


class RunTest(unittest.TestCase):
    def test_no_such_program(self):
        # what isn't there yet (translategate's venv on a first install) is a
        # failed command, never a traceback
        pi = ag.Pi()
        self.assertFalse(pi.ok("/no/such/venv/bin/python3", "-c", "import ctranslate2"))
        self.assertEqual(pi.out("/no/such/program"), "")
        with self.assertRaises(ag.Failed):
            pi.run("/no/such/program")


class ImageTest(unittest.TestCase):
    def test_nothing_started(self):
        """while the Docker image is built (AERA_GATEWAY_IMAGE=1) no systemd
        runs: the units are enabled, nothing is started or waited for"""
        ran = []

        def run(cmd, **kw):
            ran.append(tuple(cmd))
            return subprocess.CompletedProcess(cmd, 0, "", None)
        with unittest.mock.patch.object(ag, "IMAGE", True), unittest.mock.patch.object(ag.subprocess, "run", run):
            pi = ag.Pi()
            pi.run("systemctl", "enable", "--now", "videogate-update.timer")
            pi.run("systemctl", "disable", "--now", "webgate-js.socket")
            self.assertTrue(ag.up(pi, "webgate", ["8280"]))
            self.assertTrue(ag.Translate().memory_ok(pi))
        self.assertEqual(ran, [("systemctl", "enable", "videogate-update.timer"),
                               ("systemctl", "disable", "webgate-js.socket")])


class RenameTest(unittest.TestCase):
    def test_across_layers(self):
        """a folder from a Docker image's layer, renamed in its container
        (overlayfs says EXDEV): copied and removed instead"""
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        os.makedirs(os.path.join(d, "a", "in"))
        with open(os.path.join(d, "a", "in", "f"), "w") as f:
            f.write("kept")
        real = os.rename

        def rename(a, b):
            if os.path.isdir(a):
                raise OSError(ag.errno.EXDEV, "Invalid cross-device link")
            return real(a, b)
        with unittest.mock.patch.object(ag.os, "rename", rename):
            ag.Pi(d).rename("/a", "/b")
            with self.assertRaises(FileNotFoundError):
                ag.Pi(d).rename("/nowhere", "/c")
        with open(os.path.join(d, "b", "in", "f")) as f:
            self.assertEqual(f.read(), "kept")
        self.assertFalse(os.path.exists(os.path.join(d, "a")))


class WriteTest(unittest.TestCase):
    """A file with keys in it is never open to others, not even while
    it is being written."""

    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root)
        self.umask = os.umask(0)
        self.addCleanup(os.umask, self.umask)

    def test_never_wider_than_mode(self):
        seen = []

        class Watched(ag.Pi):
            def own(self, fd, p, owner):
                seen.append(os.fstat(fd).st_mode & 0o777)

        pi = Watched(self.root)
        full = pi.path("/etc/claude-st/claude-st.env")
        os.makedirs(os.path.dirname(full))
        with open(full + ".aera-new", "w") as f:         # left over, open to all
            f.write("old\n")
        os.chmod(full + ".aera-new", 0o666)
        replace = os.replace

        def replacing(a, b):
            seen.append(os.stat(a).st_mode & 0o777)
            replace(a, b)
        with unittest.mock.patch.object(ag.os, "replace", replacing):
            pi.write("/etc/claude-st/claude-st.env", "CLAUDE_SESSION_KEY=sk\n", 0o640, "root:claude-st")
        self.assertEqual(seen, [0o600, 0o640])
        self.assertEqual(os.stat(full).st_mode & 0o777, 0o640)
        with open(full) as f:
            self.assertEqual(f.read(), "CLAUDE_SESSION_KEY=sk\n")
        self.assertFalse(os.path.exists(full + ".aera-new"))

    def test_mode_not_the_umask(self):
        os.umask(0o077)
        pi = ag.Pi(self.root)
        pi.write("/opt/x/run.py", "#\n", 0o755)
        self.assertEqual(os.stat(pi.path("/opt/x/run.py")).st_mode & 0o777, 0o755)


class WordsTest(unittest.TestCase):
    def test_round_trip(self):
        args = ["--cafile", "/etc/ssl/my nas/ca.pem", "100%", "$HOME", 'say "hi"', "a\\b"]
        line = "ExecStart=/usr/bin/python3 /opt/aera-gateway/eftpgate.py " + " ".join(map(ag.unit_word, args))
        self.assertEqual(ag.exec_args(line, "eftpgate.py"), ("/opt/aera-gateway/eftpgate.py", args))
        self.assertIn("100%%", line)
        self.assertIn("$$HOME", line)

    def test_allow_list(self):
        self.assertEqual(ag.allow_list(["192.168.1.5,192.168.1.6", "192.168.1.7"]),
                         ["192.168.1.5", "192.168.1.6", "192.168.1.7"])
        self.assertEqual(ag.allow_list(["192.168.1.5", "any"]), [])


class MailTest(Base):
    def test_fresh(self):
        self.assertEqual(self.run_ag("install", "mail", "imap.gmail.com", "smtp.gmail.com", "pop.gmail.com"), 0,
                         self.err)
        self.assertEqual(self.execstart("emailgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/emailgate.py -v --ports 143,587,110 "
                         "imap.gmail.com smtp.gmail.com pop.gmail.com")
        self.assertIn("AmbientCapabilities=CAP_NET_BIND_SERVICE", self.unit("emailgate"))
        for f in ag.FILES:
            self.assertTrue(self.pi.exists("/opt/aera-gateway/" + f), f)
        self.assertIn("emailgate", self.pi.users)
        self.assertIn("Incoming:  IMAP   Server: 192.168.1.50   Port: 143", self.out)
        self.assertIn("(or POP3        Server: 192.168.1.50   Port: 110)", self.out)
        self.assertIn("Outgoing (SMTP)   Server: 192.168.1.50   Port: 587", self.out)

    def test_servers_needed(self):
        self.assertEqual(self.run_ag("install", "mail"), 2)
        self.assertIn("IMAP_SERVER SMTP_SERVER", self.err)
        self.assertIsNone(self.unit("emailgate"))

    def test_settings_kept_and_changed(self):
        self.run_ag("install", "mail", "--allow", "192.168.1.60", "imap.gmail.com", "smtp.gmail.com")
        self.assertEqual(self.run_ag("install", "mail", "--ports", "2143,2587,2110"), 0, self.err)
        self.assertEqual(self.execstart("emailgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/emailgate.py -v --ports 2143,2587,2110 "
                         "--allow 192.168.1.60 imap.gmail.com smtp.gmail.com")
        self.assertIn("for 192.168.1.60 only", self.out)
        self.assertNotIn("POP3", self.out)
        self.assertNotIn("CAP_NET_BIND_SERVICE", self.unit("emailgate"))     # no low port: no privilege
        self.run_ag("install", "mail", "--allow", "any")
        self.assertNotIn("--allow", self.execstart("emailgate"))

    def stunnel(self):
        """EMail 1.x's set-up, and what systemctl stop stunnel4 could see"""
        self.pi.write(ag.Mail.STUNNEL, "pid = /run/stunnel4/atari-mail.pid\n[imap]\naccept = 0.0.0.0:143\n")
        self.pi.write("/run/stunnel4/atari-mail.pid", "4242\n")
        seen, run = [], self.pi.run

        def watched(*cmd, **kw):
            if cmd[:3] == ("systemctl", "stop", "stunnel4"):
                seen.append(self.pi.exists(ag.Mail.STUNNEL))
            return run(*cmd, **kw)
        self.pi.run = watched
        return seen

    def test_stunnel_goes(self):
        seen = self.stunnel()
        self.assertEqual(self.run_ag("install", "mail", "imap.mail.me.com", "smtp.mail.me.com:587"), 0, self.err)
        self.assertEqual(seen, [True])          # stopped while its .conf still said how
        self.assertIn(("kill", "4242"), self.pi.cmds)
        self.assertFalse(self.pi.exists(ag.Mail.STUNNEL))
        self.assertFalse(self.pi.exists(ag.Mail.STUNNEL + ".aera-old"))
        self.assertIn(("systemctl", "disable", "--now", "stunnel4"), self.pi.cmds)
        self.assertIn("and stopped stunnel", self.out)

    def test_stunnel_settings_kept(self):
        # EMail 1.x on its own ports, iCloud's STARTTLS, POP3, and --allow's ufw rules
        self.pi.write(ag.Mail.STUNNEL, "pid = /run/stunnel-atari-mail.pid\n"
                      "[imap]\nclient = yes\naccept = 0.0.0.0:1143\nconnect = imap.mail.me.com:993\n"
                      "[smtp]\nclient = yes\naccept = 0.0.0.0:1025\nconnect = smtp.mail.me.com:587\n"
                      "protocol = smtp\n"
                      "[pop3]\nclient = yes\naccept = 0.0.0.0:1110\nconnect = pop.example.com:995\n")
        status = self.pi.out

        def out(*cmd):
            if cmd[:3] == ("ufw", "show", "added"):         # whether ufw is on or not
                return "Added user rules (see 'ufw status' for running firewall):\n" \
                       "ufw allow from 192.168.1.60 to any port 1143 proto tcp\nufw deny 1143/tcp\n" \
                       "ufw deny 1025/tcp\nufw deny 1110/tcp\n"
            return status(*cmd)
        self.pi.out = out
        self.assertEqual(self.run_ag("install", "mail", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("emailgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/emailgate.py -v --ports 1143,1025,1110 "
                         "--allow 192.168.1.60 imap.mail.me.com smtp.mail.me.com:587 pop.example.com")
        for port in ("1143", "1025", "1110"):
            self.assertIn(("ufw", "delete", "deny", port + "/tcp"), self.pi.cmds)
        self.assertNotIn("change them in EMail", self.out)

        # the same, given other ports: EMail must be told
        self.setUp()
        self.pi.write(ag.Mail.STUNNEL, "[imap]\naccept = 0.0.0.0:1143\nconnect = imap.gmail.com:993\n"
                      "[smtp]\naccept = 0.0.0.0:1025\nconnect = smtp.gmail.com:465\n")
        self.assertEqual(self.run_ag("install", "mail", "--ports", "143,587"), 0, self.err)
        self.assertIn("--ports 143,587,110 imap.gmail.com smtp.gmail.com\n",
                      self.execstart("emailgate") + "\n")
        self.assertIn("was on ports 1143, 1025; emailgate is on 143, 587", self.out)

    def test_stunnel_back(self):
        # emailgate doesn't start: EMail 1.x's set-up is as it was
        self.stunnel()
        self.pi.broken = True
        self.assertEqual(self.run_ag("install", "mail", "imap.mail.me.com", "smtp.mail.me.com:587"), 1)
        self.assertTrue(self.pi.exists(ag.Mail.STUNNEL))
        self.assertFalse(self.pi.exists(ag.Mail.STUNNEL + ".aera-old"))
        self.assertIn(("systemctl", "restart", "stunnel4"), self.pi.cmds)
        self.assertNotIn(("systemctl", "disable", "--now", "stunnel4"), self.pi.cmds)
        self.assertIn("is back", self.out)

    def test_firewall(self):
        self.pi.ufw = True
        self.run_ag("install", "mail", "imap.gmail.com", "smtp.gmail.com")
        self.assertEqual(sorted(self.pi.rules), sorted((f, p) for f in ag.HOME_NETS for p in ("143", "587")))


class TakeOverTest(Base):
    """A Pi set up by the apps' own install.sh"""

    def setUp(self):
        super().setUp()
        for name, unit in (("emailgate", OLD_MAIL), ("ecalgate", OLD_DAV), ("eftpgate", OLD_FTP)):
            self.pi.write(ag.unit_path(name), unit)
            self.pi.write("/usr/local/bin/%s.py" % name, "# the app's copy\n", 0o755)
            self.pi.users.add(name)
            self.pi.started(name)
        self.pi.write("/var/lib/eftpgate/known_hosts", "[sftp.example]:22 ssh-ed25519 AAAA\n", 0o600)

    def test_update_keeps_everything(self):
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertEqual(self.execstart("emailgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/emailgate.py -v --ports 2143,2587,2110 "
                         "--allow 192.168.1.60 imap.mail.me.com smtp.mail.me.com:587")
        self.assertEqual(self.execstart("ecalgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/ecalgate.py --port 8180 --allow-local")
        self.assertIn("Environment=HTTPS_PROXY=http://192.168.1.2:3128", self.unit("ecalgate"))
        self.assertEqual(self.execstart("eftpgate"),
                         "ExecStart=/usr/bin/python3 /opt/aera-gateway/eftpgate.py --port 2121 --pasv-ports "
                         "30000-30099 --allow 192.168.1.60 --cafile /etc/ssl/nas-ca.pem -v")
        self.assertIn("StateDirectory=eftpgate", self.unit("eftpgate"))
        for name in ("emailgate", "ecalgate", "eftpgate"):
            self.assertFalse(self.pi.exists("/usr/local/bin/%s.py" % name), name)
            self.assertIn(name, self.pi.active)
        self.assertEqual(self.pi.read("/var/lib/eftpgate/known_hosts"), "[sftp.example]:22 ssh-ed25519 AAAA\n")
        self.assertFalse(any(c[0] == "useradd" for c in self.pi.cmds))
        self.run_ag("status")
        self.assertNotIn("take", self.out)

    def test_status_before(self):
        self.run_ag("status")
        self.assertIn("app's own install.sh", self.out)
        self.assertIn("port 2143 2587; only 192.168.1.60; imap.mail.me.com smtp.mail.me.com:587", self.out)

    def test_old_one_back_when_the_new_one_fails(self):
        self.pi.broken = True
        self.assertEqual(self.run_ag("install", "dav", "--port", "8181"), 1)
        self.assertIn("ecalgate didn't start. The one before is running again.", self.err)
        self.assertEqual(self.unit("ecalgate"), OLD_DAV)
        self.assertTrue(self.pi.exists("/usr/local/bin/ecalgate.py"))
        self.assertFalse(self.pi.exists("/opt/aera-gateway"))
        self.assertIn("ecalgate", self.pi.active)

    def test_update_goes_back_too(self):
        self.pi.broken = False
        self.run_ag("update")
        before = self.pi.read("/opt/aera-gateway/aeragate.py")
        self.pi.write("/opt/aera-gateway/aeragate.py", "# the one running\n")
        unit = self.unit("ecalgate")
        self.pi.broken = True
        self.assertEqual(self.run_ag("install", "dav", "--no-allow-local"), 1)
        self.assertEqual(self.unit("ecalgate"), unit)
        self.assertEqual(self.pi.read("/opt/aera-gateway/aeragate.py"), "# the one running\n")
        self.assertNotEqual(before, "# the one running\n")

    def test_remove(self):
        self.run_ag("update")
        self.assertEqual(self.run_ag("remove", "ftp"), 0)
        self.assertIn("SSH keys it remembered stay", self.out)
        self.assertIsNone(self.unit("eftpgate"))
        self.assertTrue(self.pi.exists("/var/lib/eftpgate/known_hosts"))
        self.assertTrue(self.pi.exists("/opt/aera-gateway"))
        self.run_ag("remove", "mail")
        self.run_ag("remove", "cal")
        self.assertFalse(self.pi.exists("/opt/aera-gateway"))


class DavFtpTest(Base):
    def test_dav_settings(self):
        self.assertEqual(self.run_ag("install", "dav"), 0, self.err)
        self.assertEqual(self.execstart("ecalgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/ecalgate.py "
                                                     "--port 8180")
        self.assertIn("Address:     192.168.1.50", self.out)
        self.run_ag("install", "ecal", "--allow-local", "--allow", "192.168.1.60,192.168.1.51")
        self.run_ag("install", "econtact", "--port", "8181", "-v")
        self.assertEqual(self.execstart("ecalgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/ecalgate.py "
                                                     "--port 8181 --allow 192.168.1.60 --allow 192.168.1.51 "
                                                     "--allow-local -v")
        self.run_ag("install", "dav", "--no-allow-local", "--no-verbose", "--allow", "any")
        self.assertEqual(self.execstart("ecalgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/ecalgate.py "
                                                     "--port 8181")

    def test_ftp_library(self):
        """--library DIR (decided 1 Dec 2026): eftpgate serves the Library from
        DIR, which it may write; pdf's three programs needed; the password
        hashed in a file, never on the command line; an update keeps it;
        --no-library takes it away"""
        import importlib.util
        spec = importlib.util.spec_from_file_location("dashadmin", os.path.join(ag.HERE, "dashadmin.py"))
        dashadmin = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(dashadmin)
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library"), 1)
        self.assertIn("install pdf", self.err)
        self.assertIsNone(self.unit("eftpgate"))
        for f in ("aerapdf", "pdftext", "pdfedit"):
            self.pi.write("/opt/aera-gateway-pdf/" + f, b"\x7fELF", 0o755)
        for bad in ("/home/pi/Library", "/", "/etc/library", "/root/x"):
            self.assertEqual(self.run_ag("install", "ftp", "--library", bad), 2, bad)
        self.pi.stdin = ["tea at four"]
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library", "--library-password"), 0, self.err)
        self.assertEqual(self.execstart("eftpgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/eftpgate.py "
                         "--port 2121 --pasv-ports 30000-30099 --library /srv/library "
                         "--library-password-file /etc/aera-gateway/library-password")
        self.assertIn("ReadWritePaths=/srv/library", self.unit("eftpgate"))
        self.assertTrue(dashadmin.check_password("tea at four", self.pi.read("/etc/aera-gateway/library-password")))
        self.assertNotIn("tea at four", self.unit("eftpgate") + self.out + self.err)
        self.assertIn(("chown", "-R", "eftpgate:eftpgate", self.pi.path("/srv/library")), self.pi.cmds)
        self.assertIn("The Library is in /srv/library. In EPDF on the Atari, File > Open...", self.out)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/library.py"))
        # an update keeps it, password and all
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("--library /srv/library --library-password-file", self.execstart("eftpgate"))
        self.assertTrue(self.pi.exists("/etc/aera-gateway/library-password"))
        # off
        self.assertEqual(self.run_ag("install", "ftp", "--no-library"), 0, self.err)
        self.assertNotIn("--library", self.execstart("eftpgate"))
        self.assertNotIn("ReadWritePaths", self.unit("eftpgate"))
        self.assertFalse(self.pi.exists("/etc/aera-gateway/library-password"))
        for f in ("eftpgate.py", "library.py"):     # (eftpgate imports it, Library or not)
            self.assertTrue(self.pi.exists("/opt/aera-gateway/" + f), f)
        self.assertEqual(self.run_ag("install", "ftp", "--library-password"), 2)

    def test_the_apps_pages(self):
        """each service's summary names the app's page as the Settings
        standard has it (decided 2 and 3 Dec 2026): Options > Settings... >
        Gateway, Through the Gateway, Address and Port; EMail's each
        account (Options > Accounts... > Edit)"""
        ns = argparse.Namespace(port=8180, allow=[], ports="143,587,110", pop3=None, library=None,
                                engine="argos")
        page = "Options > Settings... > Gateway, Through the Gateway:"
        for gw, app in ((ag.Dav(), "ECal and EContact"), (ag.Ftp(), "EFTP"), (ag.Web(), "EWeb"),
                        (ag.Pdf(), "EConvert and EPDF"), (ag.Radio(), "EPlay"), (ag.Update(), "EUpdate")):
            told = gw.tell(ns, "192.168.1.50")
            self.assertIn("In %s on the Atari, %s" % (app, page), told, gw.key)
            self.assertIn("   Address:     192.168.1.50", told, gw.key)
            self.assertNotIn("   Gateway:", told, gw.key)
        self.assertIn("The Library (the family's documents, for EPDF) is off. To turn it on",
                      ag.Ftp().tell(ns, "192.168.1.50"))
        told = ag.Translate().tell(ns, "192.168.1.50")
        self.assertIn("For Translate in EMail, EPDF and EWeb", told)
        self.assertIn(page, told)
        self.assertIn("each account (Options > Accounts... > Edit):", ag.Mail().tell(ns, "192.168.1.50"))
        for old in ("Settings > Secure", "Settings > Connection", "Settings > Network", "Gateway mode"):
            for gw in (ag.Dav(), ag.Ftp(), ag.Web(), ag.Pdf(), ag.Radio(), ag.Update(), ag.Translate(), ag.Mail()):
                self.assertNotIn(old, gw.tell(ns, "192.168.1.50"), (gw.key, old))

    def test_ftp_library_share(self):
        """--share (decided 2 Dec 2026): Samba installed, the Library's
        folder shared as "Library", guests only, read and write, the home
        network only, SMB2 or newer, no other share; the folder the share
        user's, eftpgate in its group; an update keeps it; --no-share and
        remove take it off and give Samba's own settings back"""
        for f in ("aerapdf", "pdftext", "pdfedit"):
            self.pi.write("/opt/aera-gateway-pdf/" + f, b"\x7fELF", 0o755)
        self.assertEqual(self.run_ag("install", "ftp", "--share"), 2)            # (the Library first)
        self.pi.write("/etc/samba/smb.conf", "[global]\n   workgroup = MINE\n")     # (Samba's own, before)
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library", "--share"), 0, self.err)
        self.assertIn(("apt-get", "install", "-y", "-qq", "samba"), self.pi.cmds)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertTrue(conf.startswith(ag.Ftp.SMB_MARK))
        for line in ("[Library]", "path = /srv/library", "read only = no", "guest only = yes",
                     "force user = aera-library", "server min protocol = SMB2", "hosts deny = ALL",
                     "hosts allow = 127. 10. 172.16.0.0/255.240.0.0 192.168.", "veto files = /.aera/",
                     "load printers = no", "disable netbios = yes"):
            self.assertIn(line, conf)
        self.assertNotIn("[homes]", conf)
        self.assertNotIn("[printers]", conf)
        self.assertEqual(self.pi.read("/etc/samba/smb.conf.before-aera"), "[global]\n   workgroup = MINE\n")
        self.assertIn(("usermod", "-a", "-G", "aera-library", "eftpgate"), self.pi.cmds)
        self.assertIn(("chown", "-R", "aera-library:aera-library", self.pi.path("/srv/library")), self.pi.cmds)
        self.assertNotIn(("chown", "-R", "eftpgate:eftpgate", self.pi.path("/srv/library")), self.pi.cmds)
        self.assertIn(("systemctl", "restart", "smbd.service"), self.pi.cmds)
        # a restart needs no step by hand (the share lost at each restart, 4 Dec 2026: smbd bound to
        # wlan0 alone had started before Wi-Fi had its address): every address, a late one too, the
        # home network's by hosts allow; smbd after the network, and started again should it fail
        self.assertNotIn("bind interfaces only", conf)
        self.assertNotIn("interfaces =", conf)
        dropin = self.pi.read("/etc/systemd/system/smbd.service.d/aera-library.conf")
        for line in ("Wants=network-online.target", "After=network-online.target", "Restart=on-failure",
                     "RestartSec=5"):
            self.assertIn(line + "\n", dropin)
        self.assertLess(self.pi.cmds.index(("systemctl", "daemon-reload")),
                        self.pi.cmds.index(("systemctl", "restart", "smbd.service")))
        self.assertIn("UMask=0002", self.unit("eftpgate"))
        self.assertIn(("192.168.0.0/16", "445"), self.pi.rules)            # (the home network, not --allow)
        self.assertIn("anyone on the home", self.out)
        self.assertIn("smb://192.168.1.50/Library", self.out)
        # an update keeps it
        self.pi.cmds.clear()
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertTrue(self.pi.read("/etc/samba/smb.conf").startswith(ag.Ftp.SMB_MARK))
        self.assertIn(("systemctl", "restart", "smbd.service"), self.pi.cmds)
        self.assertTrue(self.pi.exists("/etc/systemd/system/smbd.service.d/aera-library.conf"))
        # off: Samba's own settings back, and Samba, which came with the share, stopped
        self.pi.cmds.clear()
        self.assertEqual(self.run_ag("install", "ftp", "--no-share"), 0, self.err)
        self.assertEqual(self.pi.read("/etc/samba/smb.conf"), "[global]\n   workgroup = MINE\n")
        self.assertIn(("systemctl", "disable", "--now", "smbd.service"), self.pi.cmds)
        self.assertFalse(self.pi.exists("/etc/samba/smb.conf.before-aera"))
        self.assertFalse(self.pi.exists("/etc/systemd/system/smbd.service.d/aera-library.conf"))
        self.assertIn("--library /srv/library", self.execstart("eftpgate"))
        self.assertIn(("chown", "-R", "eftpgate:eftpgate", self.pi.path("/srv/library")), self.pi.cmds)
        # on again, then remove ftp: off, and with no settings of Samba's own, Samba stopped
        self.pi.remove("/etc/samba/smb.conf")
        self.assertEqual(self.run_ag("install", "ftp", "--share"), 0, self.err)
        self.assertTrue(self.pi.read("/etc/samba/smb.conf").startswith(ag.Ftp.SMB_MARK))
        self.assertEqual(self.run_ag("remove", "ftp"), 0, self.err)
        self.assertIsNone(self.pi.read("/etc/samba/smb.conf"))
        self.assertIn(("systemctl", "disable", "--now", "smbd.service"), self.pi.cmds)
        # --no-library takes the share with it
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library", "--share"), 0, self.err)
        self.assertEqual(self.run_ag("install", "ftp", "--no-library"), 0, self.err)
        self.assertIsNone(self.pi.read("/etc/samba/smb.conf"))
        # a Samba of the Pi's own (not installed for the share): its settings back, and it goes on
        self.pi.remove(ag.Ftp.SMB_OURS)
        self.pi.programs.add("smbd")
        self.pi.write("/etc/samba/smb.conf", "[global]\n   workgroup = MINE\n[Music]\n   path = /srv/music\n")
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library", "--share"), 0, self.err)
        self.pi.cmds.clear()
        self.assertEqual(self.run_ag("install", "ftp", "--no-share"), 0, self.err)
        self.assertIn("[Music]", self.pi.read("/etc/samba/smb.conf"))
        self.assertIn(("systemctl", "restart", "smbd.service"), self.pi.cmds)
        self.assertNotIn(("systemctl", "disable", "--now", "smbd.service"), self.pi.cmds)

    def test_ftp_media_shares(self):
        """--media NAME=DIR (decided 7 Dec 2026: a media library's folders,
        Jellyfin's, managed from the PCs and Macs): shared as the Library is
        (guests, read and write, the home network, SMB2 or newer), with or
        without the Library; written as each folder's owner, readable by all,
        the folders' own owners kept; an update keeps them; exactly the ones
        given; --no-media takes them off, the Library's share stays"""
        for d in ("/home/pat/Music", "/home/pat/My Videos", "/srv/root-owned"):
            self.pi.makedirs(d)
        self.pi.owners["/srv/root-owned"] = ("root", "root")
        self.pi.write("/etc/samba/smb.conf", "[global]\n   workgroup = MINE\n")
        self.pi.ufw = True
        for bad in (["--media", "Music"], ["--media", "Library=/srv/x"], ["--media", "Music=/home/pat"],
                    ["--media", "Music=/etc/x"], ["--media", "M=/srv/a", "--media", "m=/srv/b"],
                    ["--media", "M=/srv/a", "--no-media"]):
            self.assertEqual(self.run_ag("install", "ftp", *bad), 2, bad)
        self.assertEqual(self.run_ag("install", "ftp", "--media", "Music=/home/pat/nowhere"), 1)
        self.assertIn("there is no such folder", self.err)
        self.assertEqual(self.run_ag("install", "ftp", "--media", "Root=/srv/root-owned"), 1)
        self.assertIn("the folder is root's", self.err)
        self.assertIsNone(self.pi.read("/etc/samba/smb.conf.before-aera"))
        self.assertEqual(self.run_ag("install", "ftp", "--media", "Music=/home/pat/Music",
                                     "--media", "Videos=/home/pat/My Videos"), 0, self.err)
        self.assertIn(("apt-get", "install", "-y", "-qq", "samba"), self.pi.cmds)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertTrue(conf.startswith(ag.Ftp.SMB_MARK))
        self.assertNotIn("[Library]", conf)
        music = conf[conf.index("[Music]"):conf.index("[Videos]")]
        for line in ("comment = AERA media", "path = /home/pat/Music", "read only = no", "guest only = yes",
                     "force user = pat", "force group = pat", "force create mode = 0644",
                     "force directory mode = 0755", "wide links = no"):
            self.assertIn(line, music)
        self.assertIn("path = /home/pat/My Videos", conf)
        for line in ("hosts deny = ALL", "server min protocol = SMB2", "guest account = aera-library"):
            self.assertIn(line, conf)
        self.assertFalse([c for c in self.pi.cmds if c[0] in ("chown", "chmod") and "/home/pat" in " ".join(c)])
        self.assertIn(("192.168.0.0/16", "445"), self.pi.rules)
        self.assertIn("smb://192.168.1.50/Videos", self.out)
        self.assertIn("\\\\192.168.1.50\\Music", self.out)
        # an update keeps them; the Library and its share beside them
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("[Videos]", self.pi.read("/etc/samba/smb.conf"))
        for f in ("aerapdf", "pdftext", "pdfedit"):
            self.pi.write("/opt/aera-gateway-pdf/" + f, b"\x7fELF", 0o755)
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library", "--share"), 0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertIn("[Library]", conf)
        self.assertIn("[Music]", conf)
        # exactly the ones given
        self.assertEqual(self.run_ag("install", "ftp", "--media", "Music=/home/pat/Music"), 0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertIn("[Music]", conf)
        self.assertNotIn("[Videos]", conf)
        self.assertIn("[Library]", conf)
        # --no-share: the Library's off, the media's on; --no-media: all off, Samba's own back
        self.assertEqual(self.run_ag("install", "ftp", "--no-share"), 0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertNotIn("[Library]", conf)
        self.assertIn("[Music]", conf)
        self.pi.cmds.clear()
        self.assertEqual(self.run_ag("install", "ftp", "--no-media"), 0, self.err)
        self.assertEqual(self.pi.read("/etc/samba/smb.conf"), "[global]\n   workgroup = MINE\n")
        self.assertIn(("systemctl", "disable", "--now", "smbd.service"), self.pi.cmds)

    def test_ftp_timemachine(self):
        """--timemachine DIR (decided 10 Dec 2026): a Time Machine share for the
        Macs at home, behind a password (the user timemachine), Samba's Apple
        extension on; the folder theirs alone, on a disk with extended
        attributes; a size limit if given; an update keeps it and asks
        nothing; --no-timemachine takes it off and keeps the backups"""
        self.pi.ufw = True
        for bad in (["--timemachine", "/home/pat"], ["--timemachine", "/etc/tm"], ["--timemachine", "/mnt/my disk"],
                    ["--timemachine", "/mnt/tm", "--no-timemachine"], ["--timemachine", "/mnt/tm",
                                                                     "--timemachine-size", "0"],
                    ["--media", "TimeMachine=/srv/x"]):
            self.assertEqual(self.run_ag("install", "ftp", *bad), 2, bad)
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine-size", "500"), 2)     # (no share yet)
        self.pi.stdin = ["short"]
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine", "/mnt/disk/tm"), 1)
        self.assertIn("8 characters", self.err)
        self.assertIsNone(self.pi.read("/etc/samba/smb.conf"))
        self.pi.stdin = ["tea at four"]
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine", "/mnt/disk/tm", "--timemachine-size", "500"),
                         0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        tm = conf[conf.index("[TimeMachine]"):]
        for line in ("comment = AERA Time Machine", "path = /mnt/disk/tm", "valid users = timemachine",
                     "guest ok = no", "read only = no", "fruit:time machine = yes",
                     "fruit:time machine max size = 500G", "wide links = no"):
            self.assertIn(line, tm)
        for line in ("vfs objects = catia fruit streams_xattr", "fruit:metadata = stream", "hosts deny = ALL",
                     "server min protocol = SMB2"):
            self.assertIn(line, conf)
        self.assertIn(("smbpasswd", "-a", "-s", "timemachine"), [c[:4] for c in self.pi.cmds])
        self.assertIn(("chown", "timemachine:timemachine", self.pi.path("/mnt/disk/tm")), self.pi.cmds)
        self.assertIn(("chmod", "700", self.pi.path("/mnt/disk/tm")), self.pi.cmds)
        self.assertIn(("192.168.0.0/16", "445"), self.pi.rules)
        self.assertIn("smb://192.168.1.50/TimeMachine", self.out)
        self.assertIn("Add Backup Disk, and choose TimeMachine", self.out)
        self.assertIn("up to 500 GB", self.out)
        self.assertNotIn("free space less 10%", self.out)
        # Bonjour (decided 10 Dec 2026): avahi-daemon, Time Machine's share alone, Samba's own off
        self.assertIn(("apt-get", "install", "-y", "-qq", "avahi-daemon"), self.pi.cmds)
        svc = self.pi.read("/etc/avahi/services/aera-timemachine.service")
        for want in ("<type>_smb._tcp</type>", "<port>445</port>", "<type>_adisk._tcp</type>",
                     "dk0=adVN=TimeMachine,adVF=0x82", "sys=waMa=0,adVF=0x100"):
            self.assertIn(want, svc)
        self.assertNotIn("Library", svc)
        self.assertIn("multicast dns register = no", self.pi.read("/etc/samba/smb.conf"))
        self.assertIn(("systemctl", "restart", "avahi-daemon.service"), self.pi.cmds)
        self.assertNotIn("tea at four", self.out + self.err)
        self.assertEqual(os.listdir(self.pi.path("/mnt/disk/tm")), [])        # (the probe gone)
        # an update keeps it, asks for nothing, the size kept
        self.pi.cmds.clear()
        self.pi.stdin = []
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("fruit:time machine max size = 500G", self.pi.read("/etc/samba/smb.conf"))
        self.assertFalse([c for c in self.pi.cmds if c[0] == "smbpasswd"])
        # another size; a new password only when asked for
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine-size", "800"), 0, self.err)
        self.assertIn("max size = 800G", self.pi.read("/etc/samba/smb.conf"))
        self.pi.stdin = ["a new password"]
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine-password"), 0, self.err)
        self.assertIn(("smbpasswd", "-a", "-s", "timemachine"), [c[:4] for c in self.pi.cmds])
        # beside the media shares
        self.pi.makedirs("/home/pat/Music")
        self.assertEqual(self.run_ag("install", "ftp", "--media", "Music=/home/pat/Music"), 0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertIn("[Music]", conf)
        self.assertIn("[TimeMachine]", conf)
        # off: the share gone, the backups kept
        self.pi.write("/mnt/disk/tm/Mac.sparsebundle/Info.plist", "x")
        self.assertEqual(self.run_ag("install", "ftp", "--no-timemachine"), 0, self.err)
        conf = self.pi.read("/etc/samba/smb.conf")
        self.assertNotIn("TimeMachine", conf)
        self.assertNotIn("fruit", conf)
        self.assertIn("[Music]", conf)
        self.assertTrue(self.pi.exists("/mnt/disk/tm/Mac.sparsebundle/Info.plist"))
        self.assertFalse(self.pi.exists("/etc/avahi/services/aera-timemachine.service"))
        self.assertIn(("systemctl", "disable", "--now", "avahi-daemon.service", "avahi-daemon.socket"), self.pi.cmds)
        # without a size: none, and the install suggests one (the disk's free space less 10%)
        self.pi.stdin = ["tea at four"]
        self.assertEqual(self.run_ag("install", "ftp", "--timemachine", "/mnt/disk/tm"), 0, self.err)
        self.assertNotIn("max size", self.pi.read("/etc/samba/smb.conf"))
        self.assertIn("with no limit: it may fill the disk", self.out)
        self.assertRegex(self.out, r"free space less 10%:\n   sudo \S+ install ftp --timemachine-size \d+")

    def test_ftp_timemachine_needs_xattrs(self):
        """a disk without extended attributes (FAT, exFAT, APFS) refused
        before anything changes, saying ext4"""
        self.pi.stdin = ["tea at four"]
        with unittest.mock.patch.object(ag.os, "setxattr", side_effect=OSError(95, "Operation not supported")):
            self.assertEqual(self.run_ag("install", "ftp", "--timemachine", "/media/usb/tm"), 1)
        self.assertIn("ext4", self.err)
        self.assertIsNone(self.pi.read("/etc/samba/smb.conf"))
        self.assertEqual(os.listdir(self.pi.path("/media/usb/tm")), [])

    def test_ftp_fresh_and_firewall(self):
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "ftp", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("eftpgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/eftpgate.py "
                                                     "--port 2121 --pasv-ports 30000-30099 --allow 192.168.1.60")
        self.assertEqual(self.pi.rules, [("192.168.1.60", "2121"), ("192.168.1.60", "30000:30099")])
        self.assertIn("In EFTP on the Atari, Options > Settings... > Gateway, Through the Gateway:", self.out)

    def test_web(self):
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "eweb", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("webgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/webgate.py "
                                                    "--port 8280 --allow 192.168.1.60")
        self.assertEqual(self.pi.rules, [("192.168.1.60", "8280")])
        self.assertIn("In EWeb on the Atari, Options > Settings... > Gateway, Through the Gateway:", self.out)
        self.assertIn("Address:     192.168.1.50", self.out)
        self.assertIn("Port:        8280", self.out)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/webgate.py"))
        self.assertIn(("usermod", "-a", "-G", "aera-translate", "webgate"), self.pi.cmds)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/translateclient.py"))
        self.assertNotIn(("apt-get", "install", "-y", "-qq", "python3-pil"), self.pi.cmds)  # Pillow there
        self.pi.no_modules = {"PIL"}
        self.run_ag("install", "web")
        self.assertIn(("apt-get", "install", "-y", "-qq", "python3-pil"), self.pi.cmds)
        self.pi.no_modules = set()
        self.run_ag("install", "web", "--allow-local", "-v")
        self.assertEqual(self.execstart("webgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/webgate.py "
                                                    "--port 8280 --allow 192.168.1.60 --allow-local -v")

    def test_web_browser(self):
        self.pi.write("/proc/meminfo", "MemTotal:        3884136 kB\nMemFree: 1 kB\n")
        self.assertEqual(self.run_ag("install", "web", "--browser"), 0, self.err)
        self.assertEqual(self.execstart("webgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/webgate.py "
                                                    "--port 8280 --browser")
        self.assertIn("Environment=DISPLAY=:99", self.unit("webgate"))
        installed = [c for c in self.pi.cmds if c[:2] == ("apt-get", "install")][-1]
        for pkg in ("xvfb", "xdotool"):
            self.assertIn(pkg, installed)
        screen, browser = self.unit("webgate-screen"), self.unit("webgate-browser")
        self.assertIn(":99 -screen 0 1280x3072x24 -nolisten tcp", screen)
        for want in ("--proxy-server=http://127.0.0.1:8281", "--load-extension=/opt/aera-gateway/webgate-ext",
                     "--user-data-dir=/var/lib/webgate/browser", "JoinsNamespaceOf=webgate.service",
                     "User=webgate", "--kiosk", '"--proxy-bypass-list=<-loopback>;127.0.0.1:8281"',
                     '"--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1"', "--disable-quic",
                     "--force-webrtc-ip-handling-policy=disable_non_proxied_udp"):
            self.assertIn(want, browser)
        # its disk kept small (decided 19 Dec 2026): the caches' sizes, a sweep before every start, a nightly restart
        for want in ("--disk-cache-size=268435456", "--media-cache-size=67108864",
                     "ExecStartPre=-/usr/bin/python3 /opt/aera-gateway/webgatecare.py sweep "
                     "--profile /var/lib/webgate/browser --home /var/lib/webgate"):
            self.assertIn(want, browser)
        # a crash loop gives up (5 starts in 5 minutes) instead of filling the disk with a dump a start
        for u in (browser, screen):
            self.assertIn("StartLimitIntervalSec=300\nStartLimitBurst=5\n", u)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/webgatecare.py"))
        care, timer = self.unit("webgate-care"), self.pi.read(ag.unit_path("webgate-care").replace(".service", ".timer"))
        self.assertIn("ExecStart=/usr/bin/python3 /opt/aera-gateway/webgatecare.py daily --port 8280 "
                      "--unit webgate-browser\n", care)
        self.assertIn("OnCalendar=*-*-* 04:30:00", timer)
        self.assertIn(("systemctl", "enable", "--now", "webgate-care.timer"), self.pi.cmds)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/webgate-ext/manifest.json"))
        self.assertIn(("systemctl", "restart", "webgate-browser.service"), self.pi.cmds)
        self.assertIn("the Gateway's browser", self.out)
        # an update keeps it, and a new extension starts afresh
        self.pi.write("/var/lib/webgate/browser/Default/Service Worker/x", "old")
        self.pi.write("/var/lib/webgate/browser/Default/Cookies", "logins")
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("--browser", self.execstart("webgate"))
        self.assertFalse(self.pi.exists("/var/lib/webgate/browser/Default/Service Worker"))
        self.assertTrue(self.pi.exists("/var/lib/webgate/browser/Default/Cookies"))
        # off again, and gone with the service
        self.assertEqual(self.run_ag("install", "web", "--no-browser"), 0, self.err)
        self.assertNotIn("--browser", self.execstart("webgate"))
        self.assertNotIn("DISPLAY", self.unit("webgate"))
        self.assertIsNone(self.unit("webgate-browser"))
        self.assertIsNone(self.unit("webgate-screen"))
        self.assertIsNone(self.unit("webgate-care"))
        self.assertFalse(self.pi.exists(ag.unit_path("webgate-care").replace(".service", ".timer")))
        self.run_ag("install", "web", "--browser")
        self.assertEqual(self.run_ag("remove", "web"), 0, self.err)
        self.assertIsNone(self.unit("webgate-browser"))

    def test_web_browser_snap(self):
        # Ubuntu's Chromium is a snap: snapd starts it only from its user's
        # own systemd, with a home it knows; the rest as on the Pi
        self.pi.write("/proc/meminfo", "MemTotal:        3884136 kB\n")
        self.pi.programs = {"chromium", "Xvfb", "xdotool"}
        self.pi.paths = {"chromium": "/snap/bin/chromium"}
        self.pi.snaps = {"chromium"}
        self.pi.homedirs = "/srv"
        self.assertEqual(self.run_ag("install", "web", "--browser"), 0, self.err)
        useradd = next(c for c in self.pi.cmds if c[0] == "useradd" and c[-1] == "webgate")
        self.assertEqual(useradd[useradd.index("--home-dir") + 1], "/var/lib/webgate")
        self.assertFalse([c for c in self.pi.cmds if c[:2] == ("usermod", "--home")])       # its home was right from the start
        self.assertEqual(self.pi.homedirs, "/srv,/var/lib")             # added to, not replaced
        self.assertIn(("loginctl", "enable-linger", "webgate"), self.pi.cmds)
        self.assertIsNone(self.unit("webgate-browser"))                 # not a system unit
        self.assertIn(":99 -screen 0 1280x3072x24", self.unit("webgate-screen"))
        browser = self.pi.read(ag.Web.SNAP_UNIT)
        common = "/var/lib/webgate/snap/chromium/common"
        for want in ("ExecStart=/snap/bin/chromium --kiosk", "--user-data-dir=%s/browser" % common,
                     "--load-extension=%s/webgate-ext" % common, "--proxy-server=http://127.0.0.1:8281",
                     '"--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1"', "--disable-quic",
                     "Environment=DISPLAY=:99", "WantedBy=default.target"):
            self.assertIn(want, browser)
        self.assertNotIn("User=", browser)
        self.assertTrue(self.pi.exists(common + "/webgate-ext/manifest.json"))
        self.assertIn("--disk-cache-size=268435456", browser)
        self.assertIn("StartLimitIntervalSec=300\nStartLimitBurst=5\n", browser)
        self.assertIn("ExecStartPre=-/usr/bin/python3 /opt/aera-gateway/webgatecare.py sweep --profile "
                      "%s/browser --home /var/lib/webgate" % common, browser)
        self.assertIn("webgatecare.py daily --port 8280 --unit webgate-browser --user webgate\n",
                      self.unit("webgate-care"))
        self.assertIn(("chown", "-R", "webgate:webgate", common + "/webgate-ext"), self.pi.cmds)
        self.assertIn(("systemctl", "--user", "-M", "webgate@", "restart", "webgate-browser.service"), self.pi.cmds)
        self.assertIn("The Gateway's browser (Chromium", self.out)
        # an update: a new extension afresh in the snap's profile; the logins stay
        self.pi.write(common + "/browser/Default/Service Worker/x", "old")
        self.pi.write(common + "/browser/Default/Cookies", "logins")
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertFalse(self.pi.exists(common + "/browser/Default/Service Worker"))
        self.assertTrue(self.pi.exists(common + "/browser/Default/Cookies"))
        # off: its user unit and the lingering go
        self.assertEqual(self.run_ag("install", "web", "--no-browser"), 0, self.err)
        self.assertFalse(self.pi.exists(ag.Web.SNAP_UNIT))
        self.assertIn(("loginctl", "disable-linger", "webgate"), self.pi.cmds)
        self.assertIsNone(self.unit("webgate-screen"))

    def test_web_browser_snap_after_the_pi_way(self):
        # webgate made before 1.18 (its home /home/webgate, a system browser
        # unit): its home moved, with webgate stopped a moment, and the
        # system unit replaced by the user one
        self.pi.write("/proc/meminfo", "MemTotal:        3884136 kB\n")
        self.pi.users.add("webgate")
        self.pi.homes["webgate"] = "/home/webgate"
        self.pi.write(ag.unit_path("webgate-browser"), "[Service]\nExecStart=/usr/bin/chromium\n")
        self.pi.programs = {"chromium-browser", "Xvfb", "xdotool"}
        self.pi.snaps = {"chromium"}
        self.assertEqual(self.run_ag("install", "web", "--browser"), 0, self.err)
        i = self.pi.cmds.index(("usermod", "--home", "/var/lib/webgate", "webgate"))
        self.assertEqual(self.pi.cmds[i - 1][:3], ("systemctl", "stop", "webgate.service"))
        self.assertEqual(self.pi.cmds[i + 1][:3], ("systemctl", "start", "webgate.service"))
        self.assertEqual(self.pi.homedirs, "/var/lib")
        self.assertIsNone(self.unit("webgate-browser"))
        self.assertIn("ExecStart=/snap/bin/chromium", self.pi.read(ag.Web.SNAP_UNIT))

    def test_web_browser_not_a_snap(self):
        # Raspberry Pi OS's chromium-browser is a real one, snap or no snap
        self.pi.write("/proc/meminfo", "MemTotal:        3884136 kB\n")
        self.pi.programs = {"chromium-browser", "Xvfb", "xdotool"}
        self.pi.write("/usr/lib/chromium-browser/chromium-browser", "a program")
        self.pi.snaps = {"chromium"}
        self.assertEqual(self.run_ag("install", "web", "--browser"), 0, self.err)
        self.assertIn("ExecStart=/usr/bin/chromium-browser", self.unit("webgate-browser"))
        self.assertFalse(self.pi.exists(ag.Web.SNAP_UNIT))

    @unittest.skipUnless(os.path.isdir(os.path.join(ag.Web.PENS_SRC, "common")),
                         "needs AERA-Gateway's pens/ (an app's copy of gateway/ has none)")
    def test_web_pens(self):
        self.pi.programs = {"make"}          # no cc yet
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        self.assertIn(("apt-get", "install", "-y", "-qq", "gcc"), self.pi.cmds)
        self.assertIn("Installing gcc, to build aerapens", self.out)
        make = [c for c in self.pi.cmds if c[0] == "make" and os.path.basename(c[3]) == "pens"][-1]
        self.assertEqual(make[-1], "PENS_BUILD=v" + ag.VERSION)
        self.assertFalse(make[3].startswith(os.path.dirname(ag.HERE)))      # never in the copy itself
        self.assertTrue(self.pi.exists("/opt/aera-gateway-pens/aerapens"))
        sock, svc = self.pi.read("/etc/systemd/system/webgate-pens.socket"), self.unit("webgate-pens@")
        for want in ("ListenStream=/run/webgate-pens.sock", "Accept=yes", "SocketUser=webgate", "SocketMode=0600"):
            self.assertIn(want, sock)
        for want in ("ExecStart=/opt/aera-gateway-pens/aerapens", "StandardInput=socket", "DynamicUser=yes",
                     "LimitAS=64M", "LimitCPU=2", "RuntimeMaxSec=5", "PrivateNetwork=yes",
                     "RestrictAddressFamilies=AF_UNIX"):
            self.assertIn(want, svc)
        # the socket before webgate, so that webgate's first look finds aerapens
        cmds = [c for c in self.pi.cmds if c[:2] == ("systemctl", "restart")]
        self.assertLess(cmds.index(("systemctl", "restart", "webgate-pens.socket")),
                        cmds.index(("systemctl", "restart", "webgate.service")))
        self.assertEqual(self.run_ag("remove", "web"), 0, self.err)
        self.assertIsNone(self.pi.read("/etc/systemd/system/webgate-pens.socket"))
        self.assertFalse(self.pi.exists("/opt/aera-gateway-pens"))
        self.assertFalse(any(c[:2] == ("apt-get", "remove") for c in self.pi.cmds))   # gcc stays

    @unittest.skipUnless(os.path.isdir(os.path.join(ag.Web.JSC_SRC, "eweb")),
                         "needs AERA-Gateway's jsc/ (an app's copy of gateway/ has none)")
    def test_web_jsc(self):
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        make = [c for c in self.pi.cmds if c[0] == "make" and os.path.basename(c[3]) == "jsc"][-1]
        self.assertFalse(make[3].startswith(os.path.dirname(ag.HERE)))      # never in the copy itself
        self.assertTrue(self.pi.exists("/opt/aera-gateway-jsc/aerajsc"))
        sock, svc = self.pi.read("/etc/systemd/system/webgate-js.socket"), self.unit("webgate-js@")
        for want in ("ListenStream=/run/webgate-js.sock", "Accept=yes", "SocketUser=webgate", "SocketMode=0600",
                     "MaxConnections=2"):
            self.assertIn(want, sock)
        for want in ("ExecStart=/opt/aera-gateway-jsc/aerajsc", "StandardInput=socket", "DynamicUser=yes",
                     "LimitAS=512M", "RuntimeMaxSec=8", "PrivateNetwork=yes", "RestrictAddressFamilies=AF_UNIX"):
            self.assertIn(want, svc)
        # the socket before webgate, so that webgate's first look finds aerajsc
        cmds = [c for c in self.pi.cmds if c[:2] == ("systemctl", "restart")]
        self.assertLess(cmds.index(("systemctl", "restart", "webgate-js.socket")),
                        cmds.index(("systemctl", "restart", "webgate.service")))
        # built from the same jsc/: kept, not built again; another: built
        self.assertEqual(self.pi.read("/opt/aera-gateway-jsc/SOURCE").strip(), ag.Web().jsc_sum())
        builds = lambda: len([c for c in self.pi.cmds if c[0] == "make" and os.path.basename(c[3]) == "jsc"])
        n = builds()
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        self.assertEqual(builds(), n)
        self.assertTrue(self.pi.exists("/opt/aera-gateway-jsc/aerajsc"))
        self.pi.write("/opt/aera-gateway-jsc/SOURCE", "another\n")
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        self.assertEqual(builds(), n + 1)
        self.assertEqual(self.run_ag("remove", "web"), 0, self.err)
        self.assertIsNone(self.pi.read("/etc/systemd/system/webgate-js.socket"))
        self.assertFalse(self.pi.exists("/opt/aera-gateway-jsc"))

    @unittest.skipUnless(os.path.isdir(os.path.join(ag.Pdf.PDF_SRC, "epdf")),
                         "needs AERA-Gateway's pdf/ (an app's copy of gateway/ has none)")
    def test_pdf(self):
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "epdf", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("pdfgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/pdfgate.py "
                                                    "--port 8380 --allow 192.168.1.60")
        self.assertEqual(self.pi.rules, [("192.168.1.60", "8380")])
        self.assertIn("Address:     192.168.1.50", self.out)
        self.assertIn("Port:        8380", self.out)
        make = [c for c in self.pi.cmds if c[0] == "make" and os.path.basename(c[3]) == "pdf"][-1]
        self.assertFalse(make[3].startswith(os.path.dirname(ag.HERE)))      # never in the copy itself
        for f in ("aerapdf", "pdftext", "pdfedit"):
            self.assertTrue(self.pi.exists("/opt/aera-gateway-pdf/" + f), f)
        self.assertTrue(self.pi.exists("/opt/aera-gateway-pdf/fonts/sans.ttf"))
        # aerapdf's translator may use translategate's local socket
        self.assertIn(("groupadd", "--system", "aera-translate"), self.pi.cmds)
        self.assertIn(("usermod", "-a", "-G", "aera-translate", "pdfgate"), self.pi.cmds)
        with open(os.path.join(ag.Pdf.PDF_SRC, "EPDF")) as f:
            self.assertEqual(self.pi.read("/opt/aera-gateway-pdf/SOURCE"), f.read().strip() + "\n")
        # built from the same pdf/: kept, not built again; another: built
        builds = lambda: len([c for c in self.pi.cmds if c[0] == "make" and os.path.basename(c[3]) == "pdf"])
        n = builds()
        self.assertEqual(self.run_ag("install", "pdf", "-v"), 0, self.err)
        self.assertEqual(builds(), n)
        self.assertIn("--port 8380 --allow 192.168.1.60 -v", self.execstart("pdfgate"))
        self.pi.write("/opt/aera-gateway-pdf/BUILT", "another\n")
        self.assertEqual(self.run_ag("install", "pdf"), 0, self.err)
        self.assertEqual(builds(), n + 1)
        self.assertEqual(self.run_ag("remove", "pdf"), 0, self.err)
        self.assertIsNone(self.unit("pdfgate"))
        self.assertFalse(self.pi.exists("/opt/aera-gateway-pdf"))

    def test_pdf_word(self):
        """install pdf brings LibreOffice and the fonts Word's documents are
        laid out in, and aera-word's two sockets, sandboxed (decided 3 Dec
        2026); --no-word takes them off, kept on update, and --word puts
        them back; remove pdf takes the units, not the packages"""
        self.assertEqual(self.run_ag("install", "pdf"), 0, self.err)
        self.assertEqual(self.run_ag("install", "ftp", "--library", "/srv/library"), 0, self.err)
        apt = [c for c in self.pi.cmds if c[:2] == ("apt-get", "install") and "--no-install-recommends" in c][-1]
        self.assertEqual(apt[-4:], ag.WORD_PACKAGES)
        for name, bg in (("aera-word", False), ("aera-word-bg", True)):
            sock = self.pi.read("/etc/systemd/system/%s.socket" % name)
            self.assertIn("ListenStream=/run/%s.sock\n" % name, sock)
            self.assertIn("SocketGroup=aera-word-users\nSocketMode=0660", sock)
            self.assertIn("RemoveOnStop=yes\n", sock)
            svc = self.pi.read("/etc/systemd/system/%s@.service" % name)
            for want in ("ExecStart=/usr/bin/python3 /opt/aera-gateway/wordconv.py", "DynamicUser=yes",
                         "User=aera-wordconv", "PrivateNetwork=yes", "ProtectSystem=strict", "ProtectHome=yes",
                         "MemoryMax=768M", "RuntimeMaxSec=150"):
                self.assertIn(want + "\n", svc)
            self.assertEqual("Nice=19" in svc, bg)
            self.assertEqual("IOSchedulingClass=idle" in svc, bg)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/wordconv.py"))
        self.assertTrue(self.pi.exists("/opt/aera-gateway/word.py"))
        for user in ("pdfgate", "eftpgate"):
            self.assertIn(("usermod", "-a", "-G", "aera-word-users", user), self.pi.cmds)
        self.assertNotIn("--no-word", self.execstart("pdfgate"))
        # --no-word: the units off, and kept so by an update
        self.assertEqual(self.run_ag("install", "pdf", "--no-word"), 0, self.err)
        self.assertFalse(self.pi.exists("/etc/systemd/system/aera-word.socket"))
        self.assertTrue(self.execstart("pdfgate").endswith(" --no-word"))
        n = len([c for c in self.pi.cmds if c[:2] == ("apt-get", "install")])
        self.assertEqual(self.run_ag("install", "pdf"), 0, self.err)
        self.assertTrue(self.execstart("pdfgate").endswith(" --no-word"))
        self.assertFalse(self.pi.exists("/etc/systemd/system/aera-word.socket"))
        self.assertEqual(len([c for c in self.pi.cmds if c[:2] == ("apt-get", "install")]), n)
        self.assertEqual(self.run_ag("install", "pdf", "--word"), 0, self.err)
        self.assertTrue(self.pi.exists("/etc/systemd/system/aera-word-bg.socket"))
        self.assertNotIn("--no-word", self.execstart("pdfgate"))
        self.assertEqual(self.run_ag("remove", "pdf"), 0, self.err)
        self.assertFalse(self.pi.exists("/etc/systemd/system/aera-word.socket"))
        self.assertFalse(self.pi.exists("/etc/systemd/system/aera-word-bg@.service"))

    @unittest.skipUnless(os.path.isdir(os.path.join(ag.Pdf.PDF_SRC, "epdf")),
                         "needs AERA-Gateway's pdf/ (an app's copy of gateway/ has none)")
    def test_pdf_not_built(self):
        self.pi.broken_build = True
        self.assertEqual(self.run_ag("install", "pdf"), 1)
        self.assertIn("aerapdf didn't build", self.err)
        self.assertIsNone(self.unit("pdfgate"))

    def test_web_browser_needs_memory(self):
        self.pi.write("/proc/meminfo", "MemTotal:         948304 kB\n")
        self.assertEqual(self.run_ag("install", "web", "--browser"), 1)
        self.assertIn("needs a Pi with 2 GB of memory or more; this one has 926 MB", self.err)
        self.assertIsNone(self.unit("webgate"))
        self.assertFalse(any(c[:2] == ("apt-get", "install") for c in self.pi.cmds))
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)        # without it, as before

    def test_translate(self):
        self.assertEqual(self.run_ag("install", "translate", "--allow", "192.168.1.60"), 0, self.err)
        unit = self.unit("translategate")
        self.assertIn("ExecStart=/opt/translategate/venv/bin/python3 /opt/aera-gateway/translategate.py "
                      "--port 8480 --allow 192.168.1.60 --engine argos --local /run/translategate/local.sock\n", unit)
        for want in ("User=translategate", "MemoryMax=1536M", "OOMScoreAdjust=-300", "StateDirectory=translategate",
                     "Group=aera-translate", "RuntimeDirectory=translategate", "RuntimeDirectoryMode=0750", "ProtectSystem=strict", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        venvs = [c for c in self.pi.cmds if c[:3] == ("python3", "-m", "venv")]
        self.assertEqual(len(venvs), 1)
        pip = [c for c in self.pi.cmds if c[0].endswith("/venv/bin/pip")]
        self.assertEqual(pip[-1][3:], ag.Translate.PIP)
        self.assertEqual(self.fetched, [[("de", "en"), ("en", "de")]])            # English and German
        self.assertIn("Address:     192.168.1.50", self.out)
        self.assertIn("Port:        8480", self.out)
        # an update keeps the engine, its models and the settings
        self.assertEqual(self.run_ag("install", "translate", "--port", "8481"), 0, self.err)
        self.assertEqual(len([c for c in self.pi.cmds if c[:3] == ("python3", "-m", "venv")]), 1)
        self.assertEqual(len(self.fetched), 1)
        self.assertIn("--port 8481 --allow 192.168.1.60 --engine argos --local /run/translategate/local.sock\n",
                      self.execstart("translategate") + "\n")
        # another language: only its models
        self.assertEqual(self.run_ag("install", "translate", "--languages", "en,de,he"), 0, self.err)
        self.assertEqual(self.fetched[-1], [("en", "he"), ("he", "en")])       # through English
        # with German there, a plain install again asks for nothing
        n = len(self.fetched)
        self.assertEqual(self.run_ag("install", "translate"), 0, self.err)
        self.assertEqual(len(self.fetched), n)
        # exactly the languages named: Hebrew's models go
        self.assertEqual(self.run_ag("install", "translate", "--languages", "en,de"), 0, self.err)
        self.assertEqual(len(self.fetched), n)
        self.assertFalse(self.pi.exists(ag.Translate.MODELS + "/he_en"))
        self.assertTrue(self.pi.exists(ag.Translate.MODELS + "/de_en"))
        # the languages' job, for the Atari's Languages page
        path = self.pi.read("/etc/systemd/system/translategate-langs.path")
        job = self.pi.read("/etc/systemd/system/translategate-langs.service")
        self.assertIn("PathModified=/var/lib/translategate/request", path)
        for want in ("User=translategate", "ExecStart=/usr/bin/python3 /opt/aera-gateway/translatelangs.py job",
                     "ReadWritePaths=/opt/translategate/models", "ProtectSystem=strict"):
            self.assertIn(want, job)
        self.assertIn(("chown", "-R", "translategate:translategate", "/opt/translategate/models"), self.pi.cmds)
        self.assertIn(("systemctl", "enable", "--now", "translategate-langs.path"), self.pi.cmds)
        self.assertIn(("groupadd", "--system", "aera-translate"), self.pi.cmds)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/translatelangs.py"))
        self.assertTrue(self.pi.exists("/opt/aera-gateway/translate-languages.tsv"))
        self.assertEqual(self.run_ag("remove", "translate"), 0, self.err)
        self.assertIsNone(self.unit("translategate"))
        self.assertIsNone(self.pi.read("/etc/systemd/system/translategate-langs.path"))
        self.assertFalse(self.pi.exists("/opt/translategate"))

    def test_translate_stand_in(self):
        self.assertEqual(self.run_ag("install", "translate", "--engine", "stand-in"), 0, self.err)
        self.assertIn("ExecStart=/usr/bin/python3 /opt/aera-gateway/translategate.py --port 8480 "
                      "--local /run/translategate/local.sock\n",
                      self.unit("translategate"))
        self.assertFalse(any("venv" in " ".join(c) for c in self.pi.cmds if isinstance(c[0], str)))
        self.assertEqual(self.fetched, [])

    def test_translate_needs_memory(self):
        self.pi.write("/proc/meminfo", "MemTotal:        1948304 kB\n")
        self.assertEqual(self.run_ag("install", "translate"), 1)
        self.assertIn("needs a Pi with 4 GB of memory or more; this one has 1902 MB", self.err)
        self.assertIsNone(self.unit("translategate"))
        self.assertEqual(self.run_ag("install", "translate", "--languages", "en"), 2)

    def test_translate_in_the_image(self):
        """the Docker image's build (AERA_GATEWAY_IMAGE=1, decided 6 Dec 2026):
        the engine, but not the languages nor the memory of the computer
        that builds it; those are the first start's, where it runs"""
        self.pi.write("/proc/meminfo", "MemTotal:        1948304 kB\n")
        with unittest.mock.patch.object(ag, "IMAGE", True):
            self.assertEqual(self.run_ag("install", "translate"), 0, self.err)
        self.assertEqual(self.fetched, [])
        self.assertIn("/opt/translategate/venv/bin/python3", self.execstart("translategate"))

    def test_translate_too_many_languages(self):
        self.assertEqual(self.run_ag("install", "translate", "--languages", "en,he,de"), 0, self.err)
        # he 230 + de 287 + ru 336 + es 355 = 1208 MB: more than translatelangs.CAP_MB
        self.assertEqual(self.run_ag("install", "translate", "--languages", "en,he,de,ru,es"), 1)
        self.assertIn("The translation models for de,en,es,he,ru take 1208 MB; 1108 MB fit", self.err)
        self.assertFalse(self.pi.exists(ag.Translate.MODELS + "/ru_en"))
        self.assertTrue(self.pi.exists(ag.Translate.MODELS + "/de_en"))

    def test_translate_needs_64_bits(self):
        self.pi.arch = "armv7l"
        self.assertEqual(self.run_ag("install", "translate"), 1)
        self.assertIn("needs a 64-bit system (CTranslate2 is made for aarch64 and x86_64): uname -m says armv7l",
                      self.err)
        self.assertIn("the 64-bit Raspberry Pi OS", self.err)
        self.assertFalse(any(c[0] == "apt-get" or "venv" in " ".join(c) for c in self.pi.cmds))
        self.assertEqual(self.run_ag("install", "translate", "--engine", "stand-in"), 0, self.err)

    def test_cafile_must_exist(self):
        self.assertEqual(self.run_ag("install", "ftp", "--cafile", "/no/such/ca.pem"), 2)

    def test_port_taken(self):
        self.pi.busy.add("8180")
        self.assertEqual(self.run_ag("install", "dav"), 1)
        self.assertIn("port 8180 is taken by another program", self.err)
        self.assertIsNone(self.unit("ecalgate"))

    def test_unknown(self):
        self.assertEqual(self.run_ag("install", "nosuch"), 2)
        self.assertIn("no such service", self.err)


class ClaudeTest(Base):
    def setUp(self):
        super().setUp()
        self.src = os.path.join(self.root, "atari_claude")
        os.makedirs(os.path.join(self.src, "bridge"))
        os.makedirs(os.path.join(self.src, "pi"))
        for f in ("claude_bridge.py", "backends.py", "atari_text.py", "test_bridge.py"):
            with open(os.path.join(self.src, "bridge", f), "w") as fh:
                fh.write("# %s\n" % f)
        with open(os.path.join(self.src, "bridge", "requirements.txt"), "w") as fh:
            fh.write("pyserial\n")
        with open(os.path.join(self.src, "pi", "claude-st.service"), "w") as fh:
            fh.write("[Service]\nExecStart=/opt/claude-st/venv/bin/python ...\n")
        self.conf = ag.Claude.CONF

    def test_update_keeps_hand_set_options(self):
        """settings set by hand on the unit's line (no installer option for
        them) are kept by an update: pdf's, translate's and radio's"""
        if os.path.isdir(os.path.join(ag.Pdf.PDF_SRC, "epdf")):
            self.assertEqual(self.run_ag("install", "pdf"), 0, self.err)
        self.assertEqual(self.run_ag("install", "translate", "--engine", "stand-in"), 0, self.err)
        self.assertEqual(self.run_ag("install", "radio"), 0, self.err)
        hand = {"pdfgate": " --time 900 --jobs 2 --max-mb 128",
                "translategate": " --workers 3 --time 90",
                "radiogate": " --timeout 30 --jobs 3 --memory-mb 384"}
        for name, more in list(hand.items()):
            text = self.unit(name)
            if text is None:
                del hand[name]
                continue
            line = self.execstart(name)
            self.pi.write(ag.unit_path(name), text.replace(line, line + more))
        self.assertEqual(self.run_ag("update"), 0, self.err)
        for name, more in hand.items():
            for flag, value in zip(more.split()[::2], more.split()[1::2]):
                self.assertIn("%s %s" % (flag, value), self.execstart(name), name)
        # and a plain install writes none of them
        self.assertNotIn("--timeout", self.execstart("radiogate").replace("--timeout 30", ""))

    def test_video(self):
        """EVideo's videogate (decided 5 Dec 2026, port 8780): aeravid built here,
        ffmpeg, yt-dlp's standalone build and Deno fetched against their
        makers' sums, and a daily timer keeping them current as a user of its
        own; an update keeps all of it; remove takes it all"""
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "evideo", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("videogate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/videogate.py "
                                                      "--port 8780 --allow 192.168.1.60 --aeravid /opt/videogate/bin/aeravid")
        unit = self.unit("videogate")
        for want in ("User=videogate", "StateDirectory=videogate", "IPAccounting=yes", "Environment=HOME=/var/lib/videogate",
                     "Environment=PATH=/opt/videogate/bin:", "MemoryMax=1024M", "ProtectSystem=strict",
                     "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        self.assertEqual(self.pi.rules, [("192.168.1.60", "8780")])
        self.assertIn(("apt-get", "install", "-y", "-qq", "ffmpeg"), self.pi.cmds)
        self.assertIn("Installing ffmpeg, for the videos", self.out)
        self.assertIn("Port:        8780", self.out)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/videogate.py"))
        for f in ("aeravid", "yt-dlp", "deno"):
            self.assertTrue(self.pi.exists("/opt/videogate/bin/" + f), f)
        self.assertEqual(self.downloads, [
            (ag.Video.YTDLP + "yt-dlp_linux_aarch64", ag.Video.YTDLP + "SHA2-256SUMS", "yt-dlp_linux_aarch64"),
            (ag.Video.DENO + "deno-aarch64-unknown-linux-gnu.zip",
             ag.Video.DENO + "deno-aarch64-unknown-linux-gnu.zip.sha256sum", "deno-aarch64-unknown-linux-gnu.zip")])
        self.assertFalse(self.pi.exists("/opt/videogate/bin/deno.zip"))
        builds = [c for c in self.pi.cmds if c[0] == "cc"]
        self.assertEqual(len(builds), 1)
        # the daily update: as videogate-update, which may write the tools' folder and nothing else
        self.assertIn(("useradd", "--system", "--no-create-home", "--home-dir", "/nonexistent", "--shell",
                       "/usr/sbin/nologin", "videogate-update"), self.pi.cmds)
        svc = self.pi.read("/etc/systemd/system/videogate-update.service")
        for want in ("User=videogate-update", "ReadWritePaths=/opt/videogate/bin", "ProtectSystem=strict",
                     "NoNewPrivileges=yes", "/opt/videogate/bin/yt-dlp -U", "/opt/videogate/bin/deno upgrade"):
            self.assertIn(want, svc)
        timer = self.pi.read("/etc/systemd/system/videogate-update.timer")
        self.assertIn("OnCalendar=daily\n", timer)
        self.assertIn(("systemctl", "enable", "--now", "videogate-update.timer"), self.pi.cmds)
        # and the tools made current at once, in the background, at every install and update
        self.assertIn(("systemctl", "start", "--no-block", "videogate-update.service"), self.pi.cmds)
        self.assertIn(("chown", "videogate-update", self.pi.path("/opt/videogate/bin")), self.pi.cmds)
        # an update: the settings, the tools and aeravid kept (no fetch, no build)
        self.assertEqual(self.run_ag("install", "video", "--allow-local"), 0, self.err)
        self.assertIn("--port 8780 --allow 192.168.1.60 --allow-local --aeravid", self.execstart("videogate"))
        self.assertEqual(len(self.downloads), 2)
        self.assertEqual(len([c for c in self.pi.cmds if c[0] == "cc"]), 1)
        # an update writes the unit again: its own lines once, whatever else is carried
        self.pi.write(ag.unit_path("videogate"), self.unit("videogate").replace(
            "Restart=always", "Environment=HTTPS_PROXY=http://192.168.1.2:3128\nRestart=always"))
        self.assertEqual(self.run_ag("install", "video"), 0, self.err)
        self.assertEqual(self.run_ag("install", "video"), 0, self.err)
        for line in ("Environment=HOME=/var/lib/videogate", "Environment=HTTPS_PROXY=http://192.168.1.2:3128"):
            self.assertEqual(self.unit("videogate").splitlines().count(line), 1, self.unit("videogate"))
        # remove: the service, the timer, the tools and their user
        self.assertEqual(self.run_ag("remove", "video"), 0, self.err)
        self.assertIsNone(self.unit("videogate"))
        self.assertFalse(self.pi.exists("/etc/systemd/system/videogate-update.timer"))
        self.assertFalse(self.pi.exists("/opt/videogate"))
        self.assertIn(("userdel", "videogate-update"), self.pi.cmds)

    def test_backup(self):
        """EBackup's backupgate (decided 8 Dec 2026, port 8980): the store at
        /var/lib/backupgate or --store, its own and the only folder written;
        an update keeps it; remove keeps the backups"""
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "ebackup", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("backupgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/backupgate.py "
                                                       "--port 8980 --store /var/lib/backupgate --allow 192.168.1.60")
        unit = self.unit("backupgate")
        for want in ("User=backupgate", "ReadWritePaths=/var/lib/backupgate", "ProtectSystem=strict",
                     "ProtectHome=yes", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        self.assertTrue(os.path.isdir(self.pi.path("/var/lib/backupgate")))
        self.assertEqual(os.listdir(self.pi.path("/var/lib/backupgate")), [])       # (the link test cleaned up)
        self.assertIn(("chown", "backupgate:backupgate", self.pi.path("/var/lib/backupgate")), self.pi.cmds)
        self.assertIn("ext4", self.out)
        self.assertIn("http://", self.out)
        # a USB disk's folder; an update keeps it, and a reserve set by hand
        self.assertEqual(self.run_ag("install", "backup", "--store", "/mnt/disk/backups/"), 0, self.err)
        self.pi.write(ag.unit_path("backupgate"), self.unit("backupgate").replace(
            "--store /mnt/disk/backups", "--store /mnt/disk/backups --reserve 4096"))
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.assertEqual(self.execstart("backupgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/backupgate.py "
                                                       "--port 8980 --store /mnt/disk/backups --allow 192.168.1.60 "
                                                       "--reserve 4096")
        self.assertIn("ReadWritePaths=/mnt/disk/backups\n", self.unit("backupgate"))
        # in a home folder: the homes read-only, the store writable
        self.assertEqual(self.run_ag("install", "backup", "--store", "/home/pi/backups"), 0, self.err)
        self.assertIn("ProtectHome=read-only", self.unit("backupgate"))
        self.assertIn("ReadWritePaths=/home/pi/backups", self.unit("backupgate"))
        # remove: the service goes, the backups stay
        self.pi.write("/home/pi/backups/ST/Docs/MANIFEST", "EBACKUP 1\n")
        self.assertEqual(self.run_ag("remove", "backup"), 0, self.err)
        self.assertIsNone(self.unit("backupgate"))
        self.assertTrue(self.pi.exists("/home/pi/backups/ST/Docs/MANIFEST"))
        self.assertIn("kept", self.out)

    def test_net(self):
        """netgate (decided 16 Dec 2026): port 8799 UDP and TCP, the firewall
        opened for both; its runs in its StateDirectory, kept by an update
        and a remove"""
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "nettest", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("netgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/netgate.py "
                                                    "--port 8799 --allow 192.168.1.60")
        unit = self.unit("netgate")
        for want in ("User=netgate", "StateDirectory=netgate", "IPAccounting=yes", "ProtectSystem=strict",
                     "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        for proto in ("tcp", "udp"):
            self.assertIn(("ufw", "allow", "from", "192.168.1.60", "to", "any", "port", "8799", "proto", proto),
                          self.pi.cmds)
        for f in ("netgate.py", "netbench.py"):
            self.assertTrue(self.pi.exists("/opt/aera-gateway/" + f), f)
        self.assertIn("NETTEST", self.out)
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("--port 8799 --allow 192.168.1.60", self.execstart("netgate"))
        self.assertEqual(self.run_ag("remove", "net"), 0, self.err)
        self.assertIsNone(self.unit("netgate"))
        self.assertIn("kept", self.out)

    def test_backup_store_refused(self):
        """a store without hard links (FAT, exFAT, APFS) is refused before
        anything changes, saying ext4; nor a system folder"""
        with unittest.mock.patch.object(ag.os, "link", side_effect=OSError(1, "Operation not permitted")):
            self.assertEqual(self.run_ag("install", "backup", "--store", "/media/usb/backups"), 1)
        self.assertIn("ext4", self.err)
        self.assertIsNone(self.unit("backupgate"))
        self.assertNotIn(("useradd", "--system", "--no-create-home", "--shell", "/usr/sbin/nologin", "backupgate"),
                         self.pi.cmds)
        self.assertEqual(os.listdir(self.pi.path("/media/usb/backups")), [])
        for bad in ("/etc/backups", "/", "/mnt/my disk"):
            self.assertEqual(self.run_ag("install", "backup", "--store", bad), 2, bad)
            self.assertIsNone(self.unit("backupgate"))

    def test_backup_store_behind_a_closed_home(self):
        """a store in a home folder closed to others (Raspberry Pi OS bookworm's
        are 700): refused before anything changes, saying how to go on; opened
        (o+x), taken (a tester's report, 14 Dec 2026)"""
        os.makedirs(self.pi.path("/home/pi"))
        os.chmod(self.pi.path("/home/pi"), 0o700)
        self.assertEqual(self.run_ag("install", "backup", "--store", "/home/pi/AtariBackup"), 1)
        self.assertIn("backupgate can't reach /home/pi/AtariBackup: /home/pi is closed to other users", self.err)
        self.assertIn("sudo chmod o+x /home/pi", self.err)
        self.assertIsNone(self.unit("backupgate"))
        self.assertFalse(os.path.exists(self.pi.path("/home/pi/AtariBackup")))
        os.chmod(self.pi.path("/home/pi"), 0o701)
        self.assertEqual(self.run_ag("install", "backup", "--store", "/home/pi/AtariBackup"), 0, self.err)
        self.assertIn("ReadWritePaths=/home/pi/AtariBackup", self.unit("backupgate"))

    def test_video_32_bit(self):
        """a 32-bit Pi: yt-dlp's armv7l build, and no Deno (there is none for it), said so"""
        self.pi.arch = "armv7l"
        self.assertEqual(self.run_ag("install", "video"), 0, self.err)
        self.assertEqual([d[2] for d in self.downloads], ["yt-dlp_linux_armv7l"])
        self.assertIn("No Deno for this Pi's 32-bit system", self.out)
        self.assertIn("[ ! -x /opt/videogate/bin/deno ] ||",
                      self.pi.read("/etc/systemd/system/videogate-update.service"))

    def test_video_download_checked(self):
        """a build is taken only when its SHA-256 is its maker's (a .sha256sum
        or a SUMS list), else nothing is written"""
        import hashlib as h
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        with open(os.path.join(d, "yt-dlp_linux_aarch64"), "wb") as f:
            f.write(b"the build")
        good = h.sha256(b"the build").hexdigest()
        with open(os.path.join(d, "SUMS"), "w") as f:
            f.write("%s  yt-dlp_linux\n%s  yt-dlp_linux_aarch64\n" % ("0" * 64, good))
        with open(os.path.join(d, "one.sha256sum"), "w") as f:
            f.write(good + "\n")
        with open(os.path.join(d, "bad"), "w") as f:
            f.write("%s  yt-dlp_linux_aarch64\n" % ("1" * 64))
        url = "file://" + os.path.join(d, "yt-dlp_linux_aarch64")
        unittest.mock.patch.stopall()                      # (the real download, with file: URLs)
        out = os.path.join(d, "out")
        v = ag.Video()
        v.download(url, "file://" + os.path.join(d, "SUMS"), "yt-dlp_linux_aarch64", out)
        with open(out, "rb") as f:
            self.assertEqual(f.read(), b"the build")
        os.remove(out)
        v.download(url, "file://" + os.path.join(d, "one.sha256sum"), "yt-dlp_linux_aarch64", out)
        self.assertTrue(os.path.exists(out))
        os.remove(out)
        with self.assertRaises(ag.Failed):
            v.download(url, "file://" + os.path.join(d, "bad"), "yt-dlp_linux_aarch64", out)
        with self.assertRaises(ag.Failed):
            v.download(url, "file://" + os.path.join(d, "SUMS"), "yt-dlp_linux_armv7l", out)
        self.assertFalse(os.path.exists(out))
        # no network, a refused certificate: a failure of the install, said so, not a traceback
        with self.assertRaises(ag.Failed) as e:
            v.download(url, "file://" + os.path.join(d, "nowhere"), "yt-dlp_linux_aarch64", out)
        self.assertIn("Couldn't download", str(e.exception))
        self.assertFalse(os.path.exists(out))

    def test_radio(self):
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "eplay", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("radiogate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/radiogate.py "
                                                      "--port 8580 --allow 192.168.1.60")
        unit = self.unit("radiogate")
        for want in ("User=radiogate", "MemoryMax=768M", "ProtectSystem=strict", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        self.assertEqual(self.pi.rules, [("192.168.1.60", "8580")])
        self.assertIn(("apt-get", "install", "-y", "-qq", "ffmpeg"), self.pi.cmds)
        self.assertIn("Port:        8580", self.out)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/radiogate.py"))
        # settings kept, one changed
        self.assertEqual(self.run_ag("install", "radio", "--allow-local"), 0, self.err)
        self.assertEqual(self.execstart("radiogate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/radiogate.py "
                                                      "--port 8580 --allow 192.168.1.60 --allow-local")
        self.assertEqual(self.run_ag("remove", "radio"), 0, self.err)
        self.assertIsNone(self.unit("radiogate"))

    def test_update(self):
        """EUpdate's updategate (decided 29 Nov 2026): GitHub for an ST, on 8680"""
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "eupdate", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.execstart("updategate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/updategate.py "
                                                       "--port 8680 --allow 192.168.1.60")
        unit = self.unit("updategate")
        for want in ("User=updategate", "ProtectSystem=strict", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        self.assertEqual(self.pi.rules, [("192.168.1.60", "8680")])
        self.assertIn("Port:        8680", self.out)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/updategate.py"))
        # settings kept, one added
        self.assertEqual(self.run_ag("install", "update", "--host", "github.example.com"), 0, self.err)
        self.assertEqual(self.execstart("updategate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/updategate.py "
                                                       "--port 8680 --allow 192.168.1.60 --host github.example.com")
        self.assertEqual(self.run_ag("remove", "update"), 0, self.err)
        self.assertIsNone(self.unit("updategate"))

    def test_spotify_left_by_1_62_goes(self):
        """a Pi on 1.61 or 1.62 with spotify: an update takes it all away
        (Spotify removed, decided 28 Nov 2026); the others stay"""
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "radio", "--allow", "192.168.1.60"), 0, self.err)
        self.pi.write(ag.unit_path("spotgate"), "[Service]\nUser=spotgate\nExecStart=/usr/bin/python3 "
                      "/opt/aera-gateway/spotgate.py --port 8581 --allow 192.168.1.60 --allow 192.168.1.61\n")
        self.pi.write(ag.unit_path("spotgate-player"), "[Service]\nUser=spotgate\n"
                      "ExecStart=/opt/spotgate/go-librespot --config_dir /var/lib/spotgate\n")
        self.pi.write("/opt/spotgate/go-librespot", b"\x7fELF", 0o755)
        self.pi.write("/var/lib/spotgate/state.json", "signed in", 0o600)
        self.pi.write("/run/aera/spotify.pcm", "")
        self.pi.users.add("spotgate")
        self.pi.active |= {"spotgate", "spotgate-player"}
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIsNone(self.unit("spotgate"))
        self.assertIsNone(self.unit("spotgate-player"))
        for gone in ("/opt/spotgate", "/var/lib/spotgate", "/run/aera"):
            self.assertFalse(self.pi.exists(gone), gone)
        self.assertNotIn("spotgate", self.pi.active)
        self.assertIn(("userdel", "spotgate"), self.pi.cmds)
        for who in ("192.168.1.60", "192.168.1.61"):
            self.assertIn(("ufw", "delete", "allow", "from", who, "to", "any", "port", "8581", "proto", "tcp"),
                          self.pi.cmds)
        self.assertIn("spotgate removed", self.out)
        self.assertIn("radiogate.py --port 8580 --allow 192.168.1.60", self.execstart("radiogate"))
        # once only
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertNotIn("spotgate", self.out)

    def test_dash_admin(self):
        """--password: the admin pages, their password hashed, the Pi's own
        certificate, dashadmin's job; an update keeps them; --no-admin and
        remove take them away"""
        import importlib.util
        spec = importlib.util.spec_from_file_location("dashadmin", os.path.join(ag.HERE, "dashadmin.py"))
        dashadmin = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(dashadmin)
        self.pi.ufw = True
        self.pi.programs.add("openssl")
        self.pi.stdin = ["tea at four"]
        self.assertEqual(self.run_ag("install", "dash", "--password"), 0, self.err)
        self.assertEqual(self.execstart("dashgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/dashgate.py "
                                                     "--port 8888 --admin-port 8889")
        unit = self.unit("dashgate")
        for want in ("StateDirectory=dashgate", "StateDirectoryMode=0700", "User=dashgate", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        stored = self.pi.read("/etc/aera-gateway/dash-admin")
        self.assertTrue(dashadmin.check_password("tea at four", stored))
        self.assertNotIn("tea at four", stored + self.out + self.err + unit)
        self.assertEqual(os.stat(self.pi.path("/etc/aera-gateway/dash-admin")).st_mode & 0o777, 0o640)
        self.assertIn(("chown", "root:dashgate", "/etc/aera-gateway/dash-admin"), self.pi.cmds)
        ssl = [c for c in self.pi.cmds if c[0] == "openssl"]
        self.assertEqual(len(ssl), 1)
        self.assertIn("subjectAltName=DNS:aera-gateway,DNS:aera-gateway.local,IP:192.168.1.50,IP:fd00::10", ssl[0])
        self.assertTrue(self.pi.exists("/var/lib/dashgate/admin.crt"))
        self.assertIn(("chmod", "600", self.pi.path("/var/lib/dashgate/admin.key")), self.pi.cmds)
        self.assertIn(("chown", "root:dashgate", self.pi.path("/var/lib/dashgate-admin")), self.pi.cmds)
        path = self.pi.read("/etc/systemd/system/dashgate-admin.path")
        self.assertIn("PathExists=/var/lib/dashgate/admin/request.json", path)
        self.assertIn("ExecStart=/usr/bin/python3 /opt/aera-gateway/dashadmin.py run",
                      self.pi.read("/etc/systemd/system/dashgate-admin.service"))
        self.assertIn(("systemctl", "enable", "--now", "dashgate-admin.path"), self.pi.cmds)
        self.assertTrue(self.pi.exists("/opt/aera-gateway/dashadmin.py"))
        self.assertEqual(self.pi.rules, [(n, p) for p in ("8888", "8889") for n in ag.HOME_NETS])
        self.assertIn("https://192.168.1.50:8889/", self.out)
        # an update keeps the password, the certificate and the port
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("--admin-port 8889", self.execstart("dashgate"))
        self.assertEqual(self.pi.read("/etc/aera-gateway/dash-admin"), stored)
        self.assertEqual(len([c for c in self.pi.cmds if c[0] == "openssl"]), 1)
        # a new password
        self.pi.stdin = ["scones and jam"]
        self.assertEqual(self.run_ag("install", "dash", "--password"), 0, self.err)
        self.assertTrue(dashadmin.check_password("scones and jam", self.pi.read("/etc/aera-gateway/dash-admin")))
        # off again
        self.assertEqual(self.run_ag("install", "dash", "--no-admin"), 0, self.err)
        self.assertNotIn("--admin-port", self.execstart("dashgate"))
        for gone in ("/etc/aera-gateway/dash-admin", "/etc/systemd/system/dashgate-admin.path",
                     "/etc/systemd/system/dashgate-admin.service", "/var/lib/dashgate-admin"):
            self.assertFalse(self.pi.exists(gone), gone)
        # on, and removed
        self.pi.stdin = ["tea at four"]
        self.assertEqual(self.run_ag("install", "dash", "--password"), 0, self.err)
        self.assertEqual(self.run_ag("remove", "dash"), 0, self.err)
        for gone in ("/etc/aera-gateway/dash-admin", "/etc/systemd/system/dashgate-admin.path", "/var/lib/dashgate",
                     "/var/lib/dashgate-admin"):
            self.assertFalse(self.pi.exists(gone), gone)

    def test_dash_admin_password_refused(self):
        self.pi.programs.add("openssl")
        self.pi.stdin = ["short"]
        self.assertEqual(self.run_ag("install", "dash", "--password"), 1)
        self.assertIn("8 characters", self.err)
        self.assertIsNone(self.unit("dashgate"))
        self.pi.answers = ["tea at four", "tea at five"]          # (at a terminal: asked twice)
        self.assertEqual(self.run_ag("install", "dash", "--password"), 1)
        self.assertIn("differ", self.err)
        self.assertFalse(self.pi.exists("/etc/aera-gateway/dash-admin"))
        # the port alone, with no password yet
        self.assertEqual(self.run_ag("install", "dash", "--admin-port", "8889"), 1)
        self.assertIn("need a password", self.err)
        self.assertEqual(self.run_ag("install", "dash", "--password", "--no-admin"), 2)

    def test_dash(self):
        self.pi.ufw = True
        self.assertEqual(self.run_ag("install", "dashboard"), 0, self.err)
        self.assertEqual(self.execstart("dashgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/dashgate.py "
                                                     "--port 8888")
        unit = self.unit("dashgate")
        for want in ("User=dashgate", "RuntimeDirectory=aera-dash", "RuntimeDirectoryMode=0755",
                     "ProtectSystem=strict", "NoNewPrivileges=yes"):
            self.assertIn(want, unit)
        self.assertNotIn("CAP_NET_BIND_SERVICE", unit)
        self.assertEqual(self.pi.rules, [(n, "8888") for n in ag.HOME_NETS])
        self.assertIn(":8888/", self.out)
        self.assertEqual(self.pi.read("/opt/aera-gateway/VERSION"), ag.VERSION + "\n")
        # settings kept, one changed
        self.assertEqual(self.run_ag("install", "dash", "--allow", "192.168.1.60"), 0, self.err)
        self.assertEqual(self.run_ag("install", "dash", "-v"), 0, self.err)
        self.assertEqual(self.execstart("dashgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/dashgate.py "
                                                     "--port 8888 --allow 192.168.1.60 -v")
        self.assertEqual(self.run_ag("remove", "dash"), 0, self.err)
        self.assertIsNone(self.unit("dashgate"))

    def test_install_all(self):
        rc = self.run_ag("install", "all", "--allow", "192.168.1.60", "--from", self.src,
                         "--mail", "imap.mail.me.com", "smtp.mail.me.com:587")
        self.assertEqual(rc, 0, self.err)
        for name in ("emailgate", "ecalgate", "eftpgate", "webgate"):
            self.assertIn("--allow 192.168.1.60", self.execstart(name), name)
        self.assertIn("imap.mail.me.com smtp.mail.me.com:587", self.execstart("emailgate"))
        self.assertIn("--tcp 0.0.0.0:2323 --allow 192.168.1.60", self.pi.read(self.conf))
        # the dashboard: for the Mac or PC, so the home network, not the Atari's --allow
        self.assertEqual(self.execstart("dashgate"), "ExecStart=/usr/bin/python3 /opt/aera-gateway/dashgate.py "
                                                     "--port 8888")
        self.assertIn("Installed: mail, dav, ftp, web, %stranslate, radio, update, video, backup, net, dash, claude" %
                      ("pdf, " if os.path.isdir(os.path.join(ag.Pdf.PDF_SRC, "epdf")) else ""), self.out)
        # again, without --mail or --allow: everything kept as it is
        self.assertEqual(self.run_ag("install", "all", "--from", self.src), 0, self.err)
        self.assertIn("--allow 192.168.1.60", self.execstart("ecalgate"))
        self.assertIn("imap.mail.me.com", self.execstart("emailgate"))
        self.assertIn("--allow 192.168.1.60", self.pi.read(self.conf))

    def test_install_all_small_pi(self):
        # install all leaves translate out on a Pi too small for its engine, and installs the others
        self.pi.write("/proc/meminfo", "MemTotal:        1948304 kB\n")
        self.assertEqual(self.run_ag("install", "all", "--allow", "192.168.1.60", "--from", self.src), 0, self.err)
        self.assertIn("Installed: dav, ftp, web, %sradio, update, video, backup, net, dash, claude" %
                      ("pdf, " if os.path.isdir(os.path.join(ag.Pdf.PDF_SRC, "epdf")) else ""), self.out)
        self.assertIn("translate (its engine needs a Pi with 4 GB of memory or more; this one has 1902 MB)", self.out)
        self.assertIsNone(self.unit("translategate"))

    def on_cable(self):
        """a Gateway set up for ClaudeST's serial cable, before ClaudeST 2.3"""
        self.pi.write(self.conf, "CLAUDE_ST_ARGS=--backend claudeai --serial /dev/ttyUSB0 --baud 19200\n"
                      "CLAUDE_SESSION_KEY=sk-old\n", 0o640)
        self.pi.write(ag.unit_path("claude-st"), "[Service]\nExecStart=/opt/claude-st/venv/bin/python old\n")
        self.pi.write("/opt/claude-st/bridge/claude_bridge.py", "# the old bridge, with its serial link\n")

    def test_a_serial_cable_left_as_it_is(self):
        """the serial cable went with ClaudeST 2.3 (decided 9 Nov 2026): a
        Gateway on one keeps its old bridge, working with the old ClaudeST,
        and is told once how to move; nothing fails"""
        self.on_cable()
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("serial cable isn't supported any more", self.out)
        self.assertIn("sudo aera-gateway install claude --network --atari ATARI_IP", self.out)
        self.assertEqual(self.pi.read("/opt/claude-st/bridge/claude_bridge.py"),
                         "# the old bridge, with its serial link\n")
        self.assertIn("--serial /dev/ttyUSB0", self.pi.read(self.conf))
        self.assertEqual(self.run_ag("install", "all", "--allow", "192.168.1.60", "--from", self.src), 0, self.err)
        self.assertIn("claude (left on its serial cable", self.out)
        self.assertIn("--serial /dev/ttyUSB0", self.pi.read(self.conf))
        # install without --network: the same words, nothing changed
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src), 1)
        self.assertIn("serial cable isn't supported any more", self.err)
        # and to the network: the new bridge, the key kept
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--network", "--atari",
                                     "192.168.1.60"), 0, self.err)
        self.assertIn("CLAUDE_ST_ARGS=--backend claudeai --tcp 0.0.0.0:2323 --allow 192.168.1.60\n",
                      self.pi.read(self.conf))
        self.assertIn("CLAUDE_SESSION_KEY=sk-old\n", self.pi.read(self.conf))
        self.assertEqual(self.pi.read("/opt/claude-st/bridge/claude_bridge.py"), "# claude_bridge.py\n")

    def test_a_venv_without_its_pip_is_made_afresh(self):
        """a venv left half-built (ensurepip failed on a damaged Python, so
        no pip) is made again by the next install; a whole one is kept"""
        argv = ("install", "claude", "--from", self.src, "--network", "--atari", "192.168.1.60")
        venvs = lambda: len([c for c in self.pi.cmds if c[:3] == ("python3", "-m", "venv")])
        self.assertEqual(self.run_ag(*argv), 0, self.err)
        self.assertEqual(venvs(), 1)
        self.assertEqual(self.run_ag(*argv), 0, self.err)
        self.assertEqual(venvs(), 1)            # whole: kept
        self.pi.remove("/opt/claude-st/venv/bin/pip")
        self.assertEqual(self.run_ag(*argv), 0, self.err)
        self.assertEqual(venvs(), 2)            # no pip: made afresh
        self.assertTrue(self.pi.exists("/opt/claude-st/venv/bin/pip"))

    def test_a_missing_program_says_so(self):
        with self.assertRaises(ag.Failed) as e:
            ag.Pi().run("/no/such/venv/bin/pip", "install", "-q", "pip", out="hide")
        self.assertIn("/no/such/venv/bin/pip install -q pip failed (not found)", str(e.exception))
        with self.assertRaises(ag.Failed) as e:
            ag.Pi().run("false", out="hide")
        self.assertIn("false failed (exit status 1)", str(e.exception))

    def test_serial_refused(self):
        for argv in (["--serial", "/dev/ttyUSB0"], ["--port", "auto"], ["--baud", "9600"]):
            self.assertEqual(self.run_ag("install", "claude", "--from", self.src, *argv), 2, argv)
            self.assertIn("serial cable isn't supported any more", self.err)
        self.assertFalse(any(c[0] == "apt-get" for c in self.pi.cmds))

    def test_install_all_without_mail_and_a_failure(self):
        self.pi.busy.add("2121")             # ftp's port is taken
        rc = self.run_ag("install", "all", "--allow", "192.168.1.60", "--from", self.src)
        self.assertEqual(rc, 1)
        self.assertIn("Not installed: mail (name your provider's servers", self.out)
        self.assertIn("Didn't install: ftp", self.err)
        self.assertIsNone(self.unit("emailgate"))
        self.assertIsNotNone(self.unit("webgate"))          # the others went on
        self.assertIsNotNone(self.unit("claude-st"))
        self.assertEqual(self.run_ag("install", "all", "--mail", "imap.example"), 2)

    def test_a_bridge_that_doesnt_answer_puts_the_one_before_back(self):
        """an update whose bridge doesn't answer: the bridge before comes
        back and runs again, as a gateway's does, and the update says so"""
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--atari", "192.168.1.60",
                                     "--backend", "demo"), 0, self.err)
        before = self.pi.read("/opt/claude-st/bridge/claude_bridge.py")
        with open(os.path.join(self.src, "bridge", "claude_bridge.py"), "w") as fh:
            fh.write("# BROKEN\n")
        rc = self.run_ag("install", "claude", "--from", self.src)
        self.assertNotEqual(rc, 0)
        self.assertIn("claude-st didn't start", self.err)
        self.assertIn("The bridge before is running again.", self.err)
        self.assertEqual(self.pi.read("/opt/claude-st/bridge/claude_bridge.py"), before)
        self.assertFalse(self.pi.exists("/opt/claude-st/bridge.old"))
        self.assertIn("claude-st", self.pi.active)
        # and one that answers replaces it, leaving nothing aside
        with open(os.path.join(self.src, "bridge", "claude_bridge.py"), "w") as fh:
            fh.write("# claude_bridge.py, newer\n")
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src), 0, self.err)
        self.assertEqual(self.pi.read("/opt/claude-st/bridge/claude_bridge.py"), "# claude_bridge.py, newer\n")
        self.assertFalse(self.pi.exists("/opt/claude-st/bridge.old"))

    def test_a_first_bridge_that_doesnt_answer_says_so(self):
        with open(os.path.join(self.src, "bridge", "claude_bridge.py"), "w") as fh:
            fh.write("# BROKEN\n")
        rc = self.run_ag("install", "claude", "--from", self.src, "--atari", "192.168.1.60", "--backend", "demo")
        self.assertNotEqual(rc, 0)
        self.assertIn("claude-st didn't start (it isn't listening on port 2323)", self.err)
        self.assertNotIn("before", self.err)

    def test_network(self):
        rc = self.run_ag("install", "claude", "--from", self.src, "--network", "--atari", "192.168.1.60",
                         "--backend", "demo")
        self.assertEqual(rc, 0, self.err)
        # as pi/install.sh left it: the defaults, CLAUDE_ST_ARGS moved to the end
        self.assertEqual(self.pi.read(self.conf), ag.Claude.DEFAULT_CONF.replace(
            "CLAUDE_ST_ARGS=--backend claudeai --tcp 0.0.0.0:2323\n", "") +
            "CLAUDE_ST_ARGS=--backend demo --tcp 0.0.0.0:2323 --allow 192.168.1.60\n")
        self.assertEqual(os.stat(self.pi.path(self.conf)).st_mode & 0o777, 0o640)
        self.assertIn(("chown", "root:claude-st", self.conf), self.pi.cmds)
        self.assertEqual(sorted(os.listdir(self.pi.path("/opt/claude-st/bridge"))),
                         ["atari_text.py", "backends.py", "claude_bridge.py", "requirements.txt"])
        self.assertEqual(self.unit("claude-st"), "[Service]\nExecStart=/opt/claude-st/venv/bin/python ...\n")
        self.assertNotIn(("usermod", "-aG", "dialout", "claude-st"), self.pi.cmds)
        self.assertIn(("useradd", "--system", "--home-dir", "/var/lib/claude-st", "--shell", "/usr/sbin/nologin",
                       "claude-st"), self.pi.cmds)
        self.assertIn("Options > Settings... > Gateway:  192.168.1.50, port 2323", self.out)

        # again: what isn't given stays
        self.run_ag("install", "claude", "--from", self.src, "--listen-port", "2424")
        self.assertTrue(self.pi.read(self.conf).endswith(
            "CLAUDE_ST_ARGS=--backend demo --tcp 0.0.0.0:2424 --allow 192.168.1.60\n"))
        self.run_ag("install", "claude", "--from", self.src, "--atari", "any")
        self.assertTrue(self.pi.read(self.conf).endswith("CLAUDE_ST_ARGS=--backend demo --tcp 0.0.0.0:2424\n"))
        self.run_ag("install", "claude", "--from", self.src)
        self.assertTrue(self.pi.read(self.conf).endswith("CLAUDE_ST_ARGS=--backend demo --tcp 0.0.0.0:2424\n"))

    def test_from_this_copy(self):
        """without --from: the bridge that comes with AERA-Gateway (claude-st/,
        moved from ClaudeST), never a download"""
        rc = self.run_ag("install", "claude", "--network", "--atari", "192.168.1.60", "--backend", "demo")
        self.assertEqual(rc, 0, self.err)
        here = os.path.join(ag.HERE, "claude-st")
        got = sorted(os.listdir(self.pi.path("/opt/claude-st/bridge")))
        self.assertEqual(got, ["atari_text.py", "backends.py", "claude_bridge.py", "requirements.txt"])
        for f in got:
            with open(os.path.join(here, "bridge", f), "rb") as a, open(self.pi.path("/opt/claude-st/bridge/" + f),
                                                                         "rb") as b:
                self.assertEqual(a.read(), b.read(), f)
        with open(os.path.join(here, "claude-st.service")) as fh:
            self.assertEqual(self.unit("claude-st"), fh.read())
        self.assertTrue(self.pi.read("/opt/claude-st/SOURCE").startswith("AERA-Gateway %s (ClaudeST " % ag.VERSION))
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertTrue(self.pi.read(self.conf).endswith(
            "CLAUDE_ST_ARGS=--backend demo --tcp 0.0.0.0:2323 --allow 192.168.1.60\n"))
        self.assertEqual(self.run_ag("install", "claude", "--tag", "v2.1"), 2)
        self.assertIn("comes with AERA-Gateway now", self.err)

    def test_key(self):
        self.pi.answers = ["sk-ant-sid01-test"]
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--atari", "192.168.1.60"), 0, self.err)
        self.assertIn("CLAUDE_ST_ARGS=--backend claudeai --tcp 0.0.0.0:2323 --allow 192.168.1.60\n",
                      self.pi.read(self.conf))
        self.assertIn("CLAUDE_SESSION_KEY=sk-ant-sid01-test\n", self.pi.read(self.conf))
        self.assertNotIn("sk-ant", self.out + self.err)
        self.assertNotIn(("usermod", "-aG", "dialout", "claude-st"), self.pi.cmds)     # no serial port to open
        self.pi.answers = ["sk-ant-sid01-new"]
        self.assertEqual(self.run_ag("set-key"), 0)
        self.assertEqual(self.pi.read(self.conf).count("CLAUDE_SESSION_KEY="), 1)
        self.assertIn("CLAUDE_SESSION_KEY=sk-ant-sid01-new\n", self.pi.read(self.conf))
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--set-key"), 1)   # nothing typed
        self.assertEqual(self.run_ag("set-key", "--help"), 2)                  # never asks for a key
        self.assertIn("it takes nothing more", self.err)

    def test_bad_settings(self):
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--network"), 2)
        self.assertIn("needs the Atari's IP address", self.err)
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src), 2)       # nothing typed either
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--atari", "atari.local"), 2)
        self.assertEqual(self.run_ag("install", "claude", "--from", self.src, "--backend", "gpt"), 2)
        self.assertEqual(self.run_ag("install", "claude", "--from", self.root, "--atari", "any"), 1)
        self.assertIn("isn't a ClaudeST copy", self.err)
        self.assertFalse(any(c[0] == "apt-get" for c in self.pi.cmds))

    def test_uninstall_keeps_settings(self):
        self.run_ag("install", "claude", "--from", self.src, "--backend", "demo", "--atari", "any")
        self.assertEqual(self.run_ag("install", "claude", "--uninstall"), 0)
        self.assertFalse(self.pi.exists("/opt/claude-st"))
        self.assertIsNone(self.unit("claude-st"))
        self.assertTrue(self.pi.exists(self.conf))


if __name__ == "__main__":
    unittest.main()


class BusyTest(Base):
    """aera-gateway busy (decided 14 Dec 2026): the automatic update waits
    while an Atari uses the Gateway: a connection to a service's port from
    another computer, or a backup written to in the last minutes"""

    def conns(self, *rows, six=()):
        """/proc/net/tcp (and tcp6) with these (local port, remote address, state) rows"""
        def v4(ip):
            return "%08X" % int.from_bytes(ipaddress.ip_address(ip).packed, sys.byteorder)

        def v6(ip):
            b = ipaddress.ip_address(ip).packed
            return "".join("%08X" % int.from_bytes(b[i:i + 4], sys.byteorder) for i in range(0, 16, 4))
        head = "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        self.pi.write("/proc/net/tcp", head + "".join(
            "   %d: %s:%04X %s:%04X %s 00000000:00000000 00:00000000 00000000   0  0 1 1\n"
            % (i, v4("0.0.0.0"), port, v4(ip), 51234, st) for i, (port, ip, st) in enumerate(rows)))
        self.pi.write("/proc/net/tcp6", head + "".join(
            "   %d: %s:%04X %s:%04X %s 00000000:00000000 00:00000000 00000000   0  0 1 1\n"
            % (i, v6("::"), port, v6(ip), 51234, st) for i, (port, ip, st) in enumerate(six)))

    def test_nothing_in_use(self):
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.conns((8980, "192.168.1.60", "0A"))            # (listening, not a connection)
        self.assertEqual(self.run_ag("busy"), 1, self.err)
        self.assertEqual(self.out, "")

    def test_an_atari_connected(self):
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        self.conns((8980, "192.168.1.60", "01"), (8280, "127.0.0.1", "01"))
        self.assertEqual(self.run_ag("busy"), 0, self.err)
        self.assertEqual(self.out, "In use: backup (192.168.1.60)\n")
        # over IPv6, an IPv4 address in it as well
        self.conns(six=[(8280, "::ffff:192.168.1.61", "01")])
        self.assertEqual(self.run_ag("busy"), 0, self.err)
        self.assertEqual(self.out, "In use: web (192.168.1.61)\n")

    def test_the_dashboard_and_loopback_dont_count(self):
        self.assertEqual(self.run_ag("install", "dash"), 0, self.err)
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.conns((8888, "192.168.1.60", "01"), (8980, "127.0.0.1", "01"), (2121, "192.168.1.60", "01"))
        self.assertEqual(self.run_ag("busy"), 1, self.out)

    def test_a_connection_left_behind(self):
        """an Atari switched off without closing its connection leaves it
        established on the Pi: nothing either way for half an hour, and it
        no longer holds the update (16 Dec 2026)"""
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)
        self.conns((8980, "192.168.1.60", "01"), (8280, "192.168.1.61", "01"))
        self.pi.ss_established = (
            "0      0      192.168.1.5:8980      192.168.1.60:51234\n"
            "\t cubic wscale:7,7 rto:204 rtt:1.2/0.6 bytes_acked:2048 lastsnd:7300000 lastrcv:7300000 lastack:7300000\n"
            "0      0      [::ffff:192.168.1.5]:8280      [::ffff:192.168.1.61]:51234\n"
            "\t cubic wscale:7,7 rto:204 rtt:1.2/0.6 lastsnd:7300000 lastrcv:40000 lastack:40000\n")
        self.assertEqual(self.run_ag("busy"), 0, self.err)
        self.assertEqual(self.out, "In use: web (192.168.1.61)\n")
        self.pi.ss_established = self.pi.ss_established.replace("lastrcv:40000", "lastrcv:7300000")
        self.assertEqual(self.run_ag("busy"), 1, self.out)
        # without ss, every connection counts, as before
        self.pi.ss_established = ""
        self.assertEqual(self.run_ag("busy"), 0, self.err)

    def test_the_pi_to_itself(self):
        """a connection from the Pi's own address to itself isn't an Atari"""
        self.assertEqual(self.run_ag("install", "web"), 0, self.err)

        def v4(ip):
            return "%08X" % int.from_bytes(ipaddress.ip_address(ip).packed, sys.byteorder)
        self.pi.write("/proc/net/tcp", "  sl  local_address rem_address   st\n"
                      "   0: %s:%04X %s:%04X 01 0 0 0\n" % (v4("192.168.1.5"), 8280, v4("192.168.1.5"), 51234))
        self.pi.write("/proc/net/tcp6", "")
        self.assertEqual(self.run_ag("busy"), 1, self.out)

    def test_a_backup_under_way(self):
        self.assertEqual(self.run_ag("install", "backup"), 0, self.err)
        self.conns()
        d = self.pi.path(ag.Backup.STORE + "/Falcon/Daily/.partial")
        os.makedirs(d)
        with open(os.path.join(d, "SAFE"), "w") as f:
            f.write("x\n")
        self.assertEqual(self.run_ag("busy"), 0, self.err)
        self.assertEqual(self.out, "In use: a backup of Falcon under way\n")
        # one left from long ago (a backup stopped and never taken up again) doesn't hold the update
        old = time.time() - 3600
        for n in (d, os.path.join(d, "SAFE")):
            os.utime(n, (old, old))
        self.assertEqual(self.run_ag("busy"), 1, self.out)


class AutoUpdateTest(Base):
    """aera-gateway auto-update (decided 9 Dec 2026): a timer that runs this
    copy's update-pi.sh --if-new every HOURS, set, changed, shown and off"""

    def timer(self):
        return self.pi.read("/etc/systemd/system/aera-gateway-autoupdate.timer")

    def test_on_changed_and_off(self):
        self.assertEqual(self.run_ag("auto-update"), 0, self.err)
        self.assertIn("off", self.out)
        self.assertEqual(self.run_ag("auto-update", "--every", "6"), 0, self.err)
        svc = self.pi.read("/etc/systemd/system/aera-gateway-autoupdate.service")
        copy = os.path.dirname(HERE)
        self.assertIn("ExecStart=/usr/bin/flock -n /run/aera-gateway-autoupdate.lock %s/update-pi.sh --if-new"
                      % copy, svc)
        self.assertIn("Type=oneshot", svc)
        self.assertIn("OnUnitActiveSec=6h\n", self.timer())
        self.assertIn("OnBootSec=15min", self.timer())
        self.assertIn(("systemctl", "enable", "aera-gateway-autoupdate.timer"), self.pi.cmds)
        self.assertIn(("systemctl", "restart", "aera-gateway-autoupdate.timer"), self.pi.cmds)
        self.assertIn("every 6 hours", self.out)
        # shown, by itself and in status
        self.run_ag("auto-update")
        self.assertIn("every 6 hours", self.out)
        self.run_ag("status")
        self.assertIn("Automatic update: every 6 hours", self.out)
        # another interval replaces it
        self.assertEqual(self.run_ag("auto-update", "--every", "24"), 0, self.err)
        self.assertIn("OnUnitActiveSec=24h\n", self.timer())
        self.assertNotIn("6h", self.timer())
        # off: the timer and its service gone
        self.assertEqual(self.run_ag("auto-update", "--off"), 0, self.err)
        self.assertIsNone(self.timer())
        self.assertFalse(self.pi.exists("/etc/systemd/system/aera-gateway-autoupdate.service"))
        self.assertIn(("systemctl", "disable", "--now", "aera-gateway-autoupdate.timer"), self.pi.cmds)
        self.run_ag("status")
        self.assertIn("Automatic update: off", self.out)

    def test_hours_checked(self):
        for bad in ("0", "169", "-1"):
            self.assertEqual(self.run_ag("auto-update", "--every", bad), 2, bad)
        self.assertEqual(self.run_ag("auto-update", "--every", "2", "--off"), 2)
        self.assertIsNone(self.timer())

    def test_an_update_keeps_it(self):
        self.assertEqual(self.run_ag("install", "dav"), 0, self.err)
        self.assertEqual(self.run_ag("auto-update", "--every", "12"), 0, self.err)
        self.assertEqual(self.run_ag("update"), 0, self.err)
        self.assertIn("OnUnitActiveSec=12h\n", self.timer())

    def test_not_from_a_copy_without_git(self):
        d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, d)
        os.makedirs(os.path.join(d, "gateway"))
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            with self.assertRaises(ag.Failed) as e:
                ag.auto_update(self.pi, argparse.Namespace(every=6, off=False), os.path.join(d, "gateway"))
        self.assertIn("git copy", str(e.exception))
        self.assertIsNone(self.timer())

    def test_not_in_docker(self):
        self.pi.write("/run/systemd/container", "docker\n")
        self.assertEqual(self.run_ag("auto-update", "--every", "6"), 1)
        self.assertIn("docker compose pull", self.err)
        self.assertIsNone(self.timer())
