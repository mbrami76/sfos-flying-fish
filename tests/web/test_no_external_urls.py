#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami
"""The page loads nothing from another address.

Every file of web/ is read. A reference is accepted only when it is relative, or is the secure WebSocket
address built from the host the page was loaded from.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "web")
ABSOLUTE = re.compile(r"(?:https?:|ftp:|wss?:|//)[^\s'\"`)]*", re.I)
ALLOWED = ("wss://' + location.host",)


def main():
    bad = []
    for name in sorted(os.listdir(ROOT)):
        path = os.path.join(ROOT, name)
        if not os.path.isfile(path):
            continue
        for number, line in enumerate(open(path, encoding="utf-8"), 1):
            for m in ABSOLUTE.finditer(line):
                if m.start() > 0 and line[m.start() - 1] == ":" and m.group().startswith("//"):
                    continue
                if any(a in line for a in ALLOWED):
                    continue
                if m.group().startswith("//") and re.match(r"//\s", line[m.start():] + " "):
                    continue  # a comment
                bad.append("%s:%d: %s" % (name, number, m.group()))
    for b in bad:
        print("external reference:", b)
    print("no external reference" if not bad else "FAILED")
    return 1 if bad else 0


sys.exit(main())
