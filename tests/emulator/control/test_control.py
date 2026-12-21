#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
# REQ-FUNC-003: the real network part and the real privileged part on the emulator, driven from
# the PC. Only test data.
#
# Run: python3 -B tests/emulator/control/test_control.py BUILD-DIR [test_NAME...]
# BUILD-DIR is an i486 build made with CONFIG+=emutests; the emulator must be running with its
# screen lit. /dev/uinput is given to the group "net_bt_admin" for the run, the phone's keyboard
# layout is changed and both are put back. test_thirty_failures takes over 20 minutes and runs
# only when named.
import os
import select
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, "..", "net"))

import test_net as net  # the WebSocket client and the access to the emulator
from test_net import HOST, check, guest, settle

DIR = "/tmp/ff-ctl"
DEVICE_HOME = "/home/%s" % "defaultuser"
HOME = DEVICE_HOME + "/ff-ctl"
LINK = DIR + "/link/link.sock"
USER = "fftest"
SESSION = ("XDG_RUNTIME_DIR=/run/user/100000 "
           "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/100000/dbus/user_bus_socket")
LAYOUT = "/desktop/lipstick-jolla-home/layout"
ACCENTS = "Perch\u00e9 cos\u00ec? \u00c0\u00e8\u00ec\u00f2\u00f9 \u00df \u03b1\u03b2 \u0436 \U0001F600 ok"
SHOTS = os.environ.get("FF_SHOTS") or tempfile.mkdtemp(prefix="ff-shots-")
SCREEN = (720, 1600)

passwords = []
helper_process = None


def as_user(command):
    return guest("su defaultuser -c \"%s %s\"" % (SESSION, command))


def helper_pid():
    return guest("pgrep -f '^%s/sfos-flying-fish-helper'" % DIR).strip()


def helper_log():
    return guest("cat %s/helper.log" % DIR)


def read_password(timeout=20):
    if not select.select([helper_process.stdout], [], [], timeout)[0]:
        return None
    line = helper_process.stdout.readline().decode().strip()
    if line:
        passwords.append(line)
    return line or None


def start_helper(gid=995, groups="--groups=3001"):
    """Starts the server; returns its password, which only ever travels on this pipe."""
    global helper_process
    stop_helper()
    command = ("chroot --userspec=100000:%d %s / env HOME=%s XDG_RUNTIME_DIR=/run/user/100000 "
               "%s/sfos-flying-fish-helper --link-socket %s --net-uid %d --net-gid %d --start-now "
               "2>>%s/helper.log | cat; echo helper-exit $? >>%s/helper.log" % (gid, groups, DEVICE_HOME, DIR, LINK, UID, GID, DIR, DIR))
    helper_process = subprocess.Popen(["ssh"] + net.SSH_OPTIONS + ["-o", "ControlPath=none", "-p", net.SSH_PORT,
                                      "root@localhost", command], stdout=subprocess.PIPE, bufsize=0)
    return read_password()


def stop_helper(signal="TERM"):
    global helper_process
    guest("pkill -%s -f '^%s/sfos-flying-fish-helper'; true" % (signal, DIR))
    if helper_process:
        try:
            helper_process.wait(10)
        except subprocess.TimeoutExpired:
            helper_process.kill()
        helper_process = None


def start_net(helper_gid=995):
    guest("pkill -f '^%s/sfos-flying-fish-net'; true" % DIR)
    time.sleep(0.3)
    guest("nohup %s/fake-helper --run-as %d %d %s/sfos-flying-fish-net --interfaces eth0 --web-dir %s/web"
          " --cert-dir %s/state/tls --public-dir %s/state/public --link-socket %s"
          " --helper-uid 100000 --helper-gid %d >>%s/net.log 2>&1 </dev/null &"
          % (DIR, UID, GID, DIR, DIR, DIR, DIR, LINK, helper_gid, DIR))
    time.sleep(2.5)


def listening():
    return ":8443" in guest("ss -ltn")


def fresh():
    """A new server: new password, rate limit at rest."""
    password = start_helper()
    for _ in range(20):
        if listening():
            break
        time.sleep(0.3)
    return password


def set_up(build):
    global UID, GID
    guest("rm -rf %s; mkdir -p %s/web %s/state %s/link; useradd -M %s; mkdir -p %s"
          % (DIR, DIR, DIR, DIR, USER, HOME))
    UID, GID = int(guest("id -u %s" % USER)), int(guest("id -g %s" % USER))
    files = [os.path.join(build, "net", "sfos-flying-fish-net"),
             os.path.join(build, "helper", "sfos-flying-fish-helper"),
             os.path.join(build, "tests", "emulator", "net", "fake-helper")]
    web = [os.path.join(ROOT, "web", n) for n in ("index.html", "style.css", "protocol.js", "input.js", "app.js")]
    for names, target in ((files, DIR), (web, DIR + "/web")):
        net.run(["scp"] + net.SSH_OPTIONS + net.control + ["-P", net.SSH_PORT] + names + ["root@localhost:" + target])
    # The link's folder gives the socket the group of the network part: the helper needs no
    # group for it.
    guest("chmod 755 %s %s/web; chmod 644 %s/web/*; chown %d %s/state; chown 100000:%d %s/link;"
          " chmod 2750 %s/link; chgrp 3001 /dev/uinput; chmod 660 /dev/uinput; chown defaultuser %s"
          % (DIR, DIR, DIR, UID, DIR, GID, DIR, DIR, HOME))
    net.forward(True)


def clean_up(layout):
    close_field()
    stop_helper()
    guest("pkill -f '^%s/sfos-flying-fish-net'; true" % DIR)
    as_user("dconf write %s \\\"%s\\\"" % (LAYOUT, layout) if layout else "dconf reset %s" % LAYOUT)
    guest("userdel %s; rm -rf %s %s; chown root:root /dev/uinput; chmod 600 /dev/uinput" % (USER, DIR, HOME))
    net.forward(False)


# -- the client ----------------------------------------------------------------------------------

def login(password):
    s = net.Socket()
    s.auth(password)
    result = s.receive()
    if result != b"\x81\x00":
        raise AssertionError("login failed: %r" % result)
    return s


def attempt(password):
    s = net.Socket()
    s.auth(password)
    got = s.rest()
    s.close()
    return got


def drain(s, seconds):
    """Collects messages for a time, acknowledging frames."""
    got, end = [], time.time() + seconds
    while time.time() < end:
        try:
            m = s.receive(max(0.05, end - time.time()))
        except TimeoutError:
            break
        if m is None:
            got.append(None)
            break
        if m[0] == 0x82:
            s.send(b"\x05" + m[1:5])
        got.append(m)
    return got


def frames(messages):
    return [m for m in messages if m and m[0] == 0x82]


def size(frame):
    return struct.unpack(">HH", frame[5:9])


def touch(s, phase, x, y, contact=0):
    s.send(bytes([2, contact, phase]) + struct.pack(">HH", round(x * 65535 / (SCREEN[0] - 1)),
                                                    round(y * 65535 / (SCREEN[1] - 1))))


def tap(s, x, y):
    touch(s, 0, x, y)
    time.sleep(0.1)
    touch(s, 2, x, y)


def key(s, code, mods=0, action=None):
    for a in (0, 1) if action is None else (action,):
        s.send(bytes([3, code, a, mods]))


def text(s, value):
    data = value.encode()
    s.send(b"\x04" + struct.pack(">H", len(data)) + data)


def save(frame, name):
    with open(os.path.join(SHOTS, name + ".jpg"), "wb") as handle:
        handle.write(frame[9:])


# -- the test field on the emulator ----------------------------------------------------------------

def open_field(kind, mode, expected=""):
    """One of the pages of the earlier emulator tests, as an application of the device user."""
    close_field()
    source = os.path.join(ROOT, "tests", "emulator", kind, "field.qml")
    with open(source, encoding="utf-8") as handle:
        qml = handle.read()
    default = 'property string mode: "%s"' % ("paste" if kind == "text" else "text")
    local = tempfile.mkdtemp(prefix="ff-qml-")
    with open(os.path.join(local, "field.qml"), "w", encoding="utf-8") as handle:
        handle.write(qml.replace(default, 'property string mode: "%s"' % mode))
    with open(os.path.join(local, "expected.txt"), "w", encoding="utf-8") as handle:
        handle.write(expected)
    net.run(["scp"] + net.SSH_OPTIONS + net.control + ["-P", net.SSH_PORT, os.path.join(local, "field.qml"),
             os.path.join(local, "expected.txt"), "root@localhost:" + HOME])
    guest("chmod 644 %s/*; rm -f %s/field.log" % (HOME, DIR))
    guest("nohup su defaultuser -c \"%s QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=/run/display/wayland-0"
          " QML_XHR_ALLOW_FILE_READ=1 QT_LOGGING_TO_CONSOLE=1 /usr/bin/qmlscene %s/field.qml\" >%s/field.log 2>&1 </dev/null &"
          % (SESSION, HOME, DIR))
    time.sleep(5)


def close_field():
    guest("pkill -f '^/usr/lib/qt5/bin/qmlscene %s/'; true" % HOME)
    time.sleep(0.5)


def field_log():
    return guest("cat %s/field.log" % DIR)


def unlock(s):
    """The lock screen goes away with a swipe from the edge."""
    drain(s, 1)
    touch(s, 0, 0, 800)
    for x in range(60, 660, 60):
        touch(s, 1, x, 800)
        time.sleep(0.03)
    touch(s, 2, 660, 800)
    drain(s, 2)


# -- tests -----------------------------------------------------------------------------------------

def test_login():
    password = fresh()
    check("password shown once, as xxx-xxx-xxx", password is not None and len(password) == 11 and password[3] + password[7] == "--")
    ids = guest("for p in $(pgrep -f '^%s/sfos-flying-fish-'); do tr '\\0' ' ' </proc/$p/cmdline | cut -d' ' -f1;"
                " grep -E '^(Uid|Gid|Groups|CapEff)' /proc/$p/status; done; id %s" % (DIR, USER))
    print("     " + ids.strip().replace("\t", " ").replace("\n", " | "))
    sock = guest("stat -c '%%a %%u %%g' %s" % LINK).strip()
    check("link socket 0660, group of the network part", sock == "660 100000 %d" % GID, sock)
    check("wrong password: result, then close", attempt("zzzz-zzzz") == [b"\x81\x01"])
    s = net.Socket()
    s.send(bytes([1, 2, len(password)]) + password.encode())
    got = s.rest()
    check("wrong version: unsupported", got == [b"\x81\x04"], str(got))
    s = login(password.upper().replace("-", ""))
    got = drain(s, 3)
    first = frames(got)
    check("login (upper case, no hyphen) gets the text mode and a frame", b"\x83\x00\x00" in got and first
          and size(first[0]) == SCREEN, "%d frames, %s" % (len(first), first and size(first[0])))
    if first:
        save(first[-1], "login")
    other = net.Socket()
    other.auth(password)
    got = other.rest()
    check("second client while one is in: busy", got == [b"\x81\x03"])
    for who, command in (("as the network part, second connection", "%s/fake-helper --run-as %d %d %s/fake-helper"
                          " --connect %s" % (DIR, UID, GID, DIR, LINK)),
                         ("as root", "%s/fake-helper --connect %s" % (DIR, LINK)),
                         ("as the device user", "%s/fake-helper --run-as 100000 995 %s/fake-helper --connect %s"
                          % (DIR, DIR, LINK))):
        out = guest("timeout 5 " + command).strip()
        check("link connection %s: not served" % who, out in ("closed", "connect failed"), out)
    check("the session is untouched by them", None not in drain(s, 0.5))
    s.close()
    settle()
    log = helper_log()
    check("client gone logged with the peer", "client-gone peer=10.0.2.2" in log)


def test_schedule():
    password = fresh()
    seen = []
    for wait in (0, 0, 0, 0, 1.1, 2.1):
        time.sleep(wait)
        seen.append(attempt("zzzz-zzzz")[0])
        if len(seen) >= 4:
            seen.append(attempt(password)[0])
    print("     " + " ".join(m.hex() for m in seen))
    wanted = [b"\x81\x01"] * 4 + [b"\x81\x02\x00\x01", b"\x81\x01", b"\x81\x02\x00\x02", b"\x81\x01",
                                  b"\x81\x02\x00\x04"]
    check("schedule: 3 free, then 1, 2, 4 s; the right password is refused during a wait", seen == wanted)
    time.sleep(4.2)
    s = login(password)
    check("after the wait the right password enters", True)
    s.close()
    settle()
    check("success resets", attempt("zzzz-zzzz") == [b"\x81\x01"] and attempt("zzzz-zzzz") == [b"\x81\x01"])


def test_parallel():
    fresh()
    results, lock = [], threading.Lock()
    gate = threading.Barrier(20)

    def one():
        try:
            gate.wait()
            s = net.Socket()
            s.auth("guess-000")
            answer = s.rest(30)
            s.close()
        except (EOFError, OSError, threading.BrokenBarrierError):
            answer = None
        with lock:
            results.append(answer)

    threads = [threading.Thread(target=one) for _ in range(20)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(60)
    admitted = [r for r in results if r is not None]
    answered = [r for r in admitted if len(r) == 1 and r[0][0] == 0x81]
    log = helper_log().split("server-started")[-1].split("\n")
    names = [line.split()[0] for line in log if line.startswith(("client-connected", "auth-", "client-gone"))]
    orderly = all(n == ("client-connected" if i % 3 == 0 else "client-gone" if i % 3 == 2 else n)
                  for i, n in enumerate(names))
    check("20 logins at once: each admitted one gets a result, one at a time", admitted and admitted == answered
          and orderly and "protocol-error" not in "\n".join(log),
          "%d admitted (4 per address), results %s" % (len(admitted), sorted(r[0].hex() for r in answered)))


def test_text_and_input():
    password = fresh()
    s = login(password)
    unlock(s)
    open_field("text", "paste", ACCENTS)
    got = drain(s, 1)
    text(s, ACCENTS)
    key(s, 5)  # Escape behind the text: the page compares what is in the field by then
    drain(s, 4)
    log = field_log()
    check("text with accents, then a key: the field equals the text", "equal=true" in log,
          " ".join(l.split(" - ")[-1] for l in log.split("\n") if "CHECK" in l))
    text(s, "plain ascii 123")
    drain(s, 2)
    shot = frames(drain(s, 0.5) or [])
    open_field("input", "touch")
    got = drain(s, 1)
    if frames(got):
        save(frames(got)[-1], "field")
    tap(s, 100, 600)
    tap(s, 600, 1200)
    drain(s, 2)
    log = field_log()
    check("taps arrive at their pixels", all(x in log for x in ("press id=", "x=100 y=600", "x=600 y=1200")),
          " | ".join(l.split(" - ")[-1] for l in log.split("\n") if "press" in l or "release" in l))
    open_field("input", "keys")
    drain(s, 1)
    key(s, 1)
    key(s, 4, 1)
    key(s, 6, 2)
    drain(s, 2)
    log = field_log()
    check("keys arrive", all(x in log for x in ("key=0x1000004", "key=0x1000002", "key=0x1000012")),
          " | ".join(l.split(" - ")[-1] for l in log.split("\n") if "press key" in l))
    s.close()
    close_field()


def test_paste_refused():
    password = fresh()
    s = login(password)
    unlock(s)
    open_field("text", "refuse")
    drain(s, 1)
    text(s, "a\u00e9\u20acb")
    got = drain(s, 4)
    check("refused paste: ASCII mode and the number not typed", b"\x83\x01\x02" in got and b"\x84\x00\x01" in got,
          " ".join(m.hex() for m in got if m and m[0] in (0x83, 0x84)))
    s.send(b"\x07")
    got = drain(s, 1)
    check("TEXT_RESET answers with TEXT_MODE unicode", b"\x83\x00\x00" in got)
    s.close()
    close_field()


def cpu_ticks():
    return int(guest("awk '{print $14+$15}' /proc/%s/stat" % helper_pid()))


def layout():
    return as_user("dconf read %s" % LAYOUT).strip()


def test_scale_and_idle():
    password = fresh()
    s = login(password)
    unlock(s)
    open_field("input", "touch")
    drain(s, 2)
    s.send(b"\x06\x32")
    got = frames(drain(s, 2))
    check("STREAM_SETTINGS 50 halves the picture", got and size(got[-1]) == (360, 800),
          got and "%s, %d bytes" % (size(got[-1]), len(got[-1])))
    s.send(b"\x06\x64")
    drain(s, 3)
    before = cpu_ticks()
    got = frames(drain(s, 20))
    check("still screen: no frames, idle", len(got) <= 1 and cpu_ticks() - before <= 5,
          "%d frames, %d ticks in 20 s" % (len(got), cpu_ticks() - before))
    s.close()
    close_field()
    settle(1)
    before = cpu_ticks()
    time.sleep(10)
    check("no client: idle", cpu_ticks() - before <= 1, "%d ticks in 10 s" % (cpu_ticks() - before))


def test_kill_client():
    as_user("dconf write %s \\\"'de'\\\"" % LAYOUT)
    password = fresh()
    check("layout before a session", layout() == "'de'", layout())
    s = login(password)
    unlock(s)
    open_field("input", "touch")
    drain(s, 1)
    check("layout during a session", layout() == "'us'", layout())
    touch(s, 0, 200, 700)
    touch(s, 0, 500, 900, 1)
    drain(s, 1)
    s.sock.close()  # gone with two contacts down
    time.sleep(2)
    log = field_log()
    pressed, lifted = log.count(" - press "), log.count(" - release ") + log.count(" - cancel ")
    check("client killed mid-touch: nothing stays pressed", pressed == 2 and lifted == 2,
          "%d pressed, %d lifted" % (pressed, lifted))
    check("layout restored", layout() == "'de'", layout())

    s = login(password)
    open_field("input", "keys")
    drain(s, 1)
    key(s, 6, 1, action=0)  # Shift+Left held
    drain(s, 1)
    s.sock.close()
    time.sleep(2)
    log = field_log()
    down, up = log.count(" - press key"), log.count(" - release key")
    time.sleep(3)
    later = field_log()
    # A held key repeats, so the counts are not fixed: they match and no longer grow.
    check("client killed with keys held: released",
          down >= 2 and down == up and later.count(" key=0x") == down + up,
          "%d down, %d up, %d lines 3 s later" % (down, up, later.count(" key=0x")))
    check("both held keys were released",
          all(" - release key=" + k in later for k in ("0x1000020", "0x1000012")))

    s = login(password)
    open_field("input", "text")
    drain(s, 1)
    for _ in range(2):
        text(s, "abcdefghij" * 400)
    drain(s, 4)
    s.sock.close()
    time.sleep(2)
    first = field_log().count(" - TEXT ")
    time.sleep(4)
    second = field_log().count(" - TEXT ")
    check("client killed mid-text: typing stops", 0 < first == second, "%d characters, then %d" % (first, second))
    check("layout restored after text", layout() == "'de'", layout())
    before = cpu_ticks()
    time.sleep(10)
    check("capture stopped: idle", cpu_ticks() - before <= 1, "%d ticks in 10 s" % (cpu_ticks() - before))
    log = helper_log().split("server-started")[-1]
    check("capture and input stopped each time", log.count("capture-started") == log.count("capture-stopped") == 3
          and log.count("input-started") == log.count("input-stopped") == 3)
    close_field()
    as_user("dconf write %s \\\"'us'\\\"" % LAYOUT)


def test_stop_and_restart():
    password = fresh()
    s = login(password)
    drain(s, 3)
    guest("kill -USR1 %s" % helper_pid())
    got = drain(s, 5)
    check("stop() during a session: BYE stopped", b"\x85\x00" in got, str([m.hex()[:8] for m in got if m]))
    settle(1.5)
    check("stopped: no socket, no listener, layout restored",
          guest("ls %s/link" % DIR).strip() == "" and not listening() and layout() in ("'us'", ""))
    guest("kill -USR2 %s" % helper_pid())
    again = read_password()
    settle(2.5)
    check("started again: another password, listener back", again and again != password and listening())
    check("the old password is wrong", attempt(password) == [b"\x81\x01"])
    s = login(again)
    drain(s, 3)
    guest("kill -TERM %s" % helper_pid())
    got = drain(s, 5)
    helper_process.wait(10)
    settle(1.5)
    check("SIGTERM with a session: BYE shutting down, process ends", b"\x85\x02" in got and helper_pid() == "")
    log = helper_log()
    check("released on SIGTERM", "server-stopped reason=3" in log and not listening(), log.strip().split("\n")[-1])
    check("helper gone: net listens again only with the helper", not listening())
    password = fresh()
    check("helper restarted: listener back", listening())
    s = login(password)
    s.close()
    stop_helper("KILL")
    settle(1.5)
    check("helper killed: listener closed", not listening())


def test_no_privileged_group():
    stop_helper()
    start_net(100000)
    password = start_helper(gid=100000)
    settle(2)
    s = login(password)
    got = drain(s, 5)
    check("capture refused: session ends with BYE", b"\x85\x02" in got and not frames(got))
    log = helper_log()
    check("logged by reason number", "session-failed module=1 reason=2" in log)
    s.close()
    stop_helper()
    start_net()


def test_environment():
    stop_helper()
    for name, env in (("HOME", "HOME=/root XDG_RUNTIME_DIR=/run/user/100000"),
                      ("XDG_RUNTIME_DIR", "HOME=" + DEVICE_HOME)):
        out = guest("env -u XDG_RUNTIME_DIR chroot --userspec=100000:995 --groups=3001 / env %s timeout 20 "
                    "%s/sfos-flying-fish-helper --start-now 2>&1; echo exit $?" % (env, DIR))
        check("missing %s is told and ends the program" % name,
              "environment-missing: " + name in out and "exit 1" in out, out.strip().replace("\n", " | "))


def fds_and_rss():
    pid = helper_pid()
    return (int(guest("ls /proc/%s/fd | wc -l" % pid)),
            int(guest("awk '/VmRSS/{print $2}' /proc/%s/status" % pid)))


def test_twenty_sessions():
    password = fresh()
    s = login(password)
    unlock(s)
    s.close()
    open_field("text", "paste")
    settle(1)
    seen = []
    for n in range(20):
        s = login(password)
        drain(s, 2.2)
        tap(s, 360, 500)
        text(s, "\u00e9t\u00e9 %d " % n)
        key(s, 1)
        drain(s, 1.2)
        s.close()
        settle(0.5)
        seen.append(fds_and_rss())
    print("     (descriptors, VmRSS KiB): %s" % seen)
    check("20 sessions: descriptors constant", len({f for f, _ in seen[1:]}) == 1)
    check("20 sessions: memory settles", seen[-1][1] - seen[9][1] < 1024, "%d to %d KiB" % (seen[9][1], seen[-1][1]))
    close_field()


def test_password_nowhere():
    """Last: looks for every password of this run."""
    if not passwords:
        fresh()
    patterns = "".join("%s\n%s\n" % (p, p.replace("-", "")) for p in passwords)
    # The patterns go through standard input, so that they are on no command line.
    command = ["ssh"] + net.SSH_OPTIONS + net.control + ["-p", net.SSH_PORT, "root@localhost"]
    pid = helper_pid()
    where = "/var /run /tmp /proc/%s/cmdline /proc/%s/environ" % (pid, pid) if pid else "/var /run /tmp"
    r = net.run(command + ["grep -r -i -a -l -F -f - --devices=skip %s 2>/dev/null; echo status $?" % where],
                input=patterns)
    check("no password in any file under /var, /run, /tmp, the command line or the environment",
          r.stdout.strip() in ("status 1", "status 2"),
          "%d passwords searched; %s" % (len(passwords), r.stdout.strip().replace("\n", " ")))
    # The search itself would find a password that is there.
    r = net.run(command + ["cat >/tmp/ff-ctl/planted; grep -r -l -F -f /tmp/ff-ctl/planted /tmp/ff-ctl/planted;"
                           " rm /tmp/ff-ctl/planted"], input=patterns)
    check("the search finds a planted one", "planted" in r.stdout)
    events = sorted({l.split()[0] for l in helper_log().split("\n") if l})
    print("     helper log events: " + ", ".join(events))


def test_thirty_failures():
    password = fresh()
    start = time.time()
    for n in range(1, 31):
        got = attempt("zzzz-zzzz")
        while got and got[0][:2] == b"\x81\x02":
            time.sleep(struct.unpack(">H", got[0][2:4])[0] + 0.1)
            got = attempt("zzzz-zzzz")
        if got != [b"\x81\x01"]:
            check("failure %d answered" % n, False, str(got))
            return
    settle(2)
    log = helper_log().split("server-started")[-1]
    check("30 failures stop the server", "server-stopped reason=2" in log and not listening()
          and guest("ls %s/link" % DIR).strip() == "",
          "after %.0f s, %d wrong passwords logged" % (time.time() - start, log.count("auth-wrong-password")))
    check("then the right password gets nothing", password is not None and not listening())


def main():
    build = sys.argv[1]
    every = (test_login, test_schedule, test_parallel, test_text_and_input, test_paste_refused,
             test_scale_and_idle, test_kill_client, test_stop_and_restart, test_no_privileged_group,
             test_environment, test_twenty_sessions, test_password_nowhere)
    which = sys.argv[2:]
    tests = [t for t in every + (test_thirty_failures,) if (t.__name__ in which if which else t in every)]
    saved = None
    try:
        saved = as_user("dconf read %s" % LAYOUT).strip().strip("'")
        set_up(build)
        start_net()
        for test in tests:
            print("== " + test.__name__)
            started = time.time()
            try:
                test()
            except Exception as error:
                check(test.__name__ + " ran", False, repr(error))
                print(guest("tail -8 %s/net.log; tail -8 %s/helper.log" % (DIR, DIR)))
            print("   %.0f s" % (time.time() - started))
            sys.stdout.flush()
    finally:
        clean_up(saved)
    print("%d failed%s" % (len(net.failures), ": " + "; ".join(net.failures) if net.failures else ""))
    print("pictures: " + SHOTS)
    return 1 if net.failures else 0


if __name__ == "__main__":
    sys.exit(main())
