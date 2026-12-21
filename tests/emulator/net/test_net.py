#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-001, REQ-SEC-002, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-CONN-001, REQ-CONN-002,
# REQ-COMP-001: the network part on the emulator, driven from the PC, with the fake helper.
#
# Run: python3 -B tests/emulator/net/test_net.py BUILD-DIR [tests|browser|test_NAME...]
# BUILD-DIR is an i486 build made with CONFIG+=emutests; the emulator must be running. The PC
# reaches the emulator through two port forwardings of its first network adapter, added and
# removed here. Everything made on the emulator is removed again.
import base64
import http.server
import os
import re
import select
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "tests", "web"))

# A second emulator (a copy of the virtual machine) is named here, so that tests can run beside others.
VM = os.environ.get("FF_VM", "SailfishOS-5.1.0.11")
SSH_PORT = os.environ.get("FF_SSH_PORT", "2223")
KEY = os.path.expanduser("~/SailfishOS/vmshare/ssh/private_keys/sdk")
SSH_OPTIONS = ["-i", KEY, "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
               "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=20", "-o", "ControlMaster=auto",
               "-o", "ControlPersist=60"]
INTERFACE, ADDRESS, SECOND = "eth0", "10.0.2.15", "10.0.2.99"
HOST = ADDRESS + ":8443"
PORT, SECOND_PORT = 18443, 18444
DIR = "/tmp/ff-net-test"
USER = "fftest"
PASSWORD = "abcd-2345"
TOUCH = bytes([2, 0, 0, 0, 1, 0, 1])

failures = []
control = ["-o", "ControlPath=%s/ssh-%%C" % tempfile.mkdtemp(prefix="ff-")]


def check(name, condition, evidence=""):
    print("%s %s%s" % ("PASS" if condition else "FAIL", name, " -- %s" % evidence if evidence else ""))
    if not condition:
        failures.append(name)
    sys.stdout.flush()


def run(command, **options):
    return subprocess.run(command, capture_output=True, text=True, timeout=60, **options)


def guest(command):
    return run(["ssh"] + SSH_OPTIONS + control + ["-p", SSH_PORT, "root@localhost", command]).stdout


def guest_log(name):
    return guest("cat %s/%s.log" % (DIR, name))


def start_helper(delay=0):
    stop("fake-helper " + DIR)
    guest("nohup %s/fake-helper %s/link.sock %s/frame.jpg %d >%s/helper.log 2>&1 </dev/null &"
          % (DIR, DIR, DIR, delay, DIR))


def start_net(helper_uid=0):
    stop("sfos-flying-fish-net")
    uid = guest("id -u %s" % USER).strip()
    gid = guest("id -g %s" % USER).strip()
    guest("nohup %s/fake-helper --run-as %s %s %s/sfos-flying-fish-net --interfaces %s --web-dir %s/web"
          " --cert-dir %s/state/tls --public-dir %s/state/public --link-socket %s/link.sock"
          " --helper-uid %d --helper-gid 0 >%s/net.log 2>&1 </dev/null &"
          % (DIR, uid, gid, DIR, INTERFACE, DIR, DIR, DIR, DIR, helper_uid, DIR))
    time.sleep(2.5)


def stop(what):
    guest("pkill -f '^%s/%s' ; true" % (DIR, what.split()[0]))
    time.sleep(0.3)


def forward(add):
    rules = [("fftest1", PORT, ADDRESS), ("fftest2", SECOND_PORT, SECOND)]
    for name, port, target in rules:
        if add:
            run(["VBoxManage", "controlvm", VM, "natpf1",
                 "%s,tcp,127.0.0.1,%d,%s,8443" % (name, port, target)])
        else:
            run(["VBoxManage", "controlvm", VM, "natpf1", "delete", name])


def set_up(build):
    jpeg = os.path.join(tempfile.mkdtemp(prefix="ff-"), "frame.jpg")
    from PIL import Image, ImageDraw
    picture = Image.new("RGB", (180, 400), (20, 90, 160))
    ImageDraw.Draw(picture).rectangle((30, 60, 150, 200), fill=(240, 180, 30))
    picture.save(jpeg)
    guest("mkdir -p %s/web %s/state && useradd -M %s" % (DIR, DIR, USER))
    files = [os.path.join(build, "net", "sfos-flying-fish-net"),
             os.path.join(build, "tests", "emulator", "net", "fake-helper"), jpeg]
    web = [os.path.join(ROOT, "web", n) for n in
           ("index.html", "style.css", "protocol.js", "input.js", "app.js")]
    for names, target in ((files, DIR), (web, DIR + "/web")):
        run(["scp"] + SSH_OPTIONS + control + ["-P", SSH_PORT] + names + ["root@localhost:" + target])
    guest("chmod 755 %s %s/web; chmod 644 %s/web/* %s/frame.jpg; chown %s %s/state"
          % (DIR, DIR, DIR, DIR, USER, DIR))
    forward(True)
    start_helper()
    start_net()


def clean_up():
    stop("sfos-flying-fish-net")
    stop("fake-helper")
    guest("ip addr del %s/24 dev %s 2>/dev/null; userdel %s; rm -rf %s" % (SECOND, INTERFACE, USER, DIR))
    forward(False)


def tls_context():
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.check_hostname = False
    context.verify_mode = ssl.CERT_NONE
    return context


def connect(port=PORT, timeout=8):
    raw = socket.create_connection(("127.0.0.1", port), timeout)
    try:
        return tls_context().wrap_socket(raw)
    except OSError:
        raw.close()
        raise


def read_all(sock):
    data = b""
    try:
        while True:
            part = sock.recv(65536)
            if not part:
                break
            data += part
    except OSError:
        pass
    return data


def exchange(request, port=PORT):
    """Sends bytes and returns everything that comes back until the close."""
    try:
        sock = connect(port)
        sock.sendall(request if isinstance(request, bytes) else request.encode())
        data = read_all(sock)
        sock.close()
        return data
    except OSError:
        return b""


def request(path="/", method="GET", host=HOST, extra=""):
    return "%s %s HTTP/1.1\r\nHost: %s\r\n%s\r\n" % (method, path, host, extra)


def status(reply):
    return reply.split(b"\r\n")[0].decode(errors="replace")


class Socket:
    def __init__(self, host=HOST, origin=None, path="/ws", port=PORT):
        origin = "https://" + host if origin is None else origin
        self.sock = connect(port)
        self.buffer = b""
        self.closed_with = None
        self.pong = True
        head = ("GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n%s"
                "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\n\r\n"
                % (path, host, "Origin: %s\r\n" % origin if origin else "",
                   base64.b64encode(os.urandom(16)).decode()))
        self.sock.sendall(head.encode())
        while b"\r\n\r\n" not in self.buffer:
            part = self.sock.recv(4096)
            if not part:
                raise EOFError("no upgrade")
            self.buffer += part
        head, self.buffer = self.buffer.split(b"\r\n\r\n", 1)
        if b" 101 " not in head:
            raise EOFError(status(head))

    def raw(self, data):
        self.sock.sendall(data)

    def frame(self, payload, opcode=2, first=0x80, masked=True):
        n, mask = len(payload), os.urandom(4) if masked else b""
        bit = 0x80 if masked else 0
        if n < 126:
            head = bytes([first | opcode, bit | n])
        else:
            head = bytes([first | opcode, bit | 126]) + struct.pack(">H", n)
        if masked:
            payload = bytes(c ^ mask[i & 3] for i, c in enumerate(payload))
        self.raw(head + mask + payload)

    def send(self, message):
        self.frame(message)

    def auth(self, password=PASSWORD):
        self.send(bytes([1, 1, len(password)]) + password.encode())

    def receive(self, timeout=8):
        """The next binary message; None at the end. Pings are answered unless told not to."""
        end = time.time() + timeout
        while True:
            b = self.buffer
            if len(b) >= 2:
                n, at = b[1] & 0x7F, 2
                if n == 126 and len(b) >= 4:
                    n, at = struct.unpack(">H", b[2:4])[0], 4
                elif n == 127 and len(b) >= 10:
                    n, at = struct.unpack(">Q", b[2:10])[0], 10
                elif n >= 126:
                    n = 1 << 62
                if len(b) >= at + n:
                    opcode, payload, self.buffer = b[0] & 0x0F, b[at:at + n], b[at + n:]
                    if opcode == 2:
                        return payload
                    if opcode == 9 and self.pong:
                        self.frame(payload, 10)
                    if opcode == 8:
                        self.closed_with = struct.unpack(">H", payload[:2])[0] if payload else 0
                        return None
                    continue
            self.sock.settimeout(max(0.01, end - time.time()))
            try:
                part = self.sock.recv(1 << 20)
            except socket.timeout:
                raise TimeoutError("nothing received")
            except OSError:
                return None
            if not part:
                return None
            self.buffer += part

    def until(self, kind, timeout=8):
        while True:
            m = self.receive(timeout)
            if m is None or m[0] == kind:
                return m

    def rest(self, timeout=8):
        """All messages up to the close."""
        messages = []
        while True:
            m = self.receive(timeout)
            if m is None:
                return messages
            messages.append(m)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def login():
    s = Socket()
    s.auth()
    assert s.receive() == b"\x81\x00", "login failed"
    return s


def settle(seconds=0.6):
    time.sleep(seconds)


def test_pages():
    names = {"/": ["index.html"], "/style.css": ["style.css"],
             "/app.js": ["protocol.js", "input.js", "app.js"]}
    same = []
    for path, parts in names.items():
        head, _, body = exchange(request(path)).partition(b"\r\n\r\n")
        whole = b"".join(open(os.path.join(ROOT, "web", n), "rb").read() for n in parts)
        same.append(body == whole and b"200 OK" in head)
    check("page files byte for byte", all(same), "%d of %d" % (sum(same), len(names)))
    head = exchange(request("/")).partition(b"\r\n\r\n")[0].decode()
    print("     headers: " + " | ".join(head.split("\r\n")))
    check("response headers", all(h in head for h in (
        "Content-Security-Policy: default-src 'self'; frame-ancestors 'none'",
        "X-Content-Type-Options: nosniff", "Referrer-Policy: no-referrer", "Cache-Control: no-store",
        "Content-Type: text/html")) and "Strict-Transport" not in head)
    head, _, body = exchange(request("/app.js", "HEAD")).partition(b"\r\n\r\n")
    check("HEAD has no body", b"200 OK" in head and body == b"")
    for path, method, host, extra, wanted in (
            ("/favicon.ico", "GET", HOST, "", "204"), ("/nothing", "GET", HOST, "", "404"),
            ("/", "POST", HOST, "", "405"), ("/", "DELETE", HOST, "", "405"),
            ("/", "GET", HOST, "X: %s\r\n" % ("a" * 9000), ""),
            ("/", "GET", HOST, "X: y\r\n" * 33, ""), ("/", "GET", HOST, "Content-Length: 5\r\n", ""),
            ("/", "GET", HOST, "Transfer-Encoding: chunked\r\n", ""),
            ("/", "GET", HOST, "Host: %s\r\n" % HOST, "")):
        got = status(exchange(request(path, method, host, extra)))
        check("%s %s host=%s extra=%r" % (method, path, host, extra[:28]),
              (wanted in got) if wanted else got == "", got or "closed without answer")
    body = b"Open this page by the address shown on the phone.\n"
    for host in ("evil.example:8443", "10.0.2.99:8443"):
        got = exchange(request("/", host=host, extra="Cookie: a=b\r\n"))
        head, _, rest = got.partition(b"\r\n\r\n")
        check("wrong Host %s is told where to go" % host,
              head.startswith(b"HTTP/1.1 421 ") and rest == body and b"Content-Type: text/plain\r\n" in head
              and b"Connection: close" in head and b"Set-Cookie" not in head
              and not any(word in got for word in (host.encode(), b"a=b", ADDRESS.encode())),
              status(got) or "closed without answer")
    check("pipelining", exchange(request() + request()) == b"")
    check("plaintext HTTP", plain(request().encode()) == b"", "closed without answer")


def plain(data):
    sock = socket.create_connection(("127.0.0.1", PORT), 8)
    sock.sendall(data)
    reply = read_all(sock)
    sock.close()
    return reply


def s_client(*options, text=""):
    r = run(["openssl", "s_client", "-connect", "127.0.0.1:%d" % PORT] + list(options), input=text)
    return r.stdout + r.stderr


def test_tls():
    for version in ("tls1", "tls1_1", "tls1_2", "tls1_3"):
        out = s_client("-" + version, "-cipher", "DEFAULT@SECLEVEL=0")
        chosen = re.search(r"New, (\S+), Cipher is (\S+)", out)
        ok = chosen and chosen.group(2) != "(NONE)"
        check("TLS %s %s" % (version, "accepted" if version > "tls1_1" else "refused"),
              bool(ok) == (version > "tls1_1"), chosen.group(0) if chosen else "no session")
        if ok:
            print("     " + " ".join(re.findall(r"(Compression: \S+|Server Temp Key: .*|"
                                                r"Secure Renegotiation IS\S* ?\S*supported)", out)))
    names = run(["openssl", "ciphers", "ALL:COMPLEMENTOFALL:eNULL:@SECLEVEL=0"]).stdout.strip().split(":")
    accepted, offered = [], 0
    for name in names:
        context = tls_context()
        context.maximum_version = ssl.TLSVersion.TLSv1_2
        try:
            context.set_ciphers(name + ":@SECLEVEL=0")
        except ssl.SSLError:
            continue
        offered += 1
        try:
            raw = socket.create_connection(("127.0.0.1", PORT), 8)
            with context.wrap_socket(raw) as s:
                if s.cipher()[0] == name:
                    accepted.append(name)
        except OSError:
            raw.close()
    check("only ECDHE with AEAD among %d TLS 1.2 suites offered one by one" % offered,
          sorted(accepted) == ["ECDHE-ECDSA-AES128-GCM-SHA256", "ECDHE-ECDSA-AES256-GCM-SHA384",
                               "ECDHE-ECDSA-CHACHA20-POLY1305"], ", ".join(accepted))
    ffdhe = s_client("-tls1_3", "-groups", "ffdhe2048")
    check("finite field key exchange refused", "Cipher is (NONE)" in ffdhe)
    again = s_client("-tls1_2", text="R\n")
    check("renegotiation refused", "no renegotiation" in again,
          (re.findall(r".*no renegotiation.*", again) or ["?"])[0].split(":SSL")[0][-60:])


def refused_upgrade(name, **options):
    try:
        Socket(**options).close()
        check(name, False, "upgraded")
    except (EOFError, OSError) as error:
        check(name, True, str(error)[:60] or "closed")


def test_websocket():
    refused_upgrade("wrong Origin", origin="https://evil.example")
    refused_upgrade("missing Origin", origin="")
    refused_upgrade("wrong Host", host="192.0.2.1:8443")
    refused_upgrade("wrong path", path="/socket")
    check("POST /ws", "405" in status(exchange(request("/ws", "POST"))))
    mask = b"\0\0\0\0"
    for name, send, wanted in (
            ("unmasked frame", lambda s: s.frame(b"\x01", masked=False), 1002),
            ("reserved bit", lambda s: s.frame(b"\x01", first=0xC0), 1002),
            ("unknown opcode", lambda s: s.frame(b"\x01", 3), 1002),
            ("text frame", lambda s: s.frame(b"hello", 1), 1003),
            ("announced 65 byte message before login", lambda s: s.raw(b"\x82\xc1" + mask), 1009),
            ("announced 1 GiB message", lambda s: s.raw(b"\x82\xff" + struct.pack(">Q", 1 << 30) + mask), 1009),
            ("fragmented message", lambda s: s.frame(b"\x01", first=0x00), 1002),
            ("fragmented ping", lambda s: s.frame(b"", 9, 0x00), 1002),
            ("control payload of 126 bytes", lambda s: s.frame(b"a" * 126, 9), 1002),
            ("close code 1005", lambda s: s.frame(struct.pack(">H", 1005), 8), 1002),
            ("malformed message", lambda s: s.send(b"\x99"), 1002),
            ("link-only type from the page", lambda s: s.send(b"\xc2"), 1002)):
        s = Socket()
        send(s)
        s.rest()
        check(name, s.closed_with == wanted, "close code %s" % s.closed_with)
        s.close()
        settle(0.2)
    s = login()
    s.raw(b"\x82\xfe" + struct.pack(">H", 8193) + mask)
    s.rest()
    check("announced 8193 byte message after login", s.closed_with == 1009, "close code %s" % s.closed_with)
    s.close()
    settle()


def test_timeouts():
    silent = socket.create_connection(("127.0.0.1", PORT), 30)
    slow = connect(timeout=30)
    idle = Socket()
    start = time.time()
    ends = {}

    def watch(name, sock):
        read_all(sock)
        ends[name] = time.time() - start

    def drip():
        try:
            for byte in b"GET / HTTP/1.1\r\nHost: " * 4:
                slow.sendall(bytes([byte]))
                time.sleep(1)
        except OSError:
            pass

    threads = [threading.Thread(target=watch, args=("no TLS hello", silent)),
               threading.Thread(target=watch, args=("slow header", slow)),
               threading.Thread(target=drip, daemon=True)]
    for t in threads:
        t.start()
    idle.rest(20)
    ends["no AUTH after upgrade"] = time.time() - start
    for t in threads[:2]:
        t.join(30)
    for name in ("no TLS hello", "slow header", "no AUTH after upgrade"):
        check(name + " is closed", 9 <= ends.get(name, 99) <= 13, "after %.1f s" % ends.get(name, 99))
    silent.close()
    slow.close()
    idle.close()


def rss():
    return int(guest("awk '/VmRSS/{print $2}' /proc/$(pgrep -f '^%s/sfos-flying-fish-net')/status" % DIR))


def test_flood():
    # Counted on the emulator: the port forwarding accepts on the PC before the program does.
    def established():
        return int(guest("ss -Htn state established '( sport = :8443 )' | wc -l"))

    sizes, admitted = [rss()], []
    before = guest_log("net").count("connection-refused")
    for _ in range(3):
        held = []
        for _ in range(100):
            try:
                held.append(socket.create_connection(("127.0.0.1", PORT), 8))
            except OSError:
                pass
        samples = []
        for _ in range(4):
            settle(0.5)
            samples.append(established())
        admitted.append(max(samples))
        for sock in held:
            sock.close()
        settle(3)
        sizes.append(rss())
    refused = guest_log("net").count("connection-refused") - before
    check("flood: at most 4 from one address are held", all(0 < n <= 4 for n in admitted),
          "300 attempted, established on the emulator: %s, refused in the log: %d" % (admitted, refused))
    check("flood: memory stable", sizes[-1] - sizes[1] < 512, "VmRSS KiB %s" % sizes)


def test_session():
    start_helper(1500)
    settle(1.5)
    s = Socket()
    s.auth()
    s.send(TOUCH)
    got = s.rest()
    check("input between AUTH and its result: closed", s.closed_with == 1002 and b"\x85\x01" in got)
    s.close()
    settle(2.5)
    s = Socket()
    s.send(TOUCH)
    s.rest()
    check("input before AUTH: closed", s.closed_with == 1002)
    log = guest_log("helper")
    check("helper saw no input and no violation", "recv TOUCH" not in log and "VIOLATION" not in log)
    start_helper()
    settle(1.5)

    s = Socket()
    s.auth("wrong")
    got = s.rest()
    check("wrong password: result, then close", got == [b"\x81\x01"] and s.closed_with == 1000)
    s.close()

    s = login()
    check("text mode reaches the page", s.until(0x83) == b"\x83\x00\x00")
    frame = s.until(0x82)
    s.send(b"\x05" + frame[1:5])
    second = s.until(0x82)
    check("frame, acknowledge, next frame", second[1:5] == struct.pack(">I", 2), "%d bytes" % len(second))
    s.send(TOUCH)
    settle()
    check("input after login reaches helper", "recv TOUCH 7" in guest_log("helper"))
    other = Socket()
    other.auth()
    got = other.rest()
    check("second client: busy", got == [b"\x81\x03"] and other.closed_with == 1000)
    other.close()
    check("helper saw one AUTH for the session and busy client",
          guest_log("helper").count("recv AUTH ") == 2)
    s.send(b"\x04\x00\x03big")
    size = len(s.until(0x82, 15))
    check("largest frame passes", size == 2097152, "%d bytes" % size)
    s.frame(b"", 9)
    s.close()
    settle()
    check("CLIENT_GONE when the browser goes", guest_log("helper").rstrip().endswith("recv CLIENT_GONE 1"))

    for text, name, wanted in ((b"bye", "BYE from helper is forwarded and closes", b"\x85\x00"),
                               (b"close", "CLOSE from helper closes", None),
                               (b"bad", "invalid message from helper closes the link", b"\x85\x02"),
                               (b"long", "oversize record from helper closes the link", b"\x85\x02")):
        s = login()
        s.send(b"\x04" + struct.pack(">H", len(text)) + text)
        got = [m for m in s.rest() if m[0] == 0x85]
        check(name, got == ([wanted] if wanted else []) and s.closed_with is not None,
              "BYE %s, close code %s" % (got, s.closed_with))
        s.close()
        settle(2.5)
    log = guest_log("net")
    check("link comes back", log.count("link-down") >= 2 and log.rfind("link-up") > log.rfind("link-down"))


def test_parallel():
    delay = 1.0
    start_helper(int(delay * 1000))
    settle(1.5)
    results, lock = [], threading.Lock()
    gate = threading.Barrier(20)

    def attempt():
        try:
            gate.wait()
            s = Socket()
            s.auth("guess-0000")
            answer = s.rest(20)
            s.close()
        except (EOFError, OSError, threading.BrokenBarrierError):
            answer = None
        with lock:
            results.append(answer)

    threads = [threading.Thread(target=attempt) for _ in range(20)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(40)
    answered = sum(1 for r in results if r == [b"\x81\x01"])
    log = guest_log("helper")
    order = [line for line in log.split("\n") if line.startswith(("recv AUTH ", "sent AUTH"))]
    alternating = all(line.startswith("recv" if i % 2 == 0 else "sent") for i, line in enumerate(order))
    check("20 AUTH at once: helper sees one at a time", alternating and "VIOLATION" not in log,
          "%d reached it (4 connections per address), %d answered" % (len(order) // 2, answered))

    ahead = [Socket() for _ in range(3)]
    user = Socket()
    for s in ahead:
        s.auth("guess-0000")
    start = time.time()
    user.auth()
    result = user.receive(15)
    took = time.time() - start
    check("real user waits only for the attempts ahead", result == b"\x81\x00" and took < 4 * delay + 1.5,
          "%.1f s behind 3 attempts of %.0f s" % (took, delay))
    for s in ahead + [user]:
        s.close()
    settle()
    holder = Socket()
    s = Socket()
    s.auth()
    check("an idle stranger does not lock out the user", s.receive() == b"\x81\x00")
    s.close()
    holder.close()
    start_helper()
    settle(1.5)


def test_ping():
    s = login()
    end = time.time() + 22
    pings_answered = True
    while time.time() < end:
        try:
            if s.receive(1) is None:
                pings_answered = False
                break
        except TimeoutError:
            pass
    check("session with pongs stays open", pings_answered, "22 s")
    s.pong = False
    start = time.time()
    s.rest(30)
    took = time.time() - start
    check("no pong: closed", 9 <= took <= 16, "%.1f s after the last pong" % took)
    settle()
    check("no pong: CLIENT_GONE sent", guest_log("helper").rstrip().endswith("recv CLIENT_GONE 1"))
    t = login()
    check("dead session replaced", True)
    t.close()
    s.close()
    settle()


def test_link():
    s = login()
    stop("fake-helper")
    got = s.rest()
    check("link down: session gets BYE shutting down", b"\x85\x02" in got and s.closed_with == 1001)
    s.close()
    settle(1.5)
    check("link down: nothing listens", ":8443" not in guest("ss -ltn"))
    start_helper()
    start_net(helper_uid=12345)
    settle(2)
    log = guest_log("net")
    check("wrong peer credentials refused",
          ":8443" not in guest("ss -ltn") and "connection-refused reason=8" in log and "link-up" not in log
          and "recv" not in guest_log("helper"))
    start_net()


def test_addresses():
    out = guest("curl -ks -m 5 -o /dev/null -w '%%{http_code}' https://%s/ ; echo \" exit $?\"; "
                "curl -ks -m 5 -o /dev/null https://127.0.0.1:8443/; echo \"loopback exit $?\"" % HOST).split("\n")
    check("own address: closed at once", out[0].startswith("000") and "exit 0" not in out[0]
          and "reason=3" in guest_log("net"), out[0])
    check("loopback: nothing listens", "exit 7" in out[1], out[1])

    def listening():
        return sorted(line.split()[3] for line in guest("ss -ltn").split("\n") if ":8443" in line)

    check("listens on the interface address only", listening() == [HOST], str(listening()))
    # The port is opened only with a link, so the second instance gets a stand-in of its own.
    second = guest("nohup %s/fake-helper %s/second.sock %s/frame.jpg >/dev/null 2>&1 </dev/null & sleep 1;"
                   " timeout 5 %s/sfos-flying-fish-net --interfaces %s --web-dir %s/web --cert-dir /tmp/ff-second"
                   " --public-dir /tmp/ff-second-public --link-socket %s/second.sock --helper-uid 0 --helper-gid 0"
                   " 2>&1; echo \"exit $?\"; pkill -f '^%s/fake-helper %s/second.sock';"
                   " rm -rf /tmp/ff-second* %s/second.sock" % (DIR, DIR, DIR, DIR, INTERFACE, DIR, DIR, DIR, DIR, DIR))
    check("busy port stops the start", "cannot listen" in second and "exit 1" in second,
          " | ".join(second.split("\n")[-3:]))
    check("second address not yet served", status(exchange(request(host=SECOND + ":8443"), SECOND_PORT)) == "")
    guest("ip addr add %s/24 dev %s" % (SECOND, INTERFACE))
    settle(2.5)
    got = status(exchange(request(host=SECOND + ":8443"), SECOND_PORT))
    check("address added while running is served", "200" in got, "%s, %s" % (got, listening()))
    held = Socket(host=SECOND + ":8443", port=SECOND_PORT)
    guest("ip addr del %s/24 dev %s" % (SECOND, INTERFACE))
    settle(2.5)
    check("address removed: socket gone", listening() == [HOST], str(listening()))
    held.close()
    log = guest_log("net")
    check("address changes logged", "listen-added peer=%s" % SECOND in log
          and "listen-removed peer=%s" % SECOND in log)


def fingerprint():
    out = s_client("-showcerts")
    pem = re.search(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", out, re.S).group(0)
    r = run(["openssl", "x509", "-noout", "-fingerprint", "-sha256", "-text"], input=pem)
    return r.stdout.split("Fingerprint=")[1].split("\n")[0], r.stdout


def test_certificate():
    seen, text = fingerprint()
    written = guest("cat %s/state/public/fingerprint" % DIR).strip()
    check("fingerprint file equals openssl", seen == written, written)
    check("ECDSA P-256, self-signed", "prime256v1" in text and "ecdsa-with-SHA256" in text)
    modes = guest("cd %s/state; stat -c '%%a %%U %%n' tls tls/identity.pem public public/fingerprint" % DIR)
    print("     " + modes.strip().replace("\n", " | "))
    check("key 0600 in 0700, fingerprint 0644 in 0755",
          [l.split()[0] for l in modes.strip().split("\n")] == ["700", "600", "755", "644"])
    before = guest("sha256sum %s/state/tls/identity.pem" % DIR)
    start_net()
    check("certificate unchanged after restart",
          fingerprint()[0] == seen and guest("sha256sum %s/state/tls/identity.pem" % DIR) == before)


def test_process():
    out = guest("p=$(pgrep -f '^%s/sfos-flying-fish-net'); grep -E '^(Uid|Gid|Groups|CapEff)' /proc/$p/status;"
                " id %s" % (DIR, USER))
    print("     " + out.strip().replace("\t", " ").replace("\n", " | "))
    values = dict(line.split(":", 1) for line in out.strip().split("\n") if ":" in line)
    check("non-root, no supplementary groups, no capabilities",
          "0" not in values["Uid"].split() and values["Groups"].split() == []
          and int(values["CapEff"], 16) == 0)


def test_log():
    log = guest_log("net")
    check("no password, header or path in the log",
          not any(word in log for word in (PASSWORD, "guess-0000", "GET ", "Host", "/ws", "app.js")))
    print("     event names: " + ", ".join(sorted({l.split()[0] for l in log.split("\n") if l})))


class Proxy(http.server.BaseHTTPRequestHandler):
    """Lets the browser use the address of the emulator, which the PC has no route to."""

    def log_message(self, *args):
        pass

    def do_CONNECT(self):
        upstream = socket.create_connection(("127.0.0.1", PORT), 8)
        self.send_response(200)
        self.end_headers()
        pair = {self.connection: upstream, upstream: self.connection}
        try:
            while True:
                for source in select.select(list(pair), [], [], 60)[0] or [None]:
                    data = source.recv(65536) if source else b""
                    if not data:
                        return
                    pair[source].sendall(data)
        except OSError:
            pass
        finally:
            upstream.close()
            self.close_connection = True


def browser_test():
    from cdp import Browser
    import socketserver

    class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
        daemon_threads = True

    proxy = Server(("127.0.0.1", 0), Proxy)
    threading.Thread(target=proxy.serve_forever, daemon=True).start()
    folder = tempfile.mkdtemp(prefix="ff-")
    real = subprocess.Popen

    def through_proxy(command, **options):
        command = [a for a in command if a != "--no-proxy-server"]
        command.insert(1, "--proxy-server=http://127.0.0.1:%d" % proxy.server_address[1])
        return real(command, **options)

    subprocess.Popen = through_proxy
    try:
        browser = Browser(os.path.join(folder, "profile"))
    finally:
        subprocess.Popen = real
    page = browser.page
    page.call("Page.enable")
    loaded = 0
    probe = ("!!(window.FF && FF.protocol && FF.input && document.styleSheets.length && "
             "document.styleSheets[0].cssRules.length)")
    for _ in range(10):
        page.call("Page.navigate", url="https://%s/" % HOST)
        time.sleep(1.5)
        loaded += bool(page.js(probe))
    check("headless Chromium loads the page", loaded == 10, "%d of 10 complete" % loaded)
    page.js("document.getElementById('password').value='%s';"
            "document.getElementById('connect').click()" % PASSWORD, gesture=True)
    time.sleep(3)
    shown = page.js("(function(){var c=document.getElementById('screen');"
                    "var p=c.getContext('2d').getImageData(90,120,1,1).data;"
                    "return [c.width,c.height,p[0],p[1],p[2],!document.getElementById('viewer').hidden]})()")
    check("headless Chromium shows the frame", shown[:2] == [180, 400] and shown[5]
          and abs(shown[2] - 240) < 12 and abs(shown[3] - 180) < 12, "size and pixel %s" % shown)
    log = guest_log("helper")
    check("the page acknowledges and receives further frames", log.count("recv FRAME_ACK") >= 3,
          "%d acknowledgements" % log.count("recv FRAME_ACK"))
    with open(os.path.join(os.environ.get("FF_SHOTS", folder), "net-browser.png"), "wb") as handle:
        handle.write(base64.b64decode(page.call("Page.captureScreenshot")["data"]))
    browser.stop()
    proxy.shutdown()
    shutil.rmtree(folder, ignore_errors=True)


def main():
    build = sys.argv[1]
    which = sys.argv[2:] or ["tests", "browser"]
    try:
        set_up(build)
        if "browser" in which:
            browser_test()
        for test in [t for t in (test_pages, test_tls, test_websocket, test_timeouts, test_flood, test_session,
                         test_parallel, test_ping, test_log, test_certificate, test_process,
                         test_addresses, test_link) if "tests" in which or t.__name__ in which]:
                print("== " + test.__name__)
                started = time.time()
                try:
                    test()
                except Exception as error:
                    check(test.__name__ + " ran", False, repr(error))
                print("   %.0f s" % (time.time() - started))
    finally:
        clean_up()
    print("%d failed%s" % (len(failures), ": " + "; ".join(failures) if failures else ""))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
