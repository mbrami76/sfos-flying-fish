#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the two programs as system
# services on the emulator, controlled over the system bus. The staged files are installed by
# hand as root and removed again. Only test data.
#
# Run: python3 -B tests/emulator/service/test_service.py STAGE-DIR [test_NAME...]
# STAGE-DIR holds "make install INSTALL_ROOT=..." of an i486 build. ff-owner of tests/emulator/owner
# has to be in /tmp on the emulator. The emulator must be running
# with its screen lit. /dev/uinput is given to the group "net_bt_admin" for the run; accounts,
# files, settings and the keyboard layout are put back. "install" and "remove" alone leave the
# files in place or take them away.
import hashlib
import os
import re
import subprocess
import struct
import sys
import tarfile
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "control"))

import test_control as t  # the field applications, the input helpers and the client
from test_control import check, guest, net

NAME = "it.michelebrami.sfos_flying_fish"
OBJECT = "/it/michelebrami/sfos_flying_fish"
HELPER = "sfos-flying-fish-helper"
NETD = "sfos-flying-fish-net"
UNITS = [HELPER + ".service", NETD + ".service", NETD + ".path"]
NET_USER = "phonemirror"
FORCE_KEY = "/apps/sfos-flying-fish/force-ascii"
STATE = "/var/lib/sfos-flying-fish-net"
RUN = "/run/sfos-flying-fish"
DROPINS = {
    HELPER + ".service": "[Service]\nExecStart=\nExecStart=/usr/libexec/sfos-flying-fish/%s"
                         " --interfaces eth0\n" % HELPER,
    NETD + ".service": "[Service]\nExecStart=\nExecStart=/usr/libexec/sfos-flying-fish/%s"
                       " --interfaces eth0\n" % NETD,
}
OWNER = "/tmp/ff-owner"  # tests/emulator/owner, copied there for the run
installed = []
passwords_seen = []


def files_of(stage):
    return sorted(os.path.relpath(os.path.join(d, n), stage) for d, _, names in os.walk(stage) for n in names)


def install(stage):
    names = files_of(stage)
    present = guest("cd / && ls -d %s 2>/dev/null; getent passwd %s" % (" ".join(names), NET_USER)).strip()
    if present:
        raise SystemExit("already on the emulator, nothing done:\n" + present)
    installed.extend(names)
    archive = os.path.join(tempfile.mkdtemp(prefix="ff-stage-"), "stage.tar")
    with tarfile.open(archive, "w") as tar:
        for name in names:  # files only: the modes of existing folders stay
            tar.add(os.path.join(stage, name), name,
                    filter=lambda i: setattr(i, "uid", 0) or setattr(i, "gid", 0)
                    or setattr(i, "uname", "root") or setattr(i, "gname", "root") or i)
    net.run(["scp"] + net.SSH_OPTIONS + net.control + ["-P", net.SSH_PORT, archive, "root@localhost:/tmp/ff-stage.tar"])
    print(guest("tar -xf /tmp/ff-stage.tar -C / && rm /tmp/ff-stage.tar &&"
                " groupadd -r %s && useradd -r -g %s -M -d %s -s /sbin/nologin %s &&"
                " systemd-tmpfiles --create /usr/lib/tmpfiles.d/sfos-flying-fish.conf &&"
                " chgrp 3001 /dev/uinput && chmod 660 /dev/uinput && echo installed"
                % (NET_USER, NET_USER, STATE, NET_USER)).strip())
    for unit, text in DROPINS.items():
        guest("mkdir -p /etc/systemd/system/%s.d && printf '%s' >/etc/systemd/system/%s.d/test.conf"
              % (unit, text.replace("\n", "\\n"), unit))
    guest("systemctl daemon-reload; systemctl reload dbus; sleep 1")


def remove(stage):
    guest("systemctl stop %s 2>/dev/null; systemctl reset-failed %s 2>/dev/null; true" % (" ".join(UNITS), " ".join(UNITS)))
    guest("cd / && rm -f %s; rmdir usr/libexec/sfos-flying-fish usr/share/sfos-flying-fish/web"
          " usr/share/sfos-flying-fish 2>/dev/null; true" % " ".join(files_of(stage)))
    guest("rm -rf %s %s %s; userdel %s; groupdel %s 2>/dev/null; chown root:root /dev/uinput; chmod 600 /dev/uinput"
          % (" ".join("/etc/systemd/system/%s.d" % u for u in DROPINS), STATE, RUN, NET_USER, NET_USER))
    guest("systemctl daemon-reload; systemctl reload dbus")
    left = guest("cd / && ls -d %s %s %s 2>/dev/null; getent passwd %s; getent group %s"
                 % (" ".join(files_of(stage)), STATE, RUN, NET_USER, NET_USER)).strip()
    check("removed: no file, folder or account left", not left, left)


# -- the bus ---------------------------------------------------------------------------------------

def call(method, args="", user="defaultuser", interface=NAME):
    send = ("dbus-send --system --print-reply --reply-timeout=20000 --dest=%s %s %s.%s %s 2>&1"
            % (NAME, OBJECT, interface, method, args))
    if user == "root":
        return guest(send)
    return guest("su %s -s /bin/sh -c '%s'" % (user, send))


def refused(reply):
    return "Error " in reply and "method return" not in reply


def status():
    reply = call("GetStatus")
    out = {}
    for key, value in re.findall(r'string "(\w+)"\s+variant\s+(string "[^"]*"|boolean \w+|array \[[^\]]*\])', reply):
        if value.startswith("string"):
            out[key] = value[8:-1]
        elif value.startswith("boolean"):
            out[key] = value.endswith("true")
        else:
            out[key] = re.findall(r'string "([^"]*)"', value)
    if out.get("password"):
        passwords_seen.append(out["password"])
    return out


def pid(name):
    return guest("pgrep -f '^/usr/libexec/sfos-flying-fish/%s'; true" % name).strip()


def listening():
    return ":8443" in guest("ss -ltn")


def journal():
    return guest("journalctl -u %s.service -u %s.service -u %s.path --no-pager -o cat" % (HELPER, NETD, NETD))


def wait_for(condition, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        if condition():
            return True
        time.sleep(0.3)
    return False


def owners():
    return guest("pgrep -f '^%s'; true" % OWNER).split()


def hold(log="/tmp/ff-owner.log"):
    """A caller of Start that stays on the bus; what the reply said is returned."""
    guest("su defaultuser -s /bin/sh -c '%s' >%s 2>&1 </dev/null &" % (OWNER, log))
    wait_for(lambda: guest("cat " + log).strip())
    return guest("cat " + log).strip()


def release():
    guest("pkill -f '^%s'; true" % OWNER)


def start():
    reply = hold()
    wait_for(listening)
    return reply


def session():
    s = t.login(status()["password"])
    t.drain(s, 1)
    return s


# -- tests -----------------------------------------------------------------------------------------

def test_nothing_before_start():
    check("installed, unused: no process", not pid(HELPER) and not pid(NETD))
    check("installed, unused: port closed", not listening())
    state = guest("for u in %s; do echo \"$u $(systemctl is-enabled $u) $(systemctl is-active $u)\"; done" % " ".join(UNITS))
    check("no unit enabled or active", state.count("static inactive") == 3, state.replace("\n", "; "))
    s = status()
    check("first call starts the privileged part only", bool(pid(HELPER)) and not pid(NETD) and not listening())
    check("status before Start", s.get("running") is False and s.get("password") == ""
          and s.get("connected") is False and s.get("peer") == "" and s.get("stopReason") == "none"
          and s.get("addresses") == ["10.0.2.15"] and s.get("version"), str(s))


def test_policy():
    start()
    secret = status()["password"]
    check("device user: status with the password", len(secret) == 11)
    for user in ("fftest", NET_USER):
        replies = [call(m, a, user) for m, a in (("GetStatus", ""), ("Start", ""), ("Stop", ""),
                                                 ("SetForceAscii", "boolean:true"))]
        check("%s: every method refused by the bus" % user,
              all(refused(r) and "AccessDenied" in r and "not allowed" not in r for r in replies)
              and not any(secret in r for r in replies), replies[0].strip()[:160])
    reply = call("GetStatus", user="root")
    check("root: refused", refused(reply) and secret not in reply, reply.strip()[:200])
    # The second line of defence: with a bus that lets root through, the program still refuses.
    extra = "/etc/dbus-1/system.d/zz-ff-test.conf"
    guest("printf '<busconfig><policy user=\"root\"><allow send_destination=\"%s\"/></policy></busconfig>\\n'"
          " >%s; systemctl reload dbus; sleep 1" % (NAME, extra))
    reply = call("GetStatus", user="root")
    guest("rm -f %s; systemctl reload dbus; sleep 1" % extra)
    check("let through by the bus, root is refused by the program", "not allowed" in reply
          and secret not in reply and "call-refused reason=1" in journal(), reply.strip()[:120])
    for user in ("fftest", NET_USER):
        r = call("Introspect", user=user, interface="org.freedesktop.DBus.Introspectable")
        check("%s: not even introspection" % user, refused(r), r.strip()[:120])
        r = guest("su %s -s /bin/sh -c 'dbus-send --system --print-reply --dest=org.freedesktop.DBus"
                  " /org/freedesktop/DBus org.freedesktop.DBus.RequestName string:%s uint32:2 2>&1'" % (user, NAME))
        check("%s: may not take the name" % user, refused(r), r.strip()[:120])
    for user in ("defaultuser", "fftest"):
        guest("rm -f /tmp/ff-sig-%s; su %s -s /bin/sh -c 'timeout 6 gdbus monitor --system --dest %s"
              " >/tmp/ff-sig-%s 2>&1' >/dev/null 2>&1 </dev/null &" % (user, user, NAME, user))
    time.sleep(1.5)
    call("Stop")
    time.sleep(5.5)
    mine, other = guest("cat /tmp/ff-sig-defaultuser"), guest("cat /tmp/ff-sig-fftest")
    guest("rm -f /tmp/ff-sig-*")
    check("device user hears StatusChanged, without any value", "StatusChanged ()" in mine and secret not in mine,
          mine.strip().split("\n")[-1])
    check("another user hears nothing", "StatusChanged" not in other and secret not in other,
          other.strip().replace("\n", " | ")[:200])
    reply = call("Introspect", interface="org.freedesktop.DBus.Introspectable")
    check("introspection lists the interface", all(m in reply for m in ("Start", "Stop", "GetStatus", "SetForceAscii", "StatusChanged")))


def test_start_stop():
    call("Stop")
    start()
    first = status()
    check("Start: the network part runs and listens", bool(pid(NETD)) and listening())
    start()
    check("Start twice: no error, same password", status()["password"] == first["password"] and listening())
    wait_for(lambda: status().get("fingerprint"))
    s = status()
    client = net.Socket()  # the certificate a browser is shown
    digest = hashlib.sha256(client.sock.getpeercert(True)).digest()
    client.sock.close()
    real = ":".join("%02X" % b for b in digest)
    check("fingerprint of the certificate", s.get("fingerprint") == real, s.get("fingerprint", "")[:23])
    check("address of the interface", s.get("addresses") == ["10.0.2.15"], str(s.get("addresses")))
    reply = call("Stop")
    check("Stop: port closed, socket gone", "method return" in reply
          and wait_for(lambda: not listening()) and guest("ls %s" % RUN).strip() == "")
    s = status()
    check("status after Stop", s["running"] is False and s["password"] == "" and s["stopReason"] == "requested", str(s))
    check("Stop twice: no error", "method return" in call("Stop"))
    for args in ("string:yes", "", "boolean:true boolean:true"):
        r = call("SetForceAscii", args)
        check("SetForceAscii %r: refused" % args, "InvalidArgs" in r, r.strip()[:120])
    check("unknown method refused", "UnknownMethod" in call("Reboot"))
    log = journal()
    check("calls and refusals logged by number", all(x in log for x in (
        "control-call method=1", "control-call method=2",
        "call-refused reason=2", "call-refused reason=3")))


def test_end_to_end():
    start()
    secret = status()["password"]
    s = t.login(secret)
    got = t.drain(s, 3)
    frames = t.frames(got)
    check("password from GetStatus: frames of the screen", frames and t.size(frames[-1]) == t.SCREEN,
          "%d frames" % len(frames))
    seen = status()
    check("status shows the client", seen["connected"] is True and seen["peer"] == "10.0.2.2", str(seen["peer"]))
    t.unlock(s)
    t.open_field("text", "paste", t.ACCENTS)
    t.drain(s, 1)
    t.text(s, t.ACCENTS)  # not ASCII: goes through the clipboard
    t.key(s, 5)
    t.drain(s, 4)
    log = t.field_log()
    check("text with accents equals the field", "equal=true" in log,
          " ".join(l.split(" - ")[-1] for l in log.split("\n") if "CHECK" in l))
    check("layout is us during the session", t.layout() == "'us'", t.layout())
    r = call("SetForceAscii", "boolean:true")
    modes = [m for m in t.drain(s, 2) if m and m[0] == 0x83]
    check("forced ASCII reaches the session", "method return" in r and modes and modes[-1] == b"\x83\x01\x01"
          and status()["textMode"] == "ascii" and status()["forceAscii"] is True, str([m.hex() for m in modes]))
    check("stored in the user's settings", t.as_user("dconf read %s" % FORCE_KEY).strip() == "true")
    s.close()
    check("status after the client left", wait_for(lambda: status().get("connected") is False))
    t.close_field()
    s = session()
    call("Stop")
    got = t.drain(s, 3)
    check("Stop with a client connected: BYE stopped", b"\x85\x00" in got and not listening())
    s.close()


# REQ-FUNC-004: the orientation asked by the page is set, and the phone's own comes back.
def test_orientation_from_the_page():
    key = "/lipstick/orientationLock"

    def lock():
        return t.as_user("dconf read %s" % key).strip()

    t.as_user("dconf write %s \\\"'dynamic'\\\"" % key)
    start()
    s = session()
    s.send(b"\x08\x02")
    check("landscape is set", wait_for(lambda: lock() == "'landscape'", 5), lock())
    s.send(b"\x08\x01")
    check("portrait is set", wait_for(lambda: lock() == "'portrait'", 5), lock())
    s.send(b"\x08\x00")
    check("the phone's own setting is back on request", wait_for(lambda: lock() == "'dynamic'", 5), lock())
    s.send(b"\x08\x02")
    wait_for(lambda: lock() == "'landscape'", 5)
    s.close()
    check("the phone's own setting is back after the session", wait_for(lambda: lock() == "'dynamic'", 5), lock())
    call("Stop")
    t.as_user("dconf reset %s" % key)


# REQ-FUNC-005, REQ-SEC-007: the phone overview, against the emulator's own numbers.
def test_phone_status():
    start()
    s = session()

    def statuses(seconds):
        return [m for m in t.drain(s, seconds) if m and m[0] == 0x86]

    check("no status before it is asked", not statuses(3))
    s.send(b"\x09\x01")
    got = statuses(5)
    check("one status at once, then every two seconds", 3 <= len(got) <= 4 and all(len(m) == 34 for m in got),
          str(len(got)))
    last = got[-1]
    data_free, data_total, root_free, root_total, used, total = struct.unpack(">6I", last[1:25])
    cpu, battery, charging, wifi, usb, mobile, other, signal, carrier = last[25:34]
    memory = int(guest("grep MemTotal /proc/meminfo").split()[1]) // 1024
    check("memory is the VM's own", total == memory and 0 < used < total, "%d of %d MiB, VM %d" % (used, total, memory))
    for name, path, free, size in (("user data", "/home", data_free, data_total), ("system", "/", root_free, root_total)):
        block, blocks = guest("stat -f -c '%%S %%b' %s" % path).split()
        check("%s storage is the VM's own" % name, size == int(block) * int(blocks) >> 20 and 0 < free <= size,
              "%d of %d MiB" % (free, size))
    check("processor load is a percentage", cpu <= 100, str(cpu))
    check("battery is unknown or a level", battery == 255 or battery <= 100, "%d, %d" % (battery, charging))
    check("the link to the page is told", carrier == 4 and other == 1, "carrier %d other %d" % (carrier, other))
    print("      wifi=%d usb=%d mobile=%d signal=%d" % (wifi, usb, mobile, signal))
    s.send(b"\x09\x00")
    t.drain(s, 0.5)
    check("no status after off", not statuses(5))
    s.send(b"\x09\x01")
    statuses(1)
    second = t.attempt(status()["password"])
    check("a second client is refused as busy", b"\x81\x03" in second, repr(second)[:60])
    s.close()
    call("Stop")


def set_layout(name):
    t.as_user("dconf write %s \\\"'%s'\\\"" % (t.LAYOUT, name))


def sent_by(s, value, gap):
    """Every character of value as a text of its own, gap seconds apart; ESC (key 5) at the end
    makes the field compare itself with expected.txt and empty itself."""
    for c in value:
        t.text(s, c)
        if gap:
            time.sleep(gap)


def field_result():
    log = t.field_log()
    return [l.split(" - ")[-1] for l in log.split("\n") if "CHECK" in l]


def refusals(messages):
    """The characters the page was told were not typed."""
    return sum(int.from_bytes(m[1:3], "big") for m in messages if m and m[0] == 0x84)


# REQ-FUNC-002: the defect of the phone test, texts bunched after a change of layout. The phone's
# layout is "it", so the first text switches it to "us" and waits; the texts that come meanwhile
# are joined, and one end is counted for each of them. Keys behind them must not be held for ever.
def test_bunched_texts_after_a_layout_change():
    set_layout("it")
    start()
    s = session()
    t.unlock(s)
    sentence = "Ciao, perche' e' cosi' facile? 123 + 456 = 579"
    t.open_field("text", "paste", sentence * 3)
    t.drain(s, 1)
    set_layout("it")  # the session set "us" when it started: the first text has to change it again
    time.sleep(1)
    for _ in range(3):
        sent_by(s, sentence, 0)
    t.key(s, 5)
    got = t.drain(s, 6)
    check("bunched characters: all arrived, none refused", "equal=true" in t.field_log() and not refusals(got),
          "%s refused %d" % (field_result(), refusals(got)))
    # a key behind joined texts is not held: texts, the End key, texts, after a change of layout
    t.close_field()
    t.open_field("text", "paste", "abcde")
    t.drain(s, 1)
    set_layout("it")
    time.sleep(1)
    for c in "abc":
        t.text(s, c)
    t.key(s, 11)
    t.text(s, "d")
    t.text(s, "e")
    t.key(s, 5)
    t.drain(s, 4)
    check("a key behind joined texts is sent, the texts after it arrive", "length=5 expected=5 equal=true"
          in t.field_log(), " ".join(field_result()))
    check("the session is still connected", wait_for(lambda: status().get("connected") is True, 2))
    s.close()
    t.close_field()
    wait_for(lambda: status().get("connected") is False)
    call("Stop")
    check("layout back to it after the session", wait_for(lambda: t.layout() == "'it'", 4), t.layout())


# T12b case A1: texts at 250 characters per second with an Enter among them. The phone types about
# 60 characters per second: what it cannot take is refused and told to the page, no key stays
# pressed and the session stays connected.
def test_typing_beyond_the_speed_limit():
    set_layout("it")
    start()
    s = session()
    t.unlock(s)
    t.open_field("text", "paste", "")
    t.drain(s, 1)
    sent = 0
    for _ in range(10):
        for c in "abcdefghij0123456789":
            t.text(s, c)
            sent += 1
            time.sleep(0.004)
        t.key(s, 1)
    got = t.drain(s, 15)
    lost = refusals(got)
    check("the session survived", wait_for(lambda: status().get("connected") is True, 2))
    check("what was not typed was reported", lost > 0 or "length=" in t.field_log(), "%d reported" % lost)
    # nothing is stuck: after the burst a text arrives, and a key works
    t.key(s, 5)
    t.drain(s, 2)
    t.close_field()
    t.open_field("text", "paste", "ok")
    t.drain(s, 1)
    t.text(s, "o")
    t.text(s, "k")
    t.key(s, 5)
    t.drain(s, 3)
    check("typing works after the burst", "equal=true" in t.field_log(), " ".join(field_result()))
    j = journal()
    check("the refusals are logged at most once a second", j.count("text-refused reason=2") <= 20,
          "%d lines" % j.count("text-refused reason=2"))
    s.close()
    t.close_field()
    wait_for(lambda: status().get("connected") is False)
    call("Stop")


# T12b case B4: ten short texts alternating between ASCII and other characters within one second;
# three seconds later a text is typed, and it has to arrive.
def test_burst_then_pause_then_text():
    set_layout("it")
    start()
    s = session()
    t.unlock(s)
    t.open_field("text", "paste", "")
    t.drain(s, 1)
    for i in range(10):
        t.text(s, ("a%d" if i % 2 == 0 else "\u00e9%d") % i)
        time.sleep(0.09)
    got = t.drain(s, 3)
    check("the burst is answered, with refusals at most for what did not fit", refusals(got) % 2 == 0)
    t.key(s, 5)  # compares and empties the field
    t.drain(s, 2)
    t.close_field()
    t.open_field("text", "paste", "after round 0.")
    t.drain(s, 1)
    for c in "after round 0.":
        t.text(s, c)
        time.sleep(0.05)
    t.key(s, 5)
    got = t.drain(s, 5)
    check("the text typed after the burst arrives, nothing refused", "equal=true" in t.field_log() and not refusals(got),
          "%s refused %d" % (field_result(), refusals(got)))
    s.close()
    t.close_field()
    wait_for(lambda: status().get("connected") is False)
    call("Stop")


def test_idle_exit():
    start()
    call("Stop")
    time.sleep(40)
    check("40 s after Stop: still there", bool(pid(HELPER)))
    time.sleep(25)
    check("65 s after Stop: both gone", not pid(HELPER) and not pid(NETD) and not listening(),
          "helper %r net %r" % (pid(HELPER), pid(NETD)))
    state = guest("systemctl is-active %s" % " ".join(UNITS)).split()
    check("units inactive", state == ["inactive"] * 3, str(state))
    s = status()
    check("forced ASCII kept by a new process", s.get("forceAscii") is True, str(s))
    check("SetForceAscii false", "method return" in call("SetForceAscii", "boolean:false")
          and status()["forceAscii"] is False)


def test_kill_helper():
    t.as_user("dconf write %s \\\"'de'\\\"" % t.LAYOUT)
    start()
    s = session()
    t.unlock(s)
    t.open_field("input", "touch")
    t.drain(s, 3)  # the virtual devices have settled
    t.touch(s, 0, 200, 700)
    t.drain(s, 1)
    before = pid(HELPER)
    check("before the kill: layout us, one contact down", t.layout() == "'us'" and " - press " in t.field_log())
    guest("kill -9 %s" % before)
    wait_for(lambda: pid(HELPER) not in ("", before), 15)
    time.sleep(3)
    log = t.field_log()
    print("     contact after the kill: %d pressed, %d released, %d cancelled" % (
        log.count(" - press "), log.count(" - release "), log.count(" - cancel ")))
    st = status()
    check("restarted by the unit, server stopped", pid(HELPER) not in ("", before) and st["running"] is False, str(st["running"]))
    check("port closed, network part not running", not listening() and not pid(NETD))
    check("layout restored at the start", t.layout() == "'de'", t.layout())
    s.close()
    release()
    reply = start()
    check("Start works again", reply == "owner=1" and listening())
    s = session()
    t.drain(s, 3)
    # The contact left down ends with the next touch of the same number, which it absorbs.
    for n, name in enumerate(("the next tap releases the contact left down", "the tap after it is a normal one")):
        t.tap(s, 300, 1000)
        t.drain(s, 2)
        log = t.field_log()
        check(name, (log.count(" - press "), log.count(" - release ")) == (1 + n, 1 + n),
              " | ".join(l.split(" - ")[-1] for l in log.split("\n") if "press" in l or "release" in l))
    s.close()
    t.close_field()
    t.as_user("dconf write %s \\\"'us'\\\"" % t.LAYOUT)


def test_kill_net():
    start()
    s = session()
    before, helper = pid(NETD), pid(HELPER)
    password = status()["password"]
    guest("kill -9 %s" % before)
    wait_for(lambda: pid(NETD) not in ("", before) and listening(), 15)
    check("network part restarted and listening", pid(NETD) not in ("", before) and listening())
    after = status()
    check("privileged part untouched: same server, client gone", pid(HELPER) == helper
          and after["running"] is True and after["password"] == password and after["connected"] is False, str(after["connected"]))
    s.close()
    call("Stop")


def test_owner():
    call("Stop")
    release()
    check("first caller of Start owns the run", start() == "owner=1" and listening())
    first = owners()
    secret = status()["password"]
    second = hold("/tmp/ff-owner2.log")
    check("Start while running: not the owner, same run", second == "owner=0" and status()["password"] == secret, second)
    guest("kill -9 %s" % [p for p in owners() if p not in first][0])
    time.sleep(2)
    check("the other caller leaves: the server stays", status()["running"] is True and listening())
    s = session()
    guest("kill -9 %s" % first[0])
    got = t.drain(s, 4)
    s.close()
    st = status()
    check("the owner is killed with a client: stopped, client told, port closed",
          b"\x85\x00" in got and st["running"] is False and wait_for(lambda: not listening()), str(st["running"]))
    check("reason of the stop", st["stopReason"] == "owner-gone" and st["password"] == "", st["stopReason"])
    check("logged by number", "server-stopped reason=4" in journal())
    call("Start")  # dbus-send leaves at once
    check("a caller that leaves at once: no server stays", wait_for(lambda: status()["running"] is False)
          and wait_for(lambda: not listening()))
    start()
    check("Stop from another caller", "method return" in call("Stop") and status()["running"] is False
          and status()["stopReason"] == "requested")
    release()
    time.sleep(1)
    check("the owner leaves while stopped: nothing changes", status()["stopReason"] == "requested")
    start()
    old = owners()[0]
    before = pid(HELPER)
    guest("kill -9 %s" % before)
    wait_for(lambda: pid(HELPER) not in ("", before), 15)
    time.sleep(2)
    hold("/tmp/ff-owner2.log")
    new = [p for p in owners() if p != old]
    guest("kill -9 %s" % old)
    time.sleep(2)
    check("a restarted service has no memory of the old owner", bool(new) and status()["running"] is True)
    guest("kill -9 %s" % new[0])
    check("the new owner ends its run", wait_for(lambda: status()["running"] is False))


def test_rights():
    start()
    s = session()
    s.send(b"\x04\x00\x03abc")
    t.drain(s, 1)
    for name in (HELPER, NETD):
        p = pid(name)
        out = guest("grep -E '^(Uid|Gid|Groups|CapInh|CapPrm|CapEff|CapBnd|CapAmb|NoNewPrivs|Seccomp)' /proc/%s/status" % p)
        print("     %s: %s" % (name, " | ".join(" ".join(l.split()) for l in out.strip().split("\n"))))
        values = {l.split(":")[0]: l.split(":")[1].split() for l in out.strip().split("\n")}
        caps = ["CapInh", "CapPrm", "CapEff", "CapAmb"] + (["CapBnd"])
        check("%s: not root, no capability at all" % name, "0" not in values["Uid"]
              and all(int(values[c][0], 16) == 0 for c in caps))
        if name == HELPER:
            check("helper: groups are privileged and net_bt_admin only",
                  values["Gid"] == ["995"] * 4 and values["Groups"] == ["3001"], str(values["Groups"]))
        else:
            check("net: its own account and group only", values["Uid"][0] == guest("id -u %s" % NET_USER).strip()
                  and values["Groups"] in ([], [values["Gid"][0]]), str(values["Groups"]))
        view = guest("cat /proc/%s/mountinfo | awk '$5==\"/\" || $5==\"/usr\" || $5==\"/home\" || $5==\"/tmp\""
                     " || $5==\"/dev\" || $5==\"/run/user\" || $5==\"/run/user/100000\" || $5==\"%s\" || $5==\"%s\""
                     " {split($6,o,\",\"); print $5 \":\" o[1]}' | sort -u | tr '\\n' ' '" % (p, RUN, STATE))
        print("     %s mounts: %s" % (name, view.strip()))
        inside = guest("cd /proc/%s/root && ls home 2>&1 | head -3; ls -A tmp | wc -l" % p)
        print("     %s sees in /home and /tmp: %s" % (name, inside.split()))
    modes = guest("stat -c '%%a %%U:%%G %%n' %s %s/link.sock %s %s/tls %s/tls/* %s/public %s/public/*"
                  % (RUN, RUN, STATE, STATE, STATE, STATE, STATE))
    print("     " + modes.strip().replace("\n", "\n     "))
    check("modes of folders, socket, key and fingerprint", all(x in modes for x in (
        "2750 defaultuser:phonemirror %s" % RUN, "660 defaultuser:phonemirror %s/link.sock" % RUN,
        "755 phonemirror:phonemirror %s" % STATE, "700 phonemirror:phonemirror %s/tls" % STATE,
        "600 phonemirror:phonemirror %s/tls/identity.pem" % STATE,
        "755 phonemirror:phonemirror %s/public" % STATE, "644 phonemirror:phonemirror %s/public/fingerprint" % STATE)))
    for user in ("fftest", "defaultuser"):
        r = guest("su %s -s /bin/sh -c 'ls %s %s/tls 2>&1'" % (user, RUN, STATE))
        check("%s: neither the key folder%s" % (user, " nor the socket folder" if user == "fftest" else ""),
              r.count("denied") == (2 if user == "fftest" else 1), r.strip().replace("\n", " | "))
    s.close()
    call("Stop")


def test_journal():
    log = journal()
    secrets = [p for p in passwords_seen] + [p.replace("-", "") for p in passwords_seen]
    check("journal: no password", secrets and not any(p in log for p in secrets), "%d searched" % len(set(passwords_seen)))
    check("journal: no typed text, no frame data", t.ACCENTS not in log and "Perch" not in log
          and "abc\n" not in log and "\xff\xd8" not in log)
    check("journal: the passwords of the run are nowhere in the whole journal",
          all(guest("journalctl --no-pager | grep -c -F -e '%s'; true" % p).strip() == "0" for p in set(secrets)))
    print("     journal events: " + ", ".join(sorted({l.split()[0] for l in log.split("\n") if l and l[0].islower()})))
    odd = [l for l in log.split("\n") if l and not l[0].islower() and not l.startswith(("Start", "Stop", NAME))]
    other = guest("journalctl -b --no-pager | grep -i -E 'flying|phonemirror' | grep -i -E 'unknown|ignor|fail|denied|seccomp' | tail -12")
    print("     other journal lines: %s\n%s" % (odd[:6], other.strip()))
    print("     verify: " + (guest("cd /usr/lib/systemd/system && systemd-analyze verify %s 2>&1 | grep -i flying;"
                                   " echo rc-done" % " ".join(UNITS)).strip().replace("\n", "\n     ")))


def main():
    stage = os.path.abspath(sys.argv[1])
    every = (test_nothing_before_start, test_policy, test_start_stop, test_end_to_end, test_orientation_from_the_page,
             test_phone_status,
             test_bunched_texts_after_a_layout_change, test_typing_beyond_the_speed_limit,
             test_burst_then_pause_then_text, test_idle_exit,
             test_kill_helper, test_kill_net, test_owner,
             test_rights, test_journal)
    which = sys.argv[2:]
    if which == ["install"]:
        install(stage)
        return 0
    if which == ["remove"]:
        remove(stage)
        return 1 if net.failures else 0
    saved = None
    try:
        saved = t.as_user("dconf read %s" % t.LAYOUT).strip().strip("'")
        if t.as_user("dconf read %s" % FORCE_KEY).strip():
            raise SystemExit("the forced ASCII setting is already there, nothing done")
        guest("mkdir -p %s %s; chown defaultuser %s; chmod 755 %s; useradd -M %s" % (t.DIR, t.HOME, t.HOME, t.DIR, t.USER))
        install(stage)
        net.forward(True)
        for test in every:
            if which and test.__name__ not in which:
                continue
            print("== " + test.__name__)
            started = time.time()
            try:
                test()
            except Exception as error:
                check(test.__name__ + " ran", False, repr(error))
                print(journal()[-1500:])
            print("   %.0f s" % (time.time() - started))
            sys.stdout.flush()
    finally:
        if installed:
            release()
            t.close_field()
            net.forward(False)
            t.as_user("dconf reset %s" % FORCE_KEY)
            remove(stage)
            t.as_user("dconf write %s \\\"'%s'\\\"" % (t.LAYOUT, saved) if saved else "dconf reset %s" % t.LAYOUT)
        guest("userdel %s; rm -rf %s %s" % (t.USER, t.DIR, t.HOME))
    print("%d failed%s" % (len(net.failures), ": " + "; ".join(net.failures) if net.failures else ""))
    return 1 if net.failures else 0


if __name__ == "__main__":
    sys.exit(main())
