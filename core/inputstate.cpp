// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-SEC-006
#include "inputstate.h"

#include <linux/input.h>

#include "protocol.h"
#include "screen.h"

namespace flyingfish {
namespace input {

namespace {

// Indexed by the key value of the protocol, value 0 unused.
const uint16_t kNamedCode[kNamedKeys + 1] = {
    0, KEY_ENTER, KEY_BACKSPACE, KEY_DELETE, KEY_TAB, KEY_ESC, KEY_LEFT, KEY_RIGHT, KEY_UP,
    KEY_DOWN, KEY_HOME, KEY_END, KEY_PAGEUP, KEY_PAGEDOWN
};

// In the order of the modifier bits.
const uint16_t kModifierCode[3] = { KEY_LEFTSHIFT, KEY_LEFTCTRL, KEY_LEFTALT };

struct CharKey {
    uint16_t code;
    char plain;
    char shifted; // 0: the key has no second character used here
};

const CharKey kCharKeys[] = {
    {KEY_A, 'a', 'A'}, {KEY_B, 'b', 'B'}, {KEY_C, 'c', 'C'}, {KEY_D, 'd', 'D'}, {KEY_E, 'e', 'E'},
    {KEY_F, 'f', 'F'}, {KEY_G, 'g', 'G'}, {KEY_H, 'h', 'H'}, {KEY_I, 'i', 'I'}, {KEY_J, 'j', 'J'},
    {KEY_K, 'k', 'K'}, {KEY_L, 'l', 'L'}, {KEY_M, 'm', 'M'}, {KEY_N, 'n', 'N'}, {KEY_O, 'o', 'O'},
    {KEY_P, 'p', 'P'}, {KEY_Q, 'q', 'Q'}, {KEY_R, 'r', 'R'}, {KEY_S, 's', 'S'}, {KEY_T, 't', 'T'},
    {KEY_U, 'u', 'U'}, {KEY_V, 'v', 'V'}, {KEY_W, 'w', 'W'}, {KEY_X, 'x', 'X'}, {KEY_Y, 'y', 'Y'},
    {KEY_Z, 'z', 'Z'},
    {KEY_1, '1', '!'}, {KEY_2, '2', '@'}, {KEY_3, '3', '#'}, {KEY_4, '4', '$'}, {KEY_5, '5', '%'},
    {KEY_6, '6', '^'}, {KEY_7, '7', '&'}, {KEY_8, '8', '*'}, {KEY_9, '9', '('}, {KEY_0, '0', ')'},
    {KEY_SPACE, ' ', 0},
    {KEY_GRAVE, '`', '~'}, {KEY_MINUS, '-', '_'}, {KEY_EQUAL, '=', '+'},
    {KEY_LEFTBRACE, '[', '{'}, {KEY_RIGHTBRACE, ']', '}'}, {KEY_BACKSLASH, '\\', '|'},
    {KEY_SEMICOLON, ';', ':'}, {KEY_APOSTROPHE, '\'', '"'}, {KEY_COMMA, ',', '<'},
    {KEY_DOT, '.', '>'}, {KEY_SLASH, '/', '?'}
};

const size_t kCharKeyCount = sizeof kCharKeys / sizeof kCharKeys[0];

void keyEvent(Events *out, uint16_t code, int32_t value)
{
    out->add(EV_KEY, code, value);
    out->sync();
}

} // namespace

void Events::add(uint16_t type, uint16_t code, int32_t value)
{
    if (count >= kCapacity) return;
    item[count].type = type;
    item[count].code = code;
    item[count].value = value;
    ++count;
}

void Events::sync()
{
    add(EV_SYN, SYN_REPORT, 0);
}

bool validScreen(int width, int height)
{
    return width >= 1 && width <= screen::kMaxDimension && height >= 1 && height <= screen::kMaxDimension;
}

int32_t toDevice(uint32_t value, int32_t size)
{
    if (size < 1) return 0;
    if (value > 65535u) value = 65535u;
    return int32_t((uint64_t(value) * uint32_t(size - 1) + 32767u) / 65535u);
}

TouchState::TouchState() : m_width(0), m_height(0), m_nextId(0)
{
    for (int i = 0; i < kContacts; ++i) m_active[i] = false;
}

bool TouchState::configure(int width, int height)
{
    if (!validScreen(width, height)) return false;
    m_width = width;
    m_height = height;
    for (int i = 0; i < kContacts; ++i) m_active[i] = false;
    return true;
}

bool TouchState::anyActive() const
{
    for (int i = 0; i < kContacts; ++i)
        if (m_active[i]) return true;
    return false;
}

void TouchState::lift(int contact, Events *out)
{
    out->add(EV_ABS, ABS_MT_SLOT, contact);
    out->add(EV_ABS, ABS_MT_TRACKING_ID, -1);
    m_active[contact] = false;
}

Result TouchState::apply(int contact, int phase, int x, int y, Events *out)
{
    if (!m_width || contact < 0 || contact >= kContacts || phase < protocol::TouchDown
        || phase > protocol::TouchCancel || x < 0 || x > 65535 || y < 0 || y > 65535)
        return Result::OutOfRange;
    const bool down = phase == protocol::TouchDown;
    if (down == m_active[contact]) return Result::Ignored;

    if (phase == protocol::TouchUp || phase == protocol::TouchCancel) {
        lift(contact, out);
        if (!anyActive()) out->add(EV_KEY, BTN_TOUCH, 0);
        out->sync();
        return Result::Ok;
    }
    const bool first = down && !anyActive();
    out->add(EV_ABS, ABS_MT_SLOT, contact);
    if (down) {
        out->add(EV_ABS, ABS_MT_TRACKING_ID, m_nextId);
        m_nextId = m_nextId >= kMaxTrackingId ? 0 : m_nextId + 1;
        m_active[contact] = true;
    }
    out->add(EV_ABS, ABS_MT_POSITION_X, toDevice(uint32_t(x), m_width));
    out->add(EV_ABS, ABS_MT_POSITION_Y, toDevice(uint32_t(y), m_height));
    if (first) out->add(EV_KEY, BTN_TOUCH, 1);
    out->sync();
    return Result::Ok;
}

void TouchState::releaseAll(Events *out)
{
    if (!anyActive()) return;
    for (int i = 0; i < kContacts; ++i)
        if (m_active[i]) lift(i, out);
    out->add(EV_KEY, BTN_TOUCH, 0);
    out->sync();
}

KeyState::KeyState()
{
    for (int i = 0; i <= kNamedKeys; ++i) {
        m_held[i] = false;
        m_mods[i] = 0;
    }
    for (int i = 0; i < 3; ++i) m_modCount[i] = 0;
}

bool KeyState::anyHeld() const
{
    for (int i = 1; i <= kNamedKeys; ++i)
        if (m_held[i]) return true;
    return false;
}

void KeyState::release(int key, Events *out)
{
    keyEvent(out, kNamedCode[key], 0);
    // A modifier stays down while another held key uses it.
    for (int i = 2; i >= 0; --i)
        if ((m_mods[key] & (1 << i)) && --m_modCount[i] == 0) keyEvent(out, kModifierCode[i], 0);
    m_held[key] = false;
    m_mods[key] = 0;
}

Result KeyState::key(int key, int action, int modifiers, Events *out)
{
    const int allMods = protocol::ModShift | protocol::ModCtrl | protocol::ModAlt;
    if (key < protocol::KeyEnter || key > protocol::KeyLast
        || (action != protocol::KeyDownAction && action != protocol::KeyUpAction)
        || modifiers < 0 || (modifiers & ~allMods))
        return Result::OutOfRange;
    const bool down = action == protocol::KeyDownAction;
    if (down == m_held[key]) return Result::Ignored;
    if (!down) {
        release(key, out);
        return Result::Ok;
    }
    // REQ-FUNC-002: the modifiers of other held keys count as well.
    int effective = modifiers;
    for (int i = 0; i < 3; ++i)
        if (m_modCount[i]) effective |= 1 << i;
    const int zap = protocol::ModCtrl | protocol::ModAlt;
    if (key == protocol::KeyBackspace && (effective & zap) == zap) return Result::Refused;
    for (int i = 0; i < 3; ++i)
        if ((modifiers & (1 << i)) && m_modCount[i]++ == 0) keyEvent(out, kModifierCode[i], 1);
    keyEvent(out, kNamedCode[key], 1);
    m_held[key] = true;
    m_mods[key] = uint8_t(modifiers);
    return Result::Ok;
}

Result KeyState::character(int c, Events *out)
{
    uint16_t code = 0;
    bool shift = false;
    if (!asciiKey(c, &code, &shift)) return Result::OutOfRange;
    releaseAll(out);
    if (shift) keyEvent(out, KEY_LEFTSHIFT, 1);
    keyEvent(out, code, 1);
    keyEvent(out, code, 0);
    if (shift) keyEvent(out, KEY_LEFTSHIFT, 0);
    return Result::Ok;
}

void KeyState::paste(Events *out)
{
    uint16_t code = 0;
    bool shift = false;
    asciiKey('v', &code, &shift);
    releaseAll(out);
    keyEvent(out, KEY_LEFTCTRL, 1);
    keyEvent(out, code, 1);
    keyEvent(out, code, 0);
    keyEvent(out, KEY_LEFTCTRL, 0);
}

void KeyState::releaseAll(Events *out)
{
    for (int i = 1; i <= kNamedKeys; ++i)
        if (m_held[i]) release(i, out);
}

bool asciiKey(int c, uint16_t *code, bool *shift)
{
    if (c < 0x20 || c > 0x7E) return false;
    for (size_t i = 0; i < kCharKeyCount; ++i) {
        if (kCharKeys[i].plain == c || kCharKeys[i].shifted == c) {
            *code = kCharKeys[i].code;
            *shift = kCharKeys[i].plain != c;
            return true;
        }
    }
    return false;
}

size_t declaredKeys(uint16_t *out, size_t capacity)
{
    size_t n = 0;
    for (int i = 1; i <= kNamedKeys && n < capacity; ++i) out[n++] = kNamedCode[i];
    for (int i = 0; i < 3 && n < capacity; ++i) out[n++] = kModifierCode[i];
    for (size_t i = 0; i < kCharKeyCount && n < capacity; ++i) out[n++] = kCharKeys[i].code;
    return n;
}

} // namespace input
} // namespace flyingfish
