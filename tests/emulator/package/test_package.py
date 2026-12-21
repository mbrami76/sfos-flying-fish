#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-001, REQ-SEC-003, REQ-SEC-006, REQ-COMP-003, REQ-PROC-001: install, use, upgrade and
# removal of the real package on the emulator, driven from the PC. Only test data.
#
# Run: python3 -B tests/emulator/package/test_package.py RPM RPM-RELEASE-2 TOUCH OWNER [icon X Y]
# RPM and RPM-RELEASE-2 are i486 packages of the same version, releases 1 and 2; TOUCH is the
# program of tests/emulator/touch and OWNER that of tests/emulator/owner, built for i486. The emulator must be running with its screen lit
# and the package not installed. /dev/uinput is given to the group "net_bt_admin" for the run and
# put back; units get a drop-in so that they serve the emulator's interface, removed afterwards.
# FF_VM and FF_SSH_PORT name another virtual machine than the SDK's emulator.
# "icon X Y" is the place of the application in the launcher; without it the launcher step is
# skipped and the application is started by its command.
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "service"))

import test_service as ts  # the bus, the client and the helpers of the earlier tests
from test_service import check, guest, net, t

PACKAGE = "sfos-flying-fish"
STATE = ts.STATE
CERT = STATE + "/tls/identity.pem"
FINGERPRINT = STATE + "/public/fingerprint"
UNITS = ts.UNITS
FIFO = "/tmp/ff-touch.fifo"
BUS = "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/100000/dbus/user_bus_socket"
# Buttons of the main page on the default display.
START, STOP = (360, 464), (360, 935)
# REQ-FUNC-003: Italian text and what ASCII input makes of it; the euro sign has no plain form.
ITALIAN = "Perch\u00e9 la citt\u00e0 \u00e8 cos\u00ec? Pi\u00f9 di cos\u00ec non si pu\u00f2 \u2014 \u201cs\u00ec\u201d\u2026 \u20ac"
PLAIN = "Perche la citta e cosi? Piu di cosi non si puo - \"si\"... "
# The button of the system's permission dialog that allows the application.
ACCEPT = (540, 484)


def copy(local, remote):
    net.run(["scp"] + net.SSH_OPTIONS + net.control + ["-P", net.SSH_PORT, local, "root@localhost:" + remote])


def sh(command):
    """Output and exit status of a command on the emulator."""
    out = guest("(%s) 2>&1; echo \"#$?\"" % command)
    body, _, code = out.rpartition("#")
    return body.strip(), int(code or -1)


def awake():
    for call in ("req_display_state_on", "req_tklock_mode_change string:unlocked", "req_display_blanking_pause"):
        guest("dbus-send --system --print-reply --dest=com.nokia.mce /com/nokia/mce/request"
              " com.nokia.mce.request.%s >/dev/null" % call)
    time.sleep(1)


def touch(command):
    guest("echo '%s' >%s; sleep 0.6" % (command, FIFO))


def app_pid():
    return guest("pgrep -f '^/usr/bin/%s( |$)'; true" % PACKAGE).strip()


def app_start():
    """As the launcher does it, so that the application runs in its sandbox."""
    awake()
    guest("su defaultuser -c \"%s nohup invoker --type=silica-qt5 --id=%s --single-instance %s"
          " >>/tmp/ff-app.log 2>&1 </dev/null &\"; sleep 8" % (t.SESSION, PACKAGE, PACKAGE))
    if not app_pid():
        # The first start of an installation asks for the permissions; this accepts them.
        touch("tap %d %d" % ACCEPT)
        time.sleep(8)


def sandboxed():
    """The bus proxy of the sandbox runs for the application."""
    return bool(app_pid()) and bool(guest("pgrep -f '^/usr/bin/firejail .*ApplicationName:%s '; true" % PACKAGE).strip())


def app_end():
    guest("pkill -f '^/usr/bin/%s( |$)'; true" % PACKAGE)
    time.sleep(2)


def tap_start():
    awake()
    touch("tap %d %d" % START)
    return ts.wait_for(lambda: ts.status().get("running") is True and ts.listening()
                       and ts.status().get("fingerprint"), 15)


def installed():
    return sh("rpm -q " + PACKAGE)[1] == 0


def uinput():
    return guest("stat -c '%a %U:%G %t:%T' /dev/uinput").strip()


def drop_ins():
    for unit, text in ts.DROPINS.items():
        guest("mkdir -p /etc/systemd/system/%s.d && printf '%s' >/etc/systemd/system/%s.d/test.conf"
              % (unit, text.replace("\n", "\\n"), unit))
    guest("systemctl daemon-reload")


def no_drop_ins():
    for unit in ts.DROPINS:
        guest("rm -f /etc/systemd/system/%s.d/test.conf; rmdir /etc/systemd/system/%s.d 2>/dev/null; true" % (unit, unit))
    guest("systemctl daemon-reload")


def identity():
    """The fingerprint and the digest of the key file; the file itself stays on the device."""
    return guest("cat %s; sha256sum %s | cut -d' ' -f1" % (FINGERPRINT, CERT)).split()


def activatable():
    return ts.NAME in guest("dbus-send --system --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus"
                            " org.freedesktop.DBus.ListActivatableNames")


def account():
    return guest("getent passwd %s; getent group %s; id %s 2>/dev/null" % ((ts.NET_USER,) * 3)).strip()


def rpm(arguments):
    out, code = sh("rpm " + arguments)
    check("rpm %s: done, nothing printed" % arguments.split("/")[0].strip(), code == 0 and not out, out[:400])


# -- tests -----------------------------------------------------------------------------------------

def test_install():
    before = uinput()
    rpm("-i /tmp/ff-1.rpm")
    line = account()
    check("account without login, home or other groups",
          ":%s:/sbin/nologin" % STATE in line and re.search(r"groups=\d+\(phonemirror\)$", line) is not None
          and sh("test -e %s" % STATE)[1] == 1, line.replace("\n", " | "))
    listed = [l.split() for l in guest("rpm -qlv " + PACKAGE).strip().split("\n")]
    wrong = []
    for fields in listed:
        mode, owner, group, path = fields[0], fields[2], fields[3], fields[-1]
        real = guest("stat -c '%%A %%U %%G' %s" % path).split()
        if real != [mode, owner, group] or (owner, group) != ("root", "root"):
            wrong.append("%s %s" % (path, real))
    check("every file and folder as listed, owned by root", len(listed) > 25 and not wrong,
          "%d paths %s" % (len(listed), wrong[:3]))
    run = guest("stat -c '%a %U:%G' " + ts.RUN).strip()
    check("link folder made at install", run == "2750 defaultuser:phonemirror", run)
    check("nothing runs or listens", not ts.pid(ts.HELPER) and not ts.pid(ts.NETD) and not ts.listening())
    state = [guest("echo \"$(systemctl is-enabled %s) $(systemctl is-active %s)\"" % (u, u)).strip() for u in UNITS]
    check("units neither enabled nor active", state == ["static inactive"] * 3, str(state))
    files = guest("systemctl list-unit-files --no-pager | grep flying; true")
    check("unit files all static", files.count("static") == 3 and "enabled" not in files, " ".join(files.split()))
    check("no link that would start a unit at boot",
          not guest("find /etc/systemd /usr/lib/systemd -type l -name '*flying*'; true").strip())
    check("the bus can start the service", activatable())
    check("rpm -V clean", sh("rpm -V " + PACKAGE) == ("", 0), sh("rpm -V " + PACKAGE)[0])
    paths = " ".join(f[-1] for f in listed)
    odd = guest("find %s %s -maxdepth 0 \\( -perm -4000 -o \\( -perm -2000 -a ! -type d \\) -o -perm -0002 \\);"
                " find %s -perm -2000" % (paths, ts.RUN, paths)).strip()
    check("no setuid, setgid or world-writable path", not odd, odd)
    check("no file capability", not guest("command -v getcap >/dev/null && getcap %s; true" % paths).strip())
    check("/dev/uinput untouched by the installation", uinput() == before, uinput())


def test_without_group():
    """A release without the group of the input device: the installation reports it and goes on."""
    out, code = sh("rpm -i /tmp/ff-1.rpm")
    check("no group net_bt_admin: installed, with a warning", code == 0 and "no group net_bt_admin" in out, out[:300])
    rpm("-e " + PACKAGE)


def ascii_text(s, how, field, messages):
    """REQ-FUNC-003: the field receives plain letters, and only the euro sign is left out."""
    t.open_field("text", field, PLAIN)
    t.drain(s, 1)
    t.text(s, ITALIAN)
    got = t.drain(s, 4)
    t.key(s, 5)
    got += t.drain(s, 2)
    check("ASCII, %s: accents typed as plain letters, one character left out" % how,
          "equal=true" in t.field_log() and all(m in got for m in messages + (b"\x84\x00\x01",)),
          " ".join(m.hex() for m in got if m and m[0] in (0x83, 0x84)))
    t.close_field()


def test_run(icon):
    drop_ins()
    if icon:
        awake()
        touch("swipe 360 1598 360 200")  # the launcher
        time.sleep(2)
        touch("tap %d %d" % icon)
        time.sleep(5)
        if not app_pid():
            touch("tap %d %d" % ACCEPT)
        check("started from the launcher entry", ts.wait_for(lambda: bool(app_pid()), 15), app_pid())
    else:
        app_start()
    time.sleep(3)
    check("the application runs sandboxed", sandboxed())
    started = tap_start()
    check("Start by a tap", started)
    if not started:
        raise SystemExit("the application did not start the server: is something else using the emulator?")
    st = ts.status()
    s = t.login(st["password"])
    got = t.drain(s, 3)
    frames = t.frames(got)
    check("login: frames of the screen", bool(frames) and t.size(frames[-1]) == t.SCREEN, "%d frames" % len(frames))
    t.unlock(s)
    t.open_field("text", "paste", t.ACCENTS)
    t.drain(s, 1)
    t.text(s, t.ACCENTS)
    t.key(s, 5)
    t.drain(s, 4)
    check("typed accents equal the field", "equal=true" in t.field_log())
    t.close_field()
    ascii_text(s, "paste refused", "refuse", (b"\x83\x01\x02",))
    ts.call("SetForceAscii", "boolean:true")
    ascii_text(s, "forced by the setting", "paste", ())
    ts.call("SetForceAscii", "boolean:false")
    # The units stop the network part first: its link closes while the signal reaches the helper.
    start = time.time()
    guest("systemctl stop %s-helper.service" % PACKAGE)
    took = time.time() - start
    killed = guest("journalctl --no-pager --since '-%ds' | grep -c 'helper.service: State .stop-sigterm. timed out'; true" % (int(took) + 2)).strip()
    check("stop with a PC connected: the helper ends by itself", took < 10 and killed == "0", "%.1f s" % took)
    s.close()
    app_end()
    app_start()
    check("Start again after the units were stopped", tap_start())
    modes = guest("stat -c '%%a %%U:%%G %%n' %s/tls %s %s/public %s" % (STATE, CERT, STATE, FINGERPRINT))
    check("certificate and fingerprint with their modes", all(x in modes for x in (
        "700 phonemirror:phonemirror %s/tls" % STATE, "600 phonemirror:phonemirror %s" % CERT,
        "755 phonemirror:phonemirror %s/public" % STATE, "644 phonemirror:phonemirror %s" % FINGERPRINT)),
        modes.strip().replace("\n", " | "))
    # The field covered the application; it is stopped by the bus, as any allowed caller may.
    ts.call("Stop")
    check("Stop: port closed", ts.wait_for(lambda: not ts.listening()))
    app_end()
    app_start()
    check("Start by a tap again", tap_start())
    awake()
    touch("tap %d %d" % STOP)
    check("Stop by a tap", ts.wait_for(lambda: ts.status().get("running") is False and not ts.listening()))
    app_end()


def test_upgrade():
    before, user = identity(), account()
    app_start()
    check("server running before the upgrade", tap_start())
    old = ts.pid(ts.HELPER)
    out, code = sh("rpm -U -vv /tmp/ff-2.rpm")
    args = re.findall(r"(%\w+)\(sfos-flying-fish-([\d.]+-\d+)[^)]*\): (?:scriptlet start|execv.*)", out)
    print("     scriptlets of the upgrade: " + ", ".join(sorted({"%s of %s" % a for a in args})))
    check("upgrade over the running server", code == 0 and "2" in guest("rpm -q --qf '%{RELEASE}' " + PACKAGE), out[-300:])
    check("the helper was stopped, nothing listens", ts.pid(ts.HELPER) != old and ts.wait_for(lambda: not ts.listening()))
    check("account kept", account() == user)
    check("certificate and fingerprint identical", identity() == before and len(before) == 2, before[0][:23])
    app_end()
    app_start()
    check("services work again", tap_start())
    s = ts.session()
    s.close()
    check("same fingerprint served", ts.status().get("fingerprint") == before[0])
    ts.call("Stop")
    app_end()
    for label, arguments in (("reinstall", "-U --replacepkgs /tmp/ff-2.rpm"), ("downgrade", "-U --oldpackage /tmp/ff-1.rpm")):
        rpm(arguments)
        app_start()
        check(label + ": works, same certificate", tap_start() and identity() == before)
        ts.call("Stop")
        app_end()
    # The package tools of the system, which the store application and pkcon use.
    app_start()
    check("server running before pkcon", tap_start())
    out, code = sh("timeout 90 pkcon -y -p --allow-untrusted install-local /tmp/ff-2.rpm </dev/null")
    print("     pkcon: exit %d; %s" % (code, " / ".join(l.strip() for l in out.split("\n") if l.strip())[-400:]))
    release = guest("rpm -q --qf '%{RELEASE}' " + PACKAGE).strip()
    check("upgrade by pkcon: release 2, certificate kept", release.startswith("2") and identity() == before, release)
    app_end()


def scriptlets():
    """The four scripts of the installed package, as files on the emulator."""
    names = {"preinstall": "pre", "postinstall": "post", "preuninstall": "preun", "postuninstall": "postun"}
    found, current = {}, None
    for line in guest("rpm -q --scripts " + PACKAGE).split("\n"):
        head = re.match(r"(\w+) scriptlet \(using /bin/sh\):", line)
        if head:
            current = names[head.group(1)]
            found[current] = []
        elif current:
            found[current].append(line)
    local = tempfile.mkdtemp(prefix="ff-scripts-")
    for name, lines in found.items():
        with open(os.path.join(local, name), "w") as handle:
            handle.write("\n".join(lines) + "\n")
        copy(os.path.join(local, name), "/tmp/ff-script-" + name)
    return found


def test_scriptlets():
    found = sorted(scriptlets())
    check("four scriptlets", found == ["post", "postun", "pre", "preun"], str(found))
    # Stand-ins that fail, as these tools do with no service manager or bus.
    guest("mkdir -p /tmp/ff-absent; for n in systemctl systemd-tmpfiles logger; do"
          " printf '#!/bin/sh\\nexit 1\\n' >/tmp/ff-absent/$n; chmod 755 /tmp/ff-absent/$n; done")
    calls = (("pre", 1), ("pre", 2), ("post", 1), ("post", 2), ("preun", 1), ("preun", 0), ("postun", 1),
             ("postun", 0))
    ts.call("Stop")
    guest("systemctl stop %s-helper.service" % PACKAGE)
    for label, prefix in (("helper stopped", ""),
                          ("no service manager, no bus",
                           "PATH=/tmp/ff-absent:$PATH DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent ")):
        failed = []
        for name, argument in calls:
            for turn in (1, 2):
                out, code = sh("%ssh /tmp/ff-script-%s %d" % (prefix, name, argument))
                if code or out:
                    failed.append("%s %d #%d: %d %s" % (name, argument, turn, code, out[:120]))
        check("%s: every scriptlet twice, no error, no output" % label, not failed, "; ".join(failed)[:500])
        sh("sh /tmp/ff-script-pre 1; sh /tmp/ff-script-post 1")  # postun 0 took the account away


def test_removal():
    app_start()
    check("server running before the removal", tap_start())
    first = identity()
    app_end()
    ts.start()  # a run owned by a caller that stays, so that the removal meets a running server
    before = uinput()
    no_drop_ins()
    rpm("-e " + PACKAGE)
    ts.release()
    left = guest("ls -d /usr/bin/%s /usr/libexec/%s /usr/share/%s /usr/share/applications/%s.desktop /etc/sailjail/permissions/FlyingFish.permission"
                 " /usr/share/icons/hicolor/*/apps/%s.png /usr/share/dbus-1/*/it.michelebrami.*"
                 " /usr/lib/systemd/system/%s* /usr/lib/tmpfiles.d/%s.conf %s %s 2>/dev/null; true"
                 % ((PACKAGE,) * 7 + (STATE, ts.RUN))).strip()
    check("files, units, folders, certificate and fingerprint gone", not left, left)
    check("account and group gone", not account(), account())
    check("nothing runs or listens", not ts.pid(ts.HELPER) and not ts.pid(ts.NETD) and not ts.listening())
    failed = guest("systemctl --failed --no-pager --no-legend | grep flying; systemctl list-units --all --no-legend | grep flying; true").strip()
    check("no unit left or failed", not failed, failed)
    check("the name can no longer be activated", not activatable())
    check("/dev/uinput untouched by the removal", uinput() == before, uinput())
    rpm("-i /tmp/ff-1.rpm")
    drop_ins()
    app_start()
    check("installed again: works", tap_start())
    second = identity()
    check("a new certificate", len(second) == 2 and second[0] != first[0] and second[1] != first[1],
          " ".join(second)[:23])
    ts.call("Stop")
    app_end()
    no_drop_ins()
    # The package service removes what it knows of, so it installs the package first, as for a user.
    guest("rpm -e %s; cp /tmp/ff-1.rpm /tmp/sfos-flying-fish-0.1.0-1.i486.rpm" % PACKAGE)
    out, code = sh("timeout 90 pkcon -y -p install-local /tmp/sfos-flying-fish-0.1.0-1.i486.rpm </dev/null")
    check("installed by pkcon", code == 0 and installed(), out[-200:])
    out, code = sh("timeout 90 pkcon -y -p remove %s </dev/null" % PACKAGE)
    print("     pkcon remove: exit %d; %s" % (code, " / ".join(l.strip() for l in out.split("\n") if l.strip())[-300:]))
    check("removal by pkcon: package, account and state gone",
          not installed() and not account() and sh("test -e %s" % STATE)[1] == 1)


def check_payload(packages):
    """On the PC: nothing secret in what is shipped."""
    for package in packages:
        dump = subprocess.run(["rpm", "-qp", "--dump", package], capture_output=True, text=True).stdout
        check("%s: no key file listed" % os.path.basename(package),
              dump and "identity.pem" not in [os.path.basename(l.split()[0]) for l in dump.split("\n") if l]
              and STATE not in dump)
        folder = tempfile.mkdtemp(prefix="ff-payload-")
        subprocess.run("rpm2cpio '%s' | cpio -idm --quiet" % os.path.abspath(package), shell=True, cwd=folder,
                       check=True)
        hits = subprocess.run(["grep", "-r", "-l", "-a", "-E", "BEGIN [A-Z ]*PRIVATE KEY-----", folder],
                              capture_output=True, text=True).stdout.strip()
        check("%s: no private key in the payload" % os.path.basename(package), not hits, hits)


def main():
    rpm1, rpm2, touch_program, owner_program = sys.argv[1:5]
    icon = tuple(int(v) for v in sys.argv[6:8]) if sys.argv[5:6] == ["icon"] else None
    check_payload((rpm1, rpm2))
    if installed() or account():
        raise SystemExit("the package or its account is already on the emulator, nothing done")
    mode = guest("stat -c '%a %U:%G' /dev/uinput").split()
    saved = {key: t.as_user("dconf read %s" % key).strip() for key in (t.LAYOUT, ts.FORCE_KEY)}
    # A fresh emulator image lacks the phone's group; it is made for the run and removed afterwards.
    made_group = sh("getent group net_bt_admin")[1] != 0
    try:
        copy(rpm1, "/tmp/ff-1.rpm")
        copy(rpm2, "/tmp/ff-2.rpm")
        copy(touch_program, "/tmp/ff-touch")
        copy(owner_program, ts.OWNER)
        guest("chmod 755 /tmp/ff-touch %s; mkdir -p %s %s; chown defaultuser %s; chmod 755 %s"
              % (ts.OWNER, t.DIR, t.HOME, t.HOME, t.DIR))
        guest("chgrp 3001 /dev/uinput; chmod 660 /dev/uinput")
        guest("nohup /tmp/ff-touch >/tmp/ff-touch.log 2>&1 </dev/null & sleep 2")
        net.forward(True)
        if made_group:
            test_without_group()
            guest("groupadd -g 3001 net_bt_admin")
        test_install()
        test_run(icon)
        test_upgrade()
        test_scriptlets()
        test_removal()
    finally:
        app_end()
        ts.release()
        t.close_field()
        no_drop_ins()
        if installed():
            out, code = sh("rpm -e " + PACKAGE)
            print("     cleanup removal: exit %d %s" % (code, out[-300:]))
        check("left clean: no package, account or state", not installed() and not account()
              and sh("test -e %s" % STATE)[1] == 1)
        guest("test -p %s && echo quit >%s; true" % (FIFO, FIFO))
        net.forward(False)
        for key, value in saved.items():
            t.as_user("dconf write %s \\\"%s\\\"" % (key, value) if value else "dconf reset %s" % key)
        guest("chown %s /dev/uinput; chmod %s /dev/uinput" % (mode[1], mode[0]))
        if made_group:
            guest("groupdel net_bt_admin")
        guest("rm -f /tmp/ff-1.rpm /tmp/ff-2.rpm /tmp/sfos-flying-fish-*.rpm /tmp/ff-touch /tmp/ff-touch.log /tmp/ff-owner* /tmp/ff-app.log"
              " /tmp/ff-script-*")
        guest("rm -f %s/* /tmp/ff-absent/*; rmdir %s %s /tmp/ff-absent 2>/dev/null; true" % (t.HOME, t.HOME, "/tmp/ff-absent"))
    print("%d failed%s" % (len(net.failures), ": " + "; ".join(net.failures) if net.failures else ""))
    return 1 if net.failures else 0


if __name__ == "__main__":
    sys.exit(main())
