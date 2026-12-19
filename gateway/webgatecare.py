#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""Keeps the Gateway's browser (webgate --browser) from filling the disk
(decided 19 Dec 2026: a Pi's /var/lib/webgate reached 28 GB).

webgate itself keeps nothing on disk; what grows is Chromium's profile and
its home: caches, a site's own storage (Service Worker caches, IndexedDB,
File System), downloads and crash dumps. Two jobs, both by the installer's
units:

  webgatecare.py sweep --profile DIR --home DIR [--cap-mb 1024]
      before every start of the browser: what it rebuilds by itself is
      removed (caches, downloads, crash dumps, metrics); and when the
      profile is still over the cap, a site's own storage too. The cookies,
      logins (Login Data), Local Storage and Preferences are never touched:
      the sign-ins stay. Says in one line how much went, never a name.

  webgatecare.py daily --port N --unit NAME [--user USER]
      once a night: the browser restarted (a few seconds, so that the sweep
      runs), unless an Atari is connected to webgate's port then.

Standard Python 3 only."""

import argparse
import os
import shutil
import subprocess
import sys

CAP_MB = 1024

# rebuilt by the browser itself (relative to the profile): removed at every start
REBUILT = (
    "ShaderCache", "GrShaderCache", "GraphiteDawnCache", "DawnCache", "component_crx_cache", "extensions_crx_cache",
    "Crash Reports", "Crashpad/reports", "Crashpad/pending", "Crashpad/completed", "BrowserMetrics",
    "BrowserMetrics-spare.pma",
    "Default/Cache", "Default/Code Cache", "Default/GPUCache", "Default/DawnCache", "Default/GrShaderCache",
    "Default/Media Cache", "Default/blob_storage", "Default/Service Worker/CacheStorage",
    "Default/Service Worker/ScriptCache",
)
# a site's own storage: removed only past the cap (a sign-in may live in it)
SITE_STORAGE = ("Default/Service Worker", "Default/IndexedDB", "Default/File System", "Default/databases")
# in the browser's home, rebuilt or not wanted at all
HOME_REMOVED = ("Downloads", ".cache", ".config/chromium/Crash Reports", ".config/chromium/Crashpad",
                ".config/chromium/BrowserMetrics")


def size_of(path):
    """bytes under path, hard links once, symbolic links not followed"""
    seen, total = set(), 0
    try:
        st = os.lstat(path)
    except OSError:
        return 0
    if not os.path.isdir(path) or os.path.islink(path):
        return st.st_size
    for root, dirs, files in os.walk(path):
        for n in files:                       # (the files' bytes: a folder's own block isn't a use)
            try:
                s = os.lstat(os.path.join(root, n))
            except OSError:
                continue
            if s.st_nlink > 1:
                if (s.st_dev, s.st_ino) in seen:
                    continue
                seen.add((s.st_dev, s.st_ino))
            total += s.st_size
    return total


def remove(path):
    """path gone (a link is unlinked, never followed); the bytes it held"""
    n = size_of(path)
    try:
        if os.path.islink(path) or not os.path.isdir(path):
            os.remove(path)
        else:
            shutil.rmtree(path, ignore_errors=True)
    except OSError:
        return 0
    return n if not os.path.lexists(path) else 0


def sweep(profile, home, cap_mb=CAP_MB):
    """(bytes of what the browser rebuilds, bytes of site storage, the profile's bytes left)"""
    if not os.path.isdir(profile) or os.path.realpath(profile) in ("/", os.path.realpath(home)):
        return 0, 0, 0
    rebuilt = sum(remove(os.path.join(profile, p)) for p in REBUILT)
    for name in os.listdir(profile):            # (the browser's metrics files)
        if name.startswith("BrowserMetrics"):
            rebuilt += remove(os.path.join(profile, name))
    for p in HOME_REMOVED:
        if os.path.isdir(home):
            rebuilt += remove(os.path.join(home, p))
    storage = 0
    if size_of(profile) > cap_mb << 20:
        for p in SITE_STORAGE:
            storage += remove(os.path.join(profile, p))
    return rebuilt, storage, size_of(profile)


def connected(port):
    """an established connection to this port from another computer (/proc/net/tcp and tcp6)"""
    for name in ("tcp", "tcp6"):
        try:
            with open("/proc/net/" + name) as f:
                lines = f.read().splitlines()[1:]
        except OSError:
            continue
        for line in lines:
            f = line.split()
            if len(f) < 4 or f[3] != "01":
                continue
            try:
                if int(f[1].rsplit(":", 1)[1], 16) != port:
                    continue
            except (ValueError, IndexError):
                continue
            remote = f[2].rsplit(":", 1)[0]
            if remote not in ("0100007F", "00000000000000000000000001000000",
                              "0000000000000000FFFF00000100007F"):        # (loopback, as the kernel writes it)
                return True
    return False


def daily(port, unit, user=None, run=subprocess.run):
    """the browser restarted, so that its sweep runs, when no Atari is on webgate: True if it was"""
    if connected(port):
        print("webgatecare: an Atari is connected: the browser is left for tomorrow")
        return False
    ctl = ["systemctl"] + (["--user", "-M", user + "@"] if user else [])
    run(ctl + ["reset-failed", unit + ".service"], check=False)      # (one that gave up is tried again tonight)
    run(ctl + ["restart", unit + ".service"], check=False)
    print("webgatecare: the browser restarted")
    return True


def mb(n):
    return "%.0f MB" % (n / (1 << 20))


def main(argv=None):
    ap = argparse.ArgumentParser(prog="webgatecare.py", description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("sweep")
    s.add_argument("--profile", required=True)
    s.add_argument("--home", required=True)
    s.add_argument("--cap-mb", type=int, default=CAP_MB)
    d = sub.add_parser("daily")
    d.add_argument("--port", type=int, required=True)
    d.add_argument("--unit", required=True)
    d.add_argument("--user", help="the user whose own systemd runs the browser (a snap's)")
    a = ap.parse_args(argv)
    if a.cmd == "sweep":
        rebuilt, storage, left = sweep(a.profile, a.home, a.cap_mb)
        print("webgatecare: removed %s (caches, downloads, dumps)%s; the profile is %s" % (
            mb(rebuilt), " and %s of sites' storage (over %d MB)" % (mb(storage), a.cap_mb) if storage else "",
            mb(left)))
    else:
        daily(a.port, a.unit, a.user)
    return 0


if __name__ == "__main__":
    sys.exit(main())
