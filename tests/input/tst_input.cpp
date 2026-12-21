// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-006: contact and key state, scaling and ASCII mapping, refused cases.
#include <linux/input.h>

#include <cstdio>
#include <set>
#include <string>

#include "inputstate.h"
#include "protocol.h"

using namespace flyingfish::input;
using namespace flyingfish::protocol;

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) {                                                       \
            ++g_passed;                                                   \
        } else {                                                          \
            ++g_failed;                                                   \
            std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond);       \
        }                                                                 \
    } while (0)

// Compact form of the events: "S0 T0 X5 Y7 B1 ;" or "K42+ ;".
static std::string text(const Events &e)
{
    std::string s;
    for (size_t i = 0; i < e.count; ++i) {
        const Event &v = e.item[i];
        char b[32];
        if (v.type == EV_SYN) std::snprintf(b, sizeof b, "; ");
        else if (v.type == EV_KEY && v.code == BTN_TOUCH) std::snprintf(b, sizeof b, "B%d ", v.value);
        else if (v.type == EV_KEY) std::snprintf(b, sizeof b, "K%d%s ", v.code, v.value ? "+" : "-");
        else {
            const char *n = v.code == ABS_MT_SLOT ? "S" : v.code == ABS_MT_TRACKING_ID ? "T"
                          : v.code == ABS_MT_POSITION_X ? "X" : v.code == ABS_MT_POSITION_Y ? "Y" : "?";
            std::snprintf(b, sizeof b, "%s%d ", n, v.value);
        }
        s += b;
    }
    return s;
}

static std::string k(int code, bool down)
{
    char b[16];
    std::snprintf(b, sizeof b, "K%d%s ; ", code, down ? "+" : "-");
    return b;
}

static void testScaling()
{
    CHECK(toDevice(0, 720) == 0);
    CHECK(toDevice(65535, 720) == 719);
    CHECK(toDevice(65535, 2272) == 2271);
    CHECK(toDevice(70000, 720) == 719);
    CHECK(toDevice(32768, 1) == 0);
    CHECK(toDevice(5, 0) == 0);
    // every pixel is reachable and the result never decreases
    const int sizes[] = {2, 720, 1032, 1600, 2272, 16384};
    for (int size : sizes) {
        int last = 0, distinct = 1;
        for (uint32_t v = 0; v <= 65535; ++v) {
            const int p = toDevice(v, size);
            if (p < last || p >= size) { CHECK(false); return; }
            if (p != last) ++distinct;
            last = p;
        }
        CHECK(distinct == size);
    }
    CHECK(validScreen(1, 1));
    CHECK(validScreen(16384, 16384));
    CHECK(!validScreen(0, 100));
    CHECK(!validScreen(100, -1));
    CHECK(!validScreen(16385, 100));
}

static std::string touch(TouchState &t, int c, int phase, int x, int y, Result expected = Result::Ok)
{
    Events e;
    CHECK(t.apply(c, phase, x, y, &e) == expected);
    if (expected != Result::Ok) CHECK(e.count == 0);
    return text(e);
}

static void testTouch()
{
    TouchState t;
    touch(t, 0, TouchDown, 0, 0, Result::OutOfRange); // not configured
    CHECK(!t.configure(0, 1600));
    CHECK(t.configure(720, 1600));
    CHECK(touch(t, 0, TouchDown, 0, 0) == "S0 T0 X0 Y0 B1 ; ");
    touch(t, 0, TouchDown, 1, 1, Result::Ignored); // down on an active contact
    CHECK(touch(t, 0, TouchMove, 65535, 65535) == "S0 X719 Y1599 ; ");
    CHECK(touch(t, 10, TouchDown, 65535, 0) == "S10 T1 X719 Y0 ; "); // no second BTN_TOUCH
    CHECK(touch(t, 0, TouchUp, 0, 0) == "S0 T-1 ; ");
    CHECK(touch(t, 10, TouchCancel, 0, 0) == "S10 T-1 B0 ; ");
    CHECK(!t.anyActive());
    touch(t, 0, TouchMove, 1, 1, Result::Ignored); // move without down
    touch(t, 0, TouchUp, 1, 1, Result::Ignored);
    touch(t, 0, TouchCancel, 1, 1, Result::Ignored);
    touch(t, -1, TouchDown, 1, 1, Result::OutOfRange);
    touch(t, 11, TouchDown, 1, 1, Result::OutOfRange);
    touch(t, 0, -1, 1, 1, Result::OutOfRange);
    touch(t, 0, 4, 1, 1, Result::OutOfRange);
    touch(t, 0, TouchDown, -1, 0, Result::OutOfRange);
    touch(t, 0, TouchDown, 65536, 0, Result::OutOfRange);
    touch(t, 0, TouchDown, 0, -1, Result::OutOfRange);
    touch(t, 0, TouchDown, 0, 65536, Result::OutOfRange);
    CHECK(!t.anyActive());

    for (int c = 0; c < kContacts; ++c) touch(t, c, TouchDown, c, c);
    Events e;
    t.releaseAll(&e);
    CHECK(e.count == size_t(kContacts) * 2 + 2);
    CHECK(!t.anyActive());
    Events none;
    t.releaseAll(&none);
    CHECK(none.count == 0);
}

static std::string key(KeyState &s, int key, int action, int mods, Result expected = Result::Ok)
{
    Events e;
    CHECK(s.key(key, action, mods, &e) == expected);
    if (expected != Result::Ok) CHECK(e.count == 0);
    return text(e);
}

static void testKeys()
{
    KeyState s;
    CHECK(key(s, KeyEnter, KeyDownAction, 0) == k(KEY_ENTER, true));
    key(s, KeyEnter, KeyDownAction, 0, Result::Ignored);
    CHECK(key(s, KeyEnter, KeyUpAction, 0) == k(KEY_ENTER, false));
    key(s, KeyEnter, KeyUpAction, 0, Result::Ignored);

    // modifiers around the key; the release uses those of the press
    const std::string down = key(s, KeyLeft, KeyDownAction, ModShift | ModCtrl | ModAlt);
    CHECK(down == k(KEY_LEFTSHIFT, true) + k(KEY_LEFTCTRL, true) + k(KEY_LEFTALT, true) + k(KEY_LEFT, true));
    const std::string up = key(s, KeyLeft, KeyUpAction, 0);
    CHECK(up == k(KEY_LEFT, false) + k(KEY_LEFTALT, false) + k(KEY_LEFTCTRL, false) + k(KEY_LEFTSHIFT, false));

    // a modifier shared by two keys stays down until the second one is released
    key(s, KeyLeft, KeyDownAction, ModShift);
    CHECK(key(s, KeyUp, KeyDownAction, ModShift) == k(KEY_UP, true));
    CHECK(key(s, KeyLeft, KeyUpAction, ModShift) == k(KEY_LEFT, false));
    CHECK(key(s, KeyUp, KeyUpAction, ModShift) == k(KEY_UP, false) + k(KEY_LEFTSHIFT, false));

    key(s, 0, KeyDownAction, 0, Result::OutOfRange);
    key(s, 14, KeyDownAction, 0, Result::OutOfRange);
    key(s, -1, KeyDownAction, 0, Result::OutOfRange);
    key(s, KeyTab, 2, 0, Result::OutOfRange);
    key(s, KeyTab, -1, 0, Result::OutOfRange);
    key(s, KeyTab, KeyDownAction, 8, Result::OutOfRange);
    key(s, KeyTab, KeyDownAction, -1, Result::OutOfRange);
    CHECK(!s.anyHeld());

    // Ctrl+Alt+Backspace is refused, however the two modifiers come to be down
    key(s, KeyBackspace, KeyDownAction, ModCtrl | ModAlt, Result::Refused);
    key(s, KeyBackspace, KeyDownAction, ModShift | ModCtrl | ModAlt, Result::Refused);
    CHECK(!s.anyHeld());
    key(s, KeyLeft, KeyDownAction, ModCtrl);
    key(s, KeyBackspace, KeyDownAction, ModAlt, Result::Refused);
    key(s, KeyUp, KeyDownAction, ModAlt);
    key(s, KeyBackspace, KeyDownAction, 0, Result::Refused);
    Events held;
    s.releaseAll(&held);
    CHECK(!s.anyHeld());
    key(s, KeyBackspace, KeyDownAction, ModCtrl);
    key(s, KeyBackspace, KeyUpAction, 0);
    key(s, KeyBackspace, KeyDownAction, ModAlt);
    key(s, KeyBackspace, KeyUpAction, 0);

    for (int i = KeyEnter; i <= KeyLast; ++i) key(s, i, KeyDownAction, ModShift | ModCtrl | ModAlt,
                                                  i == KeyBackspace ? Result::Refused : Result::Ok);
    Events e;
    s.releaseAll(&e);
    CHECK(e.count == 2 * (KeyLast - 1 + 3));
    CHECK(!s.anyHeld());
    Events none;
    s.releaseAll(&none);
    CHECK(none.count == 0);

    // a character releases what is held before it types
    key(s, KeyEnter, KeyDownAction, ModCtrl);
    Events c;
    CHECK(s.character('A', &c) == Result::Ok);
    CHECK(text(c) == k(KEY_ENTER, false) + k(KEY_LEFTCTRL, false) + k(KEY_LEFTSHIFT, true)
                         + k(KEY_A, true) + k(KEY_A, false) + k(KEY_LEFTSHIFT, false));
    CHECK(!s.anyHeld());
    Events refused;
    CHECK(s.character('\n', &refused) == Result::OutOfRange);
    CHECK(s.character(0x7F, &refused) == Result::OutOfRange);
    CHECK(s.character(0xC3, &refused) == Result::OutOfRange);
    CHECK(s.character(-23, &refused) == Result::OutOfRange);
    CHECK(refused.count == 0);
    // the largest change fits the buffer
    // Backspace goes first, before Ctrl and Alt are down
    key(s, KeyBackspace, KeyDownAction, 0);
    for (int i = KeyEnter; i <= KeyLast; ++i)
        if (i != KeyBackspace) key(s, i, KeyDownAction, ModShift | ModCtrl | ModAlt);
    Events full;
    CHECK(s.character('~', &full) == Result::Ok);
    CHECK(full.count == 2 * (KeyLast + 3) + 8 && full.count < Events::kCapacity);
}

static void testAscii()
{
    uint16_t declared[128];
    const size_t n = declaredKeys(declared, 128);
    const std::set<uint16_t> set(declared, declared + n);
    CHECK(n == set.size());           // no key twice
    CHECK(n == 13 + 3 + 26 + 10 + 1 + 11);

    std::set<int> used;
    for (int c = 0; c < 256; ++c) {
        uint16_t code = 0;
        bool shift = false;
        const bool ok = asciiKey(c, &code, &shift);
        CHECK(ok == (c >= 0x20 && c <= 0x7E));
        if (!ok) continue;
        CHECK(set.count(code) == 1);
        CHECK(used.insert(code * 2 + shift).second); // each character its own key and Shift
    }
    CHECK(used.size() == 95);

    struct { char c; int code; bool shift; } const samples[] = {
        {'a', KEY_A, false}, {'Z', KEY_Z, true}, {'0', KEY_0, false}, {')', KEY_0, true},
        {'@', KEY_2, true}, {' ', KEY_SPACE, false}, {'\\', KEY_BACKSLASH, false},
        {'|', KEY_BACKSLASH, true}, {'"', KEY_APOSTROPHE, true}, {'?', KEY_SLASH, true},
        {'~', KEY_GRAVE, true}
    };
    for (const auto &s : samples) {
        uint16_t code = 0;
        bool shift = false;
        CHECK(asciiKey(s.c, &code, &shift) && code == s.code && shift == s.shift);
    }
}

static void testPaste()
{
    KeyState keys;
    Events e;
    keys.paste(&e);
    CHECK(text(e) == k(KEY_LEFTCTRL, true) + k(KEY_V, true) + k(KEY_V, false) + k(KEY_LEFTCTRL, false));
    // A held key and its modifier go up first.
    Events held, after;
    keys.key(KeyTab, KeyDownAction, ModShift, &held);
    keys.paste(&after);
    CHECK(text(after) == k(KEY_TAB, false) + k(KEY_LEFTSHIFT, false) + k(KEY_LEFTCTRL, true) + k(KEY_V, true)
                             + k(KEY_V, false) + k(KEY_LEFTCTRL, false));
    CHECK(!keys.anyHeld());
}

int main()
{
    testPaste();
    testScaling();
    testTouch();
    testKeys();
    testAscii();
    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
