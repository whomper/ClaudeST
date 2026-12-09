#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 AERA | Erez Yaary
"""aera-word: one Word document (.doc or .docx) made a PDF by LibreOffice
(decided 3 Dec 2026: the Library's Word files and pdfgate's, for EPDF and
EConvert).

Run by systemd for one connection on its socket (aera-word.socket, or
aera-word-bg.socket for the Library's background work, at the lowest
priority), as a user of its own, with no network and nothing of the Pi's
to read but LibreOffice: the document comes in on the socket (stdin, to its
end), and the answer goes back on it (stdout):

    ok\\n<the PDF>          made
    error <words>\\n         not made, the words for the Atari

LibreOffice (soffice, MPL 2.0) is only run, as a program. Its profile is
made once in the state folder and copied for each document, so two runs
never share one and a start is quicker than a first one. Its macro
security stays at its default: an unsigned macro never runs."""

import os
import select
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

MOST = 100 << 20                # the largest document taken
SECONDS = 120                   # a document's time (decided 3 Dec 2026; RuntimeMaxSec a little over)
SOFFICE = os.environ.get("AERA_SOFFICE", "soffice")
OLE = b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1"


def kind(data, path):
    """".doc", ".docx" or None, by the bytes"""
    if data.startswith(OLE):
        return ".doc"
    if data.startswith(b"PK\x03\x04"):
        try:
            with zipfile.ZipFile(path) as z:
                if "word/document.xml" in z.namelist():
                    return ".docx"
        except (zipfile.BadZipFile, OSError):
            pass
    return None


def hung_up(fd):
    """the socket's other end closed (the one who asked has gone)"""
    if fd is None:
        return False
    p = select.poll()
    p.register(fd, select.POLLHUP | select.POLLERR)
    try:
        return any(ev & (select.POLLHUP | select.POLLERR) for _, ev in p.poll(0))
    except OSError:
        return True


def profile(state, work):
    """a copy of the profile made once in STATE (made now if it isn't
    there), for this run alone: a file: URL"""
    mine = os.path.join(work, "profile")
    made = os.path.join(state, "profile") if state else None
    if made and os.path.isdir(made):
        try:
            shutil.copytree(made, mine, symlinks=True)
            return "file://" + mine
        except OSError:
            shutil.rmtree(mine, ignore_errors=True)
    return "file://" + mine


def keep_profile(state, work):
    """the profile this run made, kept as the one to copy (once)"""
    made = os.path.join(state, "profile")
    mine = os.path.join(work, "profile")
    if not state or os.path.isdir(made) or not os.path.isdir(mine):
        return
    tmp = made + ".new-%d" % os.getpid()
    try:
        shutil.copytree(mine, tmp, symlinks=True)
        os.rename(tmp, made)
    except OSError:
        shutil.rmtree(tmp, ignore_errors=True)


def convert(data, state=None, seconds=SECONDS, peer=None):
    """(PDF bytes, None) or (None, the words for the Atari)"""
    if len(data) > MOST:
        return None, "the Word file is too big (%d MB at most)" % (MOST >> 20)
    work = tempfile.mkdtemp(prefix="aera-word-")
    try:
        probe = os.path.join(work, "in")
        with open(probe, "wb") as f:
            f.write(data)
        ext = kind(data, probe)
        if ext is None:
            return None, "LibreOffice couldn't read it"
        src = probe + ext
        os.rename(probe, src)
        out = os.path.join(work, "out")
        os.mkdir(out)
        env = dict(os.environ, HOME=work)
        cmd = [SOFFICE, "-env:UserInstallation=" + profile(state, work), "--headless", "--invisible",
               "--norestore", "--nologo", "--nodefault", "--nolockcheck",
               "--convert-to", "pdf", "--outdir", out, src]
        try:
            p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL, env=env, cwd=work, start_new_session=True)
        except OSError:
            return None, "no LibreOffice on the Gateway"
        end = time.monotonic() + seconds
        while p.poll() is None:
            # (the one who asked gone, the Library's background work put
            # off for someone waiting: LibreOffice stopped at once)
            if time.monotonic() > end or hung_up(peer):
                try:
                    os.killpg(p.pid, 9)     # (soffice and what it started)
                except OSError:
                    pass
                p.wait()
                return None, "the Word file took too long"
            time.sleep(0.5)
        pdf = os.path.join(out, "in.pdf")
        try:
            with open(pdf, "rb") as f:
                made = f.read()
        except OSError:
            return None, "LibreOffice couldn't read it"
        if not made.startswith(b"%PDF-"):
            return None, "LibreOffice couldn't read it"
        keep_profile(state, work)
        return made, None
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    data = sys.stdin.buffer.read(MOST + 1)
    made, why = convert(data, os.environ.get("STATE_DIRECTORY", "").split(":")[0] or None,
                        peer=sys.stdout.fileno())
    out = sys.stdout.buffer
    if made is None:
        out.write(b"error " + why.encode() + b"\n")
    else:
        out.write(b"ok\n")
        out.write(made)
    out.flush()


if __name__ == "__main__":
    main()
