#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001, REQ-FUNC-002, REQ-FUNC-003, REQ-COMP-001, REQ-UX-001, REQ-SEC-001, REQ-SEC-002:
# the page in headless Chromium against a fake phone on the PC.
#
# Run: python3 -B tests/web/test_web.py
# FF_SHOTS=<folder> also writes screenshots there.
import base64
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, HERE)

from cdp import Browser          # noqa: E402
from fake_phone import Phone     # noqa: E402

PASSWORD = "Ab3d-Ef9h"
AUTH = bytes([1, 1, len(PASSWORD)]) + PASSWORD.encode()
DOWN, MOVE, UP, CANCEL = 0, 1, 2, 3
ALT, CTRL, META, SHIFT = 1, 2, 4, 8     # modifier bits of the browser driver
VECTORS = os.path.join(HERE, "..", "protocol", "vectors.txt")

phone = None
browser = None
page = None
folder = None


def setUpModule():
    global phone, browser, page, folder
    folder = tempfile.mkdtemp(prefix="ff-web-")
    phone = Phone(folder)
    browser = Browser(os.path.join(folder, "profile"))
    page = browser.page
    for domain in ("Page", "Runtime", "Log"):
        page.call(domain + ".enable")
    page.call("Page.addScriptToEvaluateOnNewDocument", source=(
        "window.violations = [];"
        "document.addEventListener('securitypolicyviolation',"
        " function (e) { violations.push(e.violatedDirective + ' ' + e.blockedURI); });"))


def tearDownModule():
    browser.stop()
    phone.stop()
    shutil.rmtree(folder, ignore_errors=True)


def until(condition, timeout=5.0, what="condition"):
    end = time.time() + timeout
    while True:
        value = condition()
        if value:
            return value
        if time.time() > end:
            raise AssertionError("timed out: " + what)
        time.sleep(0.02)


def touches(messages):
    """TOUCH messages as (contact, phase, x, y)."""
    return [struct.unpack(">BBHH", m[1:]) for m in messages if m[0] == 2]


def text_message(value):
    data = value.encode()
    return bytes([4]) + struct.pack(">H", len(data)) + data


def key_message(code, action, mods=0):
    return bytes([3, code, action, mods])


class Case(unittest.TestCase):
    def setUp(self):
        phone.reset()
        page.call("Emulation.setDeviceMetricsOverride", width=1000, height=700,
                  deviceScaleFactor=1, mobile=False)
        page.call("Emulation.setTouchEmulationEnabled", enabled=False)
        self.load()
        page.js("localStorage.clear()")
        self.load()

    def tearDown(self):
        if page.js("!!window.violations"):
            self.assertEqual(page.js("violations"), [])
        reports = [e for e in page.events if "Content Security Policy" in json.dumps(e)]
        self.assertEqual(reports, [])
        page.events.clear()
        page.call("Page.navigate", url="about:blank")

    # helpers

    def load(self):
        page.call("Page.navigate", url="about:blank")
        until(lambda: page.js("location.href === 'about:blank'"), what="blank page")
        page.call("Page.navigate", url=phone.url)
        until(lambda: page.js("location.protocol === 'https:' && !!document.getElementById"
                              "('password') && document.activeElement.id === 'password'"),
              what="page load")

    def login(self, password=PASSWORD):
        page.js("document.getElementById('password').focus()")
        page.call("Input.insertText", text=password)
        self.press("Enter", 13)

    def connect(self, width=360, height=640):
        """Log in, show one frame, and forget the messages of the start."""
        count = len(phone.connections) + 1
        self.login()
        connection = phone.wait_connection(count)
        until(lambda: self.visible("viewer"), what="viewer")
        self.frame(connection, 1, width, height)
        connection.messages.clear()
        return connection

    def jpeg(self, width, height):
        # corners: red top left, green top right, blue bottom left
        data = page.js(
            "(function () { var c = document.createElement('canvas'); c.width = %d; c.height = %d;"
            " var g = c.getContext('2d'); g.fillStyle = '#888'; g.fillRect(0, 0, c.width, c.height);"
            " g.fillStyle = 'red'; g.fillRect(0, 0, 60, 60);"
            " g.fillStyle = 'lime'; g.fillRect(c.width - 60, 0, 60, 60);"
            " g.fillStyle = 'blue'; g.fillRect(0, c.height - 60, 60, 60);"
            " return c.toDataURL('image/jpeg').split(',')[1]; }())" % (width, height))
        return base64.b64decode(data)

    def frame_message(self, number, width, height, data=None):
        return (b"\x82" + struct.pack(">IHH", number, width, height)
                + (data if data is not None else self.jpeg(width, height)))

    def frame(self, connection, number, width, height):
        connection.send(self.frame_message(number, width, height))
        ack = b"\x05" + struct.pack(">I", number)
        self.assertTrue(connection.wait(lambda c: ack in c.messages), "no acknowledgement")

    def visible(self, name):
        return page.js("!document.getElementById('%s').hidden" % name)

    def message(self):
        return page.js("document.getElementById('login-message').textContent")

    def wait_login(self, text):
        until(lambda: self.visible("login") and text in self.message(), what="login: " + text)

    def rect(self, name):
        return page.js("(function () { var r = document.getElementById('%s')"
                       ".getBoundingClientRect(); return {x: r.left, y: r.top, w: r.width,"
                       " h: r.height}; }())" % name)

    def mouse(self, kind, x, y, **more):
        args = {"type": kind, "x": x, "y": y}
        if kind in ("mousePressed", "mouseReleased"):
            args.update(button="left", clickCount=1)
        if kind == "mousePressed":
            args["buttons"] = 1
        args.update(more)
        page.call("Input.dispatchMouseEvent", **args)

    def click(self, name):
        r = self.rect(name)
        x, y = r["x"] + r["w"] / 2, r["y"] + r["h"] / 2
        self.mouse("mousePressed", x, y)
        self.mouse("mouseReleased", x, y)

    def key(self, kind, key, code, vk, mods=0, commands=()):
        page.call("Input.dispatchKeyEvent", type=kind, key=key, code=code,
                  windowsVirtualKeyCode=vk, modifiers=mods, commands=list(commands))

    def press(self, key, vk, mods=0):
        self.key("rawKeyDown", key, key, vk, mods)
        self.key("keyUp", key, key, vk, mods)

    def sync(self, connection):
        """Wait until everything sent so far has arrived, using a key as a marker."""
        marker = key_message(13, 1)
        page.js("document.getElementById('keys').focus()")
        self.press("PageDown", 34)
        self.assertTrue(connection.wait(lambda c: marker in c.messages))
        start = connection.messages.index(key_message(13, 0))
        del connection.messages[start:start + 2]

    def shot(self, name):
        target = os.environ.get("FF_SHOTS")
        if not target:
            return
        os.makedirs(target, exist_ok=True)
        data = page.call("Page.captureScreenshot", format="png")["data"]
        with open(os.path.join(target, name + ".png"), "wb") as handle:
            handle.write(base64.b64decode(data))


class Protocol(Case):
    def test_vectors(self):
        cases = []
        with open(VECTORS, encoding="ascii") as handle:
            for line in handle:
                if line.startswith("#") or not line.strip():
                    continue
                name, state, data, expected = line.split()
                direction, phase = state.split("-")
                if direction in ("p2h", "h2p"):
                    cases.append([name, direction, phase == "auth",
                                  "" if data == "-" else data, expected])
        self.assertGreater(len(cases), 100)
        failures = page.js(
            "(%s).map(function (c) { var d = new Uint8Array((c[3].match(/../g) || [])"
            ".map(function (h) { return parseInt(h, 16); }));"
            " var r = FF.protocol.decode(c[1], c[2], d);"
            " var got = r.error ? 'error:' + r.error : 'ok:' + r.message.type;"
            " return got === c[4] ? null : c[0] + ' ' + got; }).filter(Boolean)"
            % json.dumps(cases))
        print("\n%d vectors of the page's directions checked" % len(cases), file=sys.stderr)
        self.assertEqual(failures, [])


class Password(Case):
    def test_never_stored_shown_in_url_or_console(self):
        connection = self.connect()
        self.assertEqual(len(phone.connections), 1)
        for step in ("connected", "disconnected"):
            state = page.js("JSON.stringify([location.href, Object.entries(localStorage),"
                            " Object.entries(sessionStorage), document.cookie, document.title,"
                            " document.getElementById('password').value,"
                            " document.documentElement.outerHTML])")
            self.assertNotIn(PASSWORD, state, step)
            self.assertNotIn(PASSWORD, json.dumps(page.events), step)
            if step == "connected":
                self.click("disconnect")
                self.wait_login("Disconnected.")
                self.assertTrue(connection.wait(lambda c: c.closed))
        kind = page.js("[document.getElementById('password').type,"
                       " document.getElementById('password').autocomplete, document.forms.length]")
        self.assertEqual(kind, ["text", "off", 0])

    def test_sent_as_typed(self):
        self.login("abcdEFGH")
        connection = phone.wait_connection(1)
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages[0], b"\x01\x01\x08abcdEFGH")

    def test_needs_two_files_besides_itself(self):
        # More of them, with another tab connected, would pass the limit per address.
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "web", "index.html")) as handle:
            links = re.findall(r'(?:src|href)="([^"]+)"', handle.read())
        self.assertEqual(["style.css", "app.js"], links)

    def test_blanks_around_a_copied_password_are_left_out(self):
        self.login("  abc-def-gh2 \t")
        connection = phone.wait_connection(1)
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages[0], b"\x01\x01\x0babc-def-gh2")

    def test_too_long_is_not_sent(self):
        page.js("document.getElementById('password').value = '\\u20ac'.repeat(11)")
        self.press("Enter", 13)
        self.wait_login("too long")
        self.assertEqual(phone.connections, [])


class AuthResults(Case):
    def refused(self, reply, text):
        phone.reply, phone.close_after_reply = reply, True
        self.login()
        connection = phone.wait_connection(1)
        self.wait_login(text)
        self.assertTrue(connection.wait(lambda c: c.closed))
        time.sleep(0.5)
        self.assertEqual(len(phone.connections), 1, "password sent again")
        self.assertEqual(connection.messages, [AUTH])
        self.assertEqual(page.js("document.getElementById('password').value"), "")

    def test_ok_sends_settings(self):
        self.login()
        connection = phone.wait_connection(1)
        self.assertTrue(connection.wait(lambda c: len(c.messages) >= 2))
        self.assertEqual(connection.messages, [AUTH, b"\x06\x64"])

    def test_wrong_password_then_a_new_one(self):
        self.refused(b"\x81\x01", "Wrong password.")
        self.shot("login-wrong-password")
        phone.reply, phone.close_after_reply = b"\x81\x00", False
        self.login("zzzz-zzzz")
        second = phone.wait_connection(2)
        self.assertTrue(second.wait(lambda c: c.messages))
        self.assertEqual(second.messages[0], b"\x01\x01\x09zzzz-zzzz")

    def test_rate_limited(self):
        self.refused(b"\x81\x02\x00\x02", "Wait")
        self.assertTrue(page.js("document.getElementById('connect').disabled"))
        self.login()
        time.sleep(0.3)
        self.assertEqual(len(phone.connections), 1)
        until(lambda: not page.js("document.getElementById('connect').disabled"), what="wait over")
        self.assertIn("Enter the password", self.message())
        self.assertEqual(len(phone.connections), 1)

    def test_busy(self):
        self.refused(b"\x81\x03", "Busy")

    def test_unsupported_version(self):
        self.refused(b"\x81\x04", "does not support")


class Endings(Case):
    def test_reconnects_once_with_the_password_in_memory(self):
        first = self.connect()
        phone.reply = None
        first.drop()
        second = phone.wait_connection(2)
        self.assertTrue(second.wait(lambda c: c.messages))
        self.assertEqual(second.messages[0], AUTH)
        second.drop()
        self.wait_login("Connection failed or lost.")
        time.sleep(0.5)
        self.assertEqual(len(phone.connections), 2)

    def test_reconnect_that_succeeds(self):
        first = self.connect()
        first.drop()
        second = phone.wait_connection(2)
        self.assertTrue(second.wait(lambda c: len(c.messages) >= 2))
        self.assertEqual(second.messages[:2], [AUTH, b"\x06\x64"])
        self.frame(second, 7, 360, 640)
        self.assertTrue(self.visible("viewer"))

    def test_no_retry_before_authentication(self):
        phone.reply = None
        self.login()
        connection = phone.wait_connection(1)
        self.assertTrue(connection.wait(lambda c: c.messages))
        connection.drop()
        self.wait_login("Connection failed or lost.")
        time.sleep(0.5)
        self.assertEqual(len(phone.connections), 1)

    def test_bye_reasons(self):
        reasons = ["Stopped on the phone.", "protocol error", "shutting down"]
        for reason, text in enumerate(reasons):
            connection = self.connect()
            count = len(phone.connections)
            connection.send(bytes([0x85, reason]))
            connection.close()
            self.wait_login(text)
            time.sleep(0.3)
            self.assertEqual(len(phone.connections), count)

    def hostile(self, connection, send):
        count = len(phone.connections)
        send(connection)
        self.wait_login("invalid data")
        self.assertTrue(connection.wait(lambda c: c.closed), "not closed")
        time.sleep(0.2)
        self.assertEqual(len(phone.connections), count)

    def test_hostile_messages_after_authentication(self):
        good = self.jpeg(100, 100)
        cases = {
            "text message": lambda c: c.send_text("hello"),
            "empty": lambda c: c.send(b""),
            "unknown type": lambda c: c.send(b"\x7f\x00"),
            "link only type": lambda c: c.send(b"\xc3"),
            "page type": lambda c: c.send(b"\x05\x00\x00\x00\x01"),
            "second result": lambda c: c.send(b"\x81\x00"),
            "text mode": lambda c: c.send(b"\x83\x00\x01"),
            "no characters": lambda c: c.send(b"\x84\x00\x00"),
            "bye reason": lambda c: c.send(b"\x85\x09"),
            "short frame": lambda c: c.send(b"\x82\x00\x00"),
            "zero width": lambda c: c.send(self.frame_message(2, 0, 100, good)),
            "wrong size": lambda c: c.send(self.frame_message(2, 101, 100, good)),
            "broken image": lambda c: c.send(
                self.frame_message(2, 100, 100, b"\xff\xd8\xff\x00garbage\xff\xd9")),
            "oversize": lambda c: c.send(self.frame_message(
                2, 100, 100, b"\xff\xd8\xff" + b"\x00" * 2097152 + b"\xff\xd9")),
        }
        for name, send in cases.items():
            with self.subTest(name):
                self.hostile(self.connect(), send)

    def test_hostile_messages_before_authentication(self):
        cases = [b"\x83\x00\x00", self.frame_message(1, 10, 10), b"\x81\x05",
                 b"\x81\x02\x00\x00", b"\x81\x00\x00", b"\x81" * 100000]
        for reply in cases:
            with self.subTest(reply[:6]):
                phone.reply = reply
                count = len(phone.connections) + 1
                self.login()
                connection = phone.wait_connection(count)
                self.wait_login("invalid data")
                self.assertTrue(connection.wait(lambda c: c.closed))


class View(Case):
    def quad(self):
        """Corners of the picture as drawn: its top left, top right, bottom right, bottom left."""
        root = page.call("DOM.getDocument")["root"]["nodeId"]
        node = page.call("DOM.querySelector", nodeId=root, selector="#screen")["nodeId"]
        q = page.call("DOM.getContentQuads", nodeId=node)["quads"][0]
        return [(q[i], q[i + 1]) for i in range(0, 8, 2)]

    def test_fit_and_pointer_mapping(self):
        connection = self.connect(360, 640)
        for width, height in ((1000, 700), (500, 900), (1920, 600), (420, 320)):
            page.call("Emulation.setDeviceMetricsOverride", width=width, height=height,
                      deviceScaleFactor=1, mobile=False)
            time.sleep(0.15)
            for turns in range(4):
                with self.subTest(size=(width, height), turns=turns):
                    self.check_fit(width, height, turns)
                    self.check_mapping(connection)
                    if (width, height) == (1000, 700):
                        self.shot("view-rotation-%d" % (turns * 90))
                page.js("document.getElementById('rotate').click()")

    def check_fit(self, width, height, turns):
        scroll = page.js("[document.documentElement.scrollWidth,"
                         " document.documentElement.scrollHeight, innerWidth, innerHeight]")
        self.assertEqual(scroll, [width, height, width, height])
        stage, shown = self.rect("stage"), self.rect("screen")
        ratio = 640 / 360 if turns % 2 else 360 / 640
        self.assertAlmostEqual(shown["w"] / shown["h"], ratio, delta=0.01)
        left, top = shown["x"] - stage["x"], shown["y"] - stage["y"]
        right, bottom = stage["w"] - left - shown["w"], stage["h"] - top - shown["h"]
        self.assertAlmostEqual(left, right, delta=1)
        self.assertAlmostEqual(top, bottom, delta=1)
        self.assertAlmostEqual(min(left, top), 24, delta=1)
        # the first corner of the picture moves clockwise with each turn
        corner = [(0, 0), (1, 0), (1, 1), (0, 1)][turns]
        first = self.quad()[0]
        self.assertAlmostEqual(first[0], shown["x"] + corner[0] * shown["w"], delta=1)
        self.assertAlmostEqual(first[1], shown["y"] + corner[1] * shown["h"], delta=1)

    def check_mapping(self, connection):
        q = self.quad()
        for px, py in ((0.25, 0.75), (0.9, 0.1)):
            x = q[0][0] + px * (q[1][0] - q[0][0]) + py * (q[3][0] - q[0][0])
            y = q[0][1] + px * (q[1][1] - q[0][1]) + py * (q[3][1] - q[0][1])
            connection.messages.clear()
            self.mouse("mousePressed", x, y)
            self.mouse("mouseReleased", x, y)
            self.assertTrue(connection.wait(lambda c: len(c.messages) >= 2))
            sent = touches(connection.messages)
            self.assertEqual([t[:2] for t in sent], [(0, DOWN), (0, UP)])
            for t in sent:
                self.assertAlmostEqual(t[2], px * 65535, delta=200)
                self.assertAlmostEqual(t[3], py * 65535, delta=200)


class Pointer(Case):
    def drag_points(self, connection, points):
        self.mouse("mousePressed", *points[0])
        for point in points[1:]:
            self.mouse("mouseMoved", *point, buttons=1, button="left")
        self.mouse("mouseReleased", *points[-1])
        self.sync(connection)
        return touches(connection.messages)

    def test_edge_drag_from_the_margin_and_clamping(self):
        connection = self.connect()
        shown = self.rect("screen")
        middle = shown["y"] + shown["h"] / 2
        sent = self.drag_points(connection, [(shown["x"] - 15, middle),
                                             (shown["x"] + shown["w"] / 2, middle),
                                             (shown["x"] + shown["w"] + 200, middle)])
        self.assertEqual((sent[0][1], sent[0][2]), (DOWN, 0))
        self.assertEqual((sent[-1][1], sent[-1][2]), (UP, 65535))
        self.assertIn(MOVE, [t[1] for t in sent])
        self.assertTrue(all(t[0] == 0 for t in sent))

    def test_only_the_left_button(self):
        connection = self.connect()
        shown = self.rect("screen")
        for button, bit in (("right", 2), ("middle", 4)):
            page.call("Input.dispatchMouseEvent", type="mousePressed", x=shown["x"] + 20,
                      y=shown["y"] + 20, button=button, buttons=bit, clickCount=1)
            page.call("Input.dispatchMouseEvent", type="mouseReleased", x=shown["x"] + 20,
                      y=shown["y"] + 20, button=button, clickCount=1)
        self.sync(connection)
        self.assertEqual(connection.messages, [])

    def test_one_move_per_frame(self):
        connection = self.connect()
        page.js("(function () { var s = document.getElementById('stage'),"
                " r = document.getElementById('screen').getBoundingClientRect();"
                " function fire(type, dx) { s.dispatchEvent(new PointerEvent(type, {bubbles: true,"
                " cancelable: true, pointerId: 77, pointerType: 'mouse', button: 0, buttons: 1,"
                " clientX: r.left + dx, clientY: r.top + 50})); }"
                " fire('pointerdown', 10); for (var i = 0; i < 30; i++) fire('pointermove', 20 + i);"
                " fire('pointerup', 49); }())")
        self.assertTrue(connection.wait(lambda c: len(c.messages) >= 3))
        sent = touches(connection.messages)
        self.assertEqual([t[1] for t in sent], [DOWN, MOVE, UP])

    def test_touch_contacts_and_cancel(self):
        connection = self.connect()
        page.call("Emulation.setTouchEmulationEnabled", enabled=True, maxTouchPoints=11)
        shown = self.rect("screen")
        points = [{"x": shown["x"] + 20 + 15 * i, "y": shown["y"] + 40, "id": i} for i in range(3)]
        page.call("Input.dispatchTouchEvent", type="touchStart", touchPoints=points)
        self.assertTrue(connection.wait(lambda c: len(touches(c.messages)) >= 3))
        self.assertEqual(sorted(t[:2] for t in touches(connection.messages)),
                         [(0, DOWN), (1, DOWN), (2, DOWN)])
        connection.messages.clear()
        page.call("Input.dispatchTouchEvent", type="touchCancel", touchPoints=[])
        self.assertTrue(connection.wait(lambda c: len(touches(c.messages)) >= 3))
        self.assertEqual(sorted(t[:2] for t in touches(connection.messages)),
                         [(0, CANCEL), (1, CANCEL), (2, CANCEL)])


class Wheel(Case):
    def wheel(self, connection, x, y, dy, mods=0, contacts=(10,)):
        connection.messages.clear()
        page.call("Input.dispatchMouseEvent", type="mouseWheel", x=x, y=y, deltaX=0, deltaY=dy,
                  modifiers=mods)
        def lifted(c):
            return {t[0] for t in touches(c.messages) if t[1] == UP} >= set(contacts)
        self.assertTrue(connection.wait(lifted), "no release")
        time.sleep(0.3)
        return touches(connection.messages)

    def test_scroll_is_a_swipe_away_from_the_edges(self):
        connection = self.connect()
        shown = self.rect("screen")
        for x, y in ((shown["x"] + shown["w"] / 2, shown["y"] + shown["h"] / 2),
                     (shown["x"] + 1, shown["y"] + 1),
                     (shown["x"] + shown["w"] - 1, shown["y"] + shown["h"] - 1)):
            for dy in (100, -100, 4):
                with self.subTest(at=(x, y), dy=dy):
                    sent = self.wheel(connection, x, y, dy)
                    self.assertEqual(sent[0][1], DOWN)
                    self.assertEqual(sent[-1][1], UP)
                    self.assertEqual({t[0] for t in sent}, {10})
                    travel = sent[-1][3] - sent[0][3]
                    self.assertLess(travel * (1 if dy > 0 else -1), 0)     # finger against wheel
                    self.assertGreater(abs(travel), 0.05 * 65535)          # not a tap
                    for t in sent:
                        for value in t[2:]:
                            self.assertTrue(0.09 * 65535 < value < 0.91 * 65535, value)

    def test_long_scroll_continues_in_further_swipes(self):
        connection = self.connect()
        shown = self.rect("screen")
        connection.messages.clear()
        page.call("Input.dispatchMouseEvent", type="mouseWheel", x=shown["x"] + shown["w"] / 2,
                  y=shown["y"] + shown["h"] / 2, deltaX=0, deltaY=shown["h"] * 1.2)
        time.sleep(1.5)
        phases = [t[1] for t in touches(connection.messages)]
        self.assertGreater(phases.count(DOWN), 1)
        self.assertEqual(phases.count(DOWN), phases.count(UP))

    def test_ctrl_wheel_pinches_around_the_pointer(self):
        connection = self.connect()
        shown = self.rect("screen")
        x, y = shown["x"] + shown["w"] * 0.4, shown["y"] + shown["h"] * 0.6
        zoom = page.js("[innerWidth, visualViewport.scale, devicePixelRatio]")
        for dy in (-100, 100):
            with self.subTest(dy=dy):
                sent = self.wheel(connection, x, y, dy, mods=2, contacts=(9, 10))
                self.assertEqual({t[0] for t in sent}, {9, 10})
                nine, ten = [[t for t in sent if t[0] == c] for c in (9, 10)]
                for one, two in zip(nine, ten):
                    self.assertAlmostEqual((one[2] + two[2]) / 2, 0.4 * 65535, delta=300)
                    self.assertAlmostEqual(one[3], 0.6 * 65535, delta=300)
                start = abs(ten[0][2] - nine[0][2])
                stop = abs(ten[-1][2] - nine[-1][2])
                self.assertEqual(stop > start, dy < 0, (start, stop))
        self.assertEqual(page.js("[innerWidth, visualViewport.scale, devicePixelRatio]"), zoom)
        self.assertTrue(page.js("!document.getElementById('stage').dispatchEvent("
                                "new WheelEvent('wheel', {ctrlKey: true, cancelable: true}))"))


class Keyboard(Case):
    NAMED = [("Enter", 13, 1), ("Backspace", 8, 2), ("Delete", 46, 3), ("Tab", 9, 4),
             ("Escape", 27, 5), ("ArrowLeft", 37, 6), ("ArrowRight", 39, 7), ("ArrowUp", 38, 8),
             ("ArrowDown", 40, 9), ("Home", 36, 10), ("End", 35, 11), ("PageUp", 33, 12),
             ("PageDown", 34, 13)]

    def expect(self, connection, messages):
        connection.wait(lambda c: len(c.messages) >= len(messages))
        time.sleep(0.1)
        self.assertEqual(connection.messages, messages)
        connection.messages.clear()

    def test_named_keys(self):
        connection = self.connect()
        for name, vk, code in self.NAMED:
            self.press(name, vk)
        self.expect(connection, [key_message(c, a) for _, _, c in self.NAMED for a in (0, 1)])
        for mods, bits in ((SHIFT, 1), (CTRL, 2), (ALT, 4), (SHIFT | CTRL | ALT, 7)):
            self.press("ArrowLeft", 37, mods)
            self.expect(connection, [key_message(6, 0, bits), key_message(6, 1, bits)])
        self.press("ArrowLeft", 37, META)
        self.expect(connection, [])

    def test_browser_shortcuts_are_not_sent_or_blocked(self):
        connection = self.connect()
        page.js("window.blocked = [];"
                "window.addEventListener('keydown', function (e) {"
                " blocked.push(e.key + ' ' + e.defaultPrevented); })")
        self.key("rawKeyDown", "l", "KeyL", 76, CTRL)
        self.key("keyUp", "l", "KeyL", 76, CTRL)
        self.press("F5", 116)
        self.assertEqual(page.js("blocked"), ["l false", "F5 false"])
        self.expect(connection, [])

    def test_typed_and_composed_text(self):
        connection = self.connect()
        for value in ("a", " ", "h\u00e9llo \u20ac \U0001F600"):
            page.call("Input.insertText", text=value)
            self.expect(connection, [text_message(value)])
        # composition, as with dead keys and input methods: only the result is sent
        page.call("Input.imeSetComposition", text="\u00b4", selectionStart=1, selectionEnd=1)
        self.expect(connection, [])
        page.call("Input.insertText", text="\u00e9")
        self.expect(connection, [text_message("\u00e9")])
        for stage in ("n", "ni", "\u4f60"):
            page.call("Input.imeSetComposition", text=stage, selectionStart=1, selectionEnd=1)
        page.call("Input.insertText", text="\u4f60")
        self.expect(connection, [text_message("\u4f60")])

    def test_paste_with_line_breaks_tabs_and_controls(self):
        connection = self.connect()
        page.call("Browser.grantPermissions",
                  permissions=["clipboardReadWrite", "clipboardSanitizedWrite"])
        page.call("Emulation.setFocusEmulationEnabled", enabled=True)
        page.js("navigator.clipboard.writeText('one\\r\\ntwo\\tthree\\n\\u0007four')", True)
        self.key("rawKeyDown", "v", "KeyV", 86, CTRL, commands=["paste"])
        self.key("keyUp", "v", "KeyV", 86, CTRL)
        enter, tab = [key_message(1, 0), key_message(1, 1)], [key_message(4, 0), key_message(4, 1)]
        self.expect(connection, [text_message("one")] + enter + [text_message("two")] + tab
                    + [text_message("three")] + enter + [text_message("four")])

    def label(self, name):
        return page.js("document.getElementById('%s').textContent" % name)

    def paste_limit(self, value):
        page.js("document.getElementById('keys').focus()")
        page.call("Input.insertText", text=value)

    # REQ-FUNC-002: a paste above 4096 bytes is refused as a whole, before anything is sent. A text
    # that is sent keeps the phone busy for a while, so the accepted case is the last of each test.
    def test_paste_above_4096_bytes_is_refused(self):
        connection = self.connect()
        for value in ("a" * 4097, "\u20ac" * 1365 + "ab", "\U0001F600" * 1024 + "x", "\t" * 4097):
            self.paste_limit(value)
            until(lambda: self.label("notice") != "", what="notice")
            self.assertEqual(self.label("notice"), "The text is longer than 4096 bytes and was not sent.")
            page.js("document.getElementById('notice').textContent = ''")
        time.sleep(0.3)
        self.assertEqual(connection.messages, [])
        # the page goes on: the next text is sent
        self.paste_limit("b")
        self.expect(connection, [text_message("b")])

    def test_paste_of_4096_bytes_is_sent(self):
        connection = self.connect()
        self.paste_limit("a" * 4096)
        self.expect(connection, [text_message("a" * 4096)])
        self.assertEqual(self.label("notice"), "")

    def test_paste_limit_counts_bytes_not_characters(self):
        connection = self.connect()
        self.paste_limit("\u20ac" * 1365)         # 4095 bytes in 1365 characters
        self.expect(connection, [text_message("\u20ac" * 1365)])
        self.assertEqual(self.label("notice"), "")

    def test_paste_of_four_byte_characters_up_to_the_limit(self):
        connection = self.connect()
        self.paste_limit("\U0001F600" * 1024)     # 4096 bytes in 1024 characters
        self.expect(connection, [text_message("\U0001F600" * 1024)])

    # The largest paste, run against a test clock and a model of the phone: nothing is sent faster
    # than 500 messages a second (REQ-SEC-005 allows 2000 for everything), and no more than eight
    # texts are in flight (the phone holds that many).
    PACING = """(function (value) {
        var clock = 0, timers = [], sent = [];
        var keys = document.createElement('textarea');
        var input = FF.input({
            stage: document.createElement('div'), keys: keys,
            send: function (bytes) { sent.push({ at: clock, bytes: Array.from(bytes) }); },
            box: function () { return null; }, rotation: function () { return 0; },
            now: function () { return clock; },
            later: function (fn, ms) { timers.push({ at: clock + ms, fn: fn, id: timers.length + 1 }); return timers.length; },
            cancel: function () {}
        });
        input.enable(true);
        keys.value = value;
        input.takeText();
        var guard = 0;
        while (timers.length && guard++ < 1000000) {
            timers.sort(function (a, b) { return a.at - b.at; });
            var t = timers.shift();
            clock = Math.max(clock, t.at);
            t.fn();
        }
        // the phone: one item after the other, 16 ms a character, 1000 ms for a text with other
        // characters (the clipboard), 5 ms for a key
        var free = 0, flight = [], worst = 0, decoder = new TextDecoder();
        var windowStart = 0, perSecond = 0, busiest = 0, texts = 0, keysSent = 0;
        sent.forEach(function (s, i) {
            flight = flight.filter(function (end) { return end > s.at; });
            var b = s.bytes;
            var cost = 3;
            if (b[0] === 4) {
                var text = decoder.decode(new Uint8Array(b.slice(3)));
                cost = /[^\u0020-\u007e]/.test(text) ? 1000 : 27 * Array.from(text).length;
                texts++;
            } else { keysSent++; }
            free = Math.max(free, s.at) + cost;
            if (b[0] === 4) {
                flight.push(free);
                worst = Math.max(worst, flight.length);
            }
            var inWindow = 0;
            for (var j = i; j >= 0 && sent[j].at > s.at - 1000; j--) inWindow++;
            busiest = Math.max(busiest, inWindow);
        });
        return { messages: sent.length, texts: texts, keys: keysSent, busiest: busiest, worst: worst, end: clock,
                 first: sent.length ? sent[0].at : -1 };
    })(%s)"""

    def run_pacing(self, value):
        return page.js(self.PACING % json.dumps(value))

    def test_the_largest_paste_is_paced(self):
        for value, messages in (("\n" * 4096, 8192),               # only keys
                                ("a\n" * 2048, 6144),              # a text and a key, 2048 times
                                ("\u00e9\n" * 1365, 4095),          # texts through the clipboard
                                ("ab " * 1365, 1),                  # one text
                                ("\t\u00e9" * 1365, 4095)):
            result = self.run_pacing(value)
            self.assertEqual(result["messages"], messages, value[:4])
            self.assertLessEqual(result["busiest"], 500, value[:4])
            self.assertLessEqual(result["worst"], 8, value[:4])

    def test_typing_by_hand_is_not_delayed(self):
        result = self.run_pacing("abc")
        self.assertEqual((result["messages"], result["first"], result["end"]), (1, 0, 0))
        connection = self.connect()
        for value in "hello":
            page.call("Input.insertText", text=value)
            time.sleep(0.12)
        self.assertEqual(connection.messages, [text_message(c) for c in "hello"])


class Release(Case):
    def hold(self, connection):
        shown = self.rect("screen")
        self.mouse("mousePressed", shown["x"] + 30, shown["y"] + 30)
        self.key("rawKeyDown", "ArrowDown", "ArrowDown", 40, SHIFT)
        self.assertTrue(connection.wait(lambda c: len(c.messages) >= 2))
        connection.messages.clear()

    def check(self, connection):
        self.assertTrue(connection.wait(lambda c: len(c.messages) >= 2))
        self.assertEqual([t[:2] for t in touches(connection.messages)], [(0, CANCEL)])
        self.assertIn(key_message(9, 1, 1), connection.messages)
        self.assertEqual(len(connection.messages), 2)

    def test_blur(self):
        connection = self.connect()
        self.hold(connection)
        page.js("window.dispatchEvent(new Event('blur'))")
        self.check(connection)

    def test_hidden(self):
        connection = self.connect()
        self.hold(connection)
        self.set_hidden(True)
        self.check(connection)

    def test_disconnect(self):
        connection = self.connect()
        self.hold(connection)
        page.js("document.getElementById('disconnect').click()")
        self.check(connection)
        self.assertTrue(connection.wait(lambda c: c.closed))

    def set_hidden(self, hidden):
        page.js("Object.defineProperty(document, 'hidden', {configurable: true, value: %s});"
                "document.dispatchEvent(new Event('visibilitychange'))" % json.dumps(hidden))

    def test_acknowledgement_held_while_hidden(self):
        connection = self.connect()
        self.set_hidden(True)
        connection.send(self.frame_message(5, 200, 100))
        until(lambda: page.js("document.getElementById('screen').width === 200"), what="drawn")
        time.sleep(0.5)
        self.assertEqual(connection.messages, [])
        self.set_hidden(False)
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages, [b"\x05\x00\x00\x00\x05"])


class Toolbar(Case):
    def test_quality_is_sent_and_remembered(self):
        connection = self.connect()
        self.click("quality")
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages, [b"\x06\x32"])
        self.assertEqual(page.js("Object.entries(localStorage)"), [["ff.scale", "50"]])
        self.assertEqual(page.js("document.activeElement.id"), "keys")
        self.load()
        self.login()
        second = phone.wait_connection(2)
        self.assertTrue(second.wait(lambda c: len(c.messages) >= 2))
        self.assertEqual(second.messages[1], b"\x06\x32")

    def test_text_mode_and_rejected_text(self):
        connection = self.connect()

        def label(name):
            return page.js("document.getElementById('%s').textContent" % name)

        for data, text in ((b"\x83\x01\x01", "set on the phone"),
                           (b"\x83\x01\x02", "paste refused"), (b"\x83\x00\x00", "Unicode")):
            connection.send(data)
            until(lambda: text in label("mode"), what=text)
        connection.send(b"\x84\x00\x03")
        until(lambda: label("notice") == "3 characters were not typed.", what="rejected")
        self.shot("view-toolbar-notice")

    def test_try_clipboard_again(self):
        connection = self.connect()

        def shown():
            return page.js("!document.getElementById('retry-clipboard').hidden")

        self.assertFalse(shown())
        for data, offered in ((b"\x83\x01\x02", True), (b"\x83\x01\x01", False),
                              (b"\x83\x01\x02", True), (b"\x83\x00\x00", False),
                              (b"\x83\x01\x02", True)):
            connection.send(data)
            until(lambda: shown() == offered, what="button %s" % offered)
        self.click("retry-clipboard")
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages, [b"\x07"])
        self.assertEqual(page.js("document.activeElement.id"), "keys")
        connection.send(b"\x83\x00\x00")
        until(lambda: not shown(), what="button gone")

    def test_phone_orientation_is_asked_and_the_view_turns(self):
        connection = self.connect()

        def label():
            return page.js("document.getElementById('orientation').textContent")

        def turned():
            return page.js("document.getElementById('screen').style.transform")

        self.assertEqual(label(), "Orientation: own")
        for text, value, quarter in (("Orientation: landscape", 2, "270deg"), ("Orientation: portrait", 1, "0deg"),
                                     ("Orientation: own", 0, "0deg")):
            del connection.messages[:]
            self.click("orientation")
            self.assertTrue(connection.wait(lambda c: c.messages))
            self.assertEqual(connection.messages, [bytes([8, value])])
            self.assertEqual(label(), text)
            until(lambda: quarter in turned(), what=quarter)
        self.assertEqual(page.js("document.activeElement.id"), "keys")

    def test_phone_panel(self):
        connection = self.connect()

        def text(name):
            return page.js("document.getElementById('v-%s').textContent" % name)

        def shown():
            return page.js("!document.getElementById('panel').hidden")

        def pressed():
            return page.js("document.getElementById('phone').getAttribute('aria-expanded')")

        self.assertFalse(shown())
        wide = self.rect("stage")["w"]
        self.click("phone")
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages, [b"\x09\x01"])
        self.assertTrue(shown())
        self.assertEqual(pressed(), "true")
        self.assertEqual(text("memory"), "\u2013")
        self.assertEqual(wide - self.rect("stage")["w"], self.rect("panel")["w"])

        unknown = 0xFFFFFFFF
        connection.send(b"\x86" + struct.pack(">6I", 3000, 12000, unknown, unknown, 2000, 4000)
                        + bytes([25, 255, 255, 1, 0, 255, 255, 80, 1]))
        until(lambda: text("cpu") == "25 %", what="values")
        self.assertEqual(text("data"), "3.1 GB free of 12.6 GB")
        self.assertEqual(text("memory"), "2.1 GB used of 4.2 GB")
        self.assertEqual(text("system"), "\u2013")
        self.assertEqual(text("battery"), "\u2013")
        self.assertEqual(page.js("document.getElementById('v-battery').title"), "Not available")
        self.assertEqual(text("wifi"), "on, signal 80 %")
        self.assertEqual(text("usb"), "off")
        self.assertEqual(text("mobile"), "\u2013")
        self.assertEqual(text("carrier"), "Wi-Fi")
        self.assertEqual(page.js("document.getElementById('b-data').style.width"), "75%")
        self.shot("view-panel")

        del connection.messages[:]
        page.js("document.getElementById('keys').focus()")
        page.call("Input.dispatchKeyEvent", type="keyDown", key="Escape", code="Escape",
                  windowsVirtualKeyCode=27)
        page.call("Input.dispatchKeyEvent", type="keyUp", key="Escape", code="Escape",
                  windowsVirtualKeyCode=27)
        self.assertTrue(connection.wait(lambda c: c.messages))
        time.sleep(0.2)
        self.assertEqual(connection.messages, [b"\x09\x00"])  # no Escape reaches the phone
        self.assertFalse(shown())
        self.assertEqual(pressed(), "false")

        del connection.messages[:]
        self.click("phone")
        until(lambda: shown(), what="open")
        self.click("panel-close")
        self.assertTrue(connection.wait(lambda c: len(c.messages) == 2))
        self.assertEqual(connection.messages, [b"\x09\x01", b"\x09\x00"])

    def test_phone_panel_ends_with_the_session(self):
        connection = self.connect()
        self.click("phone")
        until(lambda: page.js("!document.getElementById('panel').hidden"), what="open")
        self.click("disconnect")
        until(lambda: page.js("document.getElementById('viewer').hidden"), what="login")
        self.assertTrue(page.js("document.getElementById('panel').hidden"))

    def test_c1_controls_are_not_sent(self):
        connection = self.connect()
        page.js("document.getElementById('keys').focus()")
        page.call("Input.insertText", text="a\x80b\x85c\x9fd\xa0")
        self.assertTrue(connection.wait(lambda c: c.messages))
        self.assertEqual(connection.messages, [text_message("abcd\xa0")])

    def test_full_screen(self):
        self.connect()
        self.click("fullscreen")
        until(lambda: page.js("!!document.fullscreenElement"), what="full screen")
        self.click("fullscreen")
        until(lambda: page.js("!document.fullscreenElement"), what="window")


class Narrow(Case):
    def test_every_toolbar_button_stays_reachable(self):
        self.connect()
        page.call("Emulation.setDeviceMetricsOverride", width=320, height=480,
                  deviceScaleFactor=1, mobile=False)
        time.sleep(0.2)
        for name in ("quality", "rotate", "orientation", "fullscreen", "phone", "disconnect"):
            r = self.rect(name)
            self.assertTrue(r["x"] >= 0 and r["x"] + r["w"] <= 320, (name, r))
        before = self.rect("stage")
        page.js("document.getElementById('notice').textContent = 'long notice '.repeat(20)")
        time.sleep(0.2)
        self.assertEqual(self.rect("stage"), before)
        self.shot("view-narrow")


class NarrowPanel(Case):
    def test_the_panel_covers_the_picture(self):
        self.connect()
        page.call("Emulation.setDeviceMetricsOverride", width=600, height=480,
                  deviceScaleFactor=1, mobile=False)
        time.sleep(0.2)
        before = self.rect("stage")
        self.click("phone")
        time.sleep(0.2)
        self.assertEqual(self.rect("stage"), before)
        r = self.rect("panel")
        self.assertEqual(r["x"] + r["w"], 600)
        self.shot("view-panel-narrow")


class Policy(Case):
    def test_header_and_detector(self):
        self.shot("login")
        self.assertEqual(page.js("fetch('/').then(function (r) {"
                                 " return r.headers.get('content-security-policy'); })"),
                         "default-src 'self'")
        # the check in tearDown would see a violation
        page.js("var s = document.createElement('script'); s.textContent = 'window.x = 1';"
                "document.body.appendChild(s)")
        until(lambda: page.js("violations.length === 1"), what="violation")
        page.js("violations.length = 0")
        page.events.clear()


if __name__ == "__main__":
    unittest.main(verbosity=2)
